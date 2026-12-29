#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <linux/if_pppox.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

struct tunnel {
    int fd;
    struct sockaddr_in peer;
    uint16_t tid, sid, remote, call, ns, nr;
};
struct packet { unsigned char b[512]; size_t n; };
static volatile sig_atomic_t stopping;
static void stop(int sig) { (void)sig; stopping = 1; }
static void die(const char *s) { perror(s); exit(1); }
static uint16_t random_id(void) {
    uint16_t id;
    do {
        if (getrandom(&id, sizeof id, 0) != sizeof id) die("getrandom");
    } while (!id);
    return id;
}
static uint16_t get16(const unsigned char *b) {
    return (uint16_t)((b[0] << 8) | b[1]);
}
static void put16(unsigned char *b, uint16_t x) {
    b[0] = x >> 8;
    b[1] = x & 255;
}
static void avp(struct packet *p, uint16_t key, const void *data, size_t n) {
    if (n + 6 > sizeof p->b - p->n) abort();
    unsigned char *a = p->b + p->n;
    put16(a, 0x8000 | (n + 6));
    put16(a + 2, 0);
    put16(a + 4, key);
    memcpy(a + 6, data, n);
    p->n += 6 + n;
}
static void word(struct packet *p, uint16_t k, uint16_t x) {
    x = htons(x);
    avp(p, k, &x, sizeof x);
}
static void wide(struct packet *p, uint16_t k, uint32_t x) {
    x = htonl(x);
    avp(p, k, &x, sizeof x);
}
static struct packet message(struct tunnel *t, uint16_t type) {
    struct packet p = {.n = 12};
    put16(p.b, 0xc802);
    put16(p.b + 4, t->remote);
    put16(p.b + 6, type == 12 ? t->call : 0);
    put16(p.b + 8, t->ns);
    put16(p.b + 10, t->nr);
    if (type) {
        word(&p, 0, type);
        t->ns++;
    }
    return p;
}
static int transmit(struct tunnel *t, struct packet p) {
    put16(p.b + 2, p.n);
    return send(t->fd, p.b, p.n, 0) == (ssize_t)p.n ? 0 : -1;
}
/* Ignore unrelated frames and acknowledge duplicate control messages. */
static int receive(struct tunnel *t) {
    unsigned char b[4096];
    ssize_t n = recv(t->fd, b, sizeof b, MSG_TRUNC);
    if (n < 0) return errno == EINTR ? 0 : -1;
    if (n <= 12 || n > (ssize_t)sizeof b || get16(b) != 0xc802 ||
        get16(b + 2) != n || get16(b + 4) != t->tid) return 0;
    if (get16(b + 8) != t->nr) return transmit(t, message(t, 0));
    uint16_t type = 0, remote = 0, call = 0;
    for (size_t i = 12; i < (size_t)n;) {
        if ((size_t)n - i < 6) return 0;
        size_t len = get16(b + i) & 1023;
        if (len < 6 || len > (size_t)n - i) return 0;
        if (len == 8 && !get16(b + i + 2)) {
            uint16_t value = get16(b + i + 6);
            switch (get16(b + i + 4)) {
            case 0: type = value; break;
            case 9: remote = value; break;
            case 14: call = value; break;
            }
        }
        i += len;
    }
    if (!type || (type == 2 && !remote) || (type == 11 && !call)) return 0;
    t->nr++;
    if (type == 2 && !t->remote) t->remote = remote;
    if (type == 11 && !t->call) t->call = call;
    if (type == 6 || type == 4 || type == 14) {
        if (transmit(t, message(t, 0)) < 0 || type != 6) return -1;
    }
    return type;
}
static int exchange(struct tunnel *t, struct packet p, int expected) {
    struct pollfd f = {.fd = t->fd, .events = POLLIN};
    for (int i = 0; i < 5; i++) {
        if (transmit(t, p)) return -1;
        int ready = poll(&f, 1, 1000);
        if (ready < 0) return -1;
        if (!ready) continue;
        int type = receive(t);
        if (type < 0) return -1;
        if (type == expected) return 0;
    }
    return -1;
}
static int negotiate(struct tunnel *t) {
    struct packet p = message(t, 1);
    word(&p, 2, 256);
    wide(&p, 3, 3);
    avp(&p, 7, "zjuNetSB", 8);
    word(&p, 9, t->tid);
    word(&p, 10, 4);
    if (exchange(t, p, 2) || transmit(t, message(t, 3))) return -1;
    p = message(t, 10);
    word(&p, 14, t->sid);
    wide(&p, 15, random_id());
    if (exchange(t, p, 11)) return -1;
    p = message(t, 12);
    wide(&p, 24, 100000000);
    wide(&p, 19, 1);
    return transmit(t, p);
}
static int kernel_socket(struct tunnel *t, int data) {
    int fd = socket(AF_PPPOX, SOCK_DGRAM | (data ? 0 : SOCK_CLOEXEC), PX_PROTO_OL2TP);
    if (fd < 0) die("socket PPPoL2TP");
    struct sockaddr_pppol2tp a = {
        .sa_family = AF_PPPOX, .sa_protocol = PX_PROTO_OL2TP,
        .pppol2tp = {.fd = t->fd, .addr = t->peer, .s_tunnel = t->tid,
                     .s_session = data ? t->sid : 0, .d_tunnel = t->remote,
                     .d_session = data ? t->call : 0}
    };
    /* The kernel address is packed. Copy it into aligned storage. */
    struct sockaddr_storage addr = {0};
    memcpy(&addr, &a, sizeof a);
    if (connect(fd, (struct sockaddr *)&addr, sizeof a)) die("connect PPPoL2TP");
    return fd;
}
static time_t now(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) die("clock_gettime");
    return ts.tv_sec;
}
int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "Usage: tunnel-c SERVER_IPV4 DEVICE\n"); return 2; }
    struct tunnel t = {.tid = random_id(), .sid = random_id(),
                       .peer = {.sin_family = AF_INET, .sin_port = htons(1701)}};
    if (inet_pton(AF_INET, argv[1], &t.peer.sin_addr) != 1) return 2;
    t.fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (t.fd < 0 || setsockopt(t.fd, SOL_SOCKET, SO_BINDTODEVICE,
        argv[2], strlen(argv[2])+1) || connect(t.fd, (struct sockaddr *)&t.peer,
        sizeof t.peer)) die("UDP");
    if (negotiate(&t)) { fputs("L2TP negotiation failed\n", stderr); return 1; }
    int control = kernel_socket(&t, 0);
    int data = kernel_socket(&t, 1);
    char fd[32];
    snprintf(fd, sizeof fd, "%d", data);
    signal(SIGTERM, stop);
    signal(SIGINT, stop);
    pid_t child = fork();
    if (child < 0) die("fork");
    if (!child) {
        execl("/usr/sbin/pppd", "pppd", "plugin", "pppol2tp.so", "pppol2tp",
              fd, "file", "/run/zjuNetSB/options", "nodetach", (char *)NULL);
        perror("exec pppd");
        _exit(127);
    }
    close(data);
    struct pollfd f = {.fd = t.fd, .events = POLLIN};
    time_t last = now();
    while (!stopping && waitpid(child, NULL, WNOHANG) == 0) {
        int ready = poll(&f, 1, 1000);
        if (ready < 0 || (ready && receive(&t) < 0)) break;
        if (now() - last >= 45) {
            if (transmit(&t, message(&t, 6))) break;
            last = now();
        }
    }
    if (waitpid(child, NULL, WNOHANG) == 0) {
        kill(child, SIGTERM);
        for (int i=0; i<40 && waitpid(child,NULL,WNOHANG)==0; i++) usleep(100000);
        if (waitpid(child,NULL,WNOHANG)==0) {
            kill(child,SIGKILL);
            waitpid(child,NULL,0);
        }
    }
    struct packet p = message(&t, 4);
    word(&p, 9, t.tid);
    word(&p, 1, 1);
    transmit(&t, p);
    close(control);
    close(t.fd);
    return stopping ? 0 : 1;
}
