#!/usr/bin/python3
import ctypes
import os
import secrets
import signal
import socket
import struct
import subprocess
import sys
import time

def avp(key, value):
    return struct.pack("!HHH", 0x8000 | (6 + len(value)), 0, key) + value

def short(n):
    return struct.pack("!H", n)

def number():
    return secrets.randbelow(65535) + 1

class Tunnel:
    def __init__(self, address):
        self.udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.udp.setsockopt(socket.SOL_SOCKET, socket.SO_BINDTODEVICE, sys.argv[2].encode())
        self.udp.connect((address, 1701))
        self.udp.settimeout(1)
        self.tid, self.sid = number(), number()
        self.remote = self.call = self.ns = self.nr = 0

    def send(self, msg=0, data=b"", session=0):
        body = avp(0, short(msg)) + data if msg else b""
        packet = struct.pack("!6H", 0xc802, 12 + len(body), self.remote,
                             session, self.ns, self.nr) + body
        self.udp.send(packet)
        if msg:
            self.ns = (self.ns + 1) & 65535
        return packet

    def receive(self):
        buf = self.udp.recv(4096)
        if len(buf) < 12:
            return None
        flags, size, tid, sid, ns, nr = struct.unpack_from("!6H", buf)
        if flags != 0xc802 or size != len(buf) or tid != self.tid:
            return None
        if size == 12:
            return None
        if ns != self.nr:
            self.send()
            return None
        fields = {}
        i = 12
        while i + 6 <= size:
            length, vendor, key = struct.unpack_from("!3H", buf, i)
            length &= 1023
            if length < 6 or i + length > size:
                raise ValueError("Invalid L2TP attribute")
            if vendor == 0:
                fields[key] = buf[i+6:i+length]
            i += length
        self.nr = (self.nr + 1) & 65535
        msg = int.from_bytes(fields[0], "big")
        if msg in (4, 14):
            self.send()
            raise ConnectionError("Server disconnected, result %d" %
                                  int.from_bytes(fields.get(1,b"")[:2], "big"))
        if msg == 6:
            self.send()
        return msg, fields

    def wait(self, packet, expected):
        for _ in range(5):
            try:
                result = self.receive()
                if result and result[0] == expected:
                    return result[1]
            except socket.timeout:
                self.udp.send(packet)
        raise TimeoutError("No response for message %d" % expected)

    def negotiate(self):
        req = avp(2, short(256)) + avp(3, struct.pack("!I",3))
        req += avp(7, b"zjuNetSB") + avp(9, short(self.tid)) + avp(10, short(4))
        reply = self.wait(self.send(1, req), 2)
        self.remote = struct.unpack("!H", reply[9])[0]
        self.send(3)
        req = avp(14, short(self.sid)) + avp(15, struct.pack("!I",number()))
        reply = self.wait(self.send(10, req), 11)
        self.call = struct.unpack("!H", reply[14])[0]
        self.send(12, avp(24, struct.pack("!I",100000000)) +
                  avp(19,struct.pack("!I",1)), self.call)

    def kernel(self, session):
        # Linux sockaddr_pppol2tp uses a packed outer structure.
        sock = socket.socket(24, socket.SOCK_DGRAM, 1)
        ip, port = self.udp.getpeername()
        addr = struct.pack("=HIiiH",24,1,0,self.udp.fileno(),socket.AF_INET)
        addr += short(port) + socket.inet_aton(ip) + bytes(8)
        addr += struct.pack("=4H", self.tid, self.sid if session else 0,
                            self.remote, self.call if session else 0)
        libc = ctypes.CDLL(None, use_errno=True)
        if libc.connect(sock.fileno(), addr, len(addr)):
            err = ctypes.get_errno()
            raise OSError(err,os.strerror(err))
        return sock

def main():
    tunnel = Tunnel(sys.argv[1])
    tunnel.negotiate()
    control = tunnel.kernel(False)
    data = tunnel.kernel(True)
    proc = subprocess.Popen(["/usr/sbin/pppd","plugin","pppol2tp.so","pppol2tp",
                             str(data.fileno()),"file","/run/zjuNetSB/options",
                             "nodetach"],pass_fds=(data.fileno(),))
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    try:
        last = time.monotonic()
        while proc.poll() is None:
            try:
                tunnel.receive()
            except socket.timeout:
                pass
            if time.monotonic() - last > 45:
                tunnel.send(6)
                last = time.monotonic()
    finally:
        proc.terminate()
        proc.wait(timeout=5)
        tunnel.send(4,avp(9,short(tunnel.tid))+avp(1,short(1)))

if __name__ == "__main__":
    main()
