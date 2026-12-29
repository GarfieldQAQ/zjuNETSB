/* Exercise the control channel over a socket pair without opening a VPN. */
#define main client_main
#include "../src/tunnel.c"
#undef main

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    struct tunnel t = {.fd = atoi(argv[1]), .tid = 101, .sid = 102};
    if (negotiate(&t) || t.remote != 201 || t.call != 202) return 1;
    return receive(&t) == 6 ? 0 : 1;
}
