import socket
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "src"))
from tunnel import Tunnel, avp, short


def mock_py(fd):
    t = Tunnel.__new__(Tunnel)
    t.udp = socket.socket(fileno=fd)
    t.udp.settimeout(2)
    t.tid, t.sid = 101, 102
    t.remote = t.call = t.ns = t.nr = 0
    t.negotiate()
    assert (t.remote, t.call) == (201, 202)
    assert t.receive()[0] == 6


def check(backend):
    client, peer = socket.socketpair(type=socket.SOCK_DGRAM)
    peer.settimeout(3)
    fd = client.fileno()
    cmd = [sys.executable, __file__, "mock"] if backend == "py" else [str(ROOT / "build/mock-c")]
    proc = subprocess.Popen(cmd + [str(fd)], pass_fds=(fd,))

    def expect(kind, tid, sid, ns, nr):
        pkt = peer.recv(512)
        assert struct.unpack("!6H", pkt[:12]) == (0xc802, len(pkt), tid, sid, ns, nr)
        if kind:
            assert pkt[12:20] == avp(0, short(kind))
        else:
            assert len(pkt) == 12
        return pkt

    def reply(kind, ns, nr, body=b""):
        data = avp(0, short(kind)) + body
        peer.send(struct.pack("!6H", 0xc802, 12+len(data), 101,
                              102 if kind == 11 else 0, ns, nr) + data)

    try:
        sccrq = expect(1, 0, 0, 0, 0)
        assert avp(7, b"zjuNetSB") in sccrq
        assert avp(9, short(101)) in sccrq
        reply(2, 0, 1, avp(9, short(201)))
        expect(3, 201, 0, 1, 1)
        assert avp(14, short(102)) in expect(10, 201, 0, 2, 1)
        reply(11, 1, 3, avp(14, short(202)))
        expect(12, 201, 202, 3, 2)
        reply(6, 2, 4)
        expect(0, 201, 0, 4, 3)
        assert proc.wait(timeout=3) == 0
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        client.close()
        peer.close()


def test_env():
    script = ROOT / "scripts/zjuNetSB"
    example = ROOT / ".env.example"
    help_out = subprocess.run(["bash", str(script), "--help"], check=True,
                              capture_output=True, text=True).stdout
    assert "ZJU Network Socket Bridge" in help_out
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "fixture"
        marker = Path(folder) / "unexpected"
        path.write_text("ZJUNETSB_DEVICE=demo0\nZJUNETSB_SOURCE_IP=192.0.2.1\nZJUNETSB_DNS=192.0.2.2\n"
                        "ZJUNETSB_SERVER=example.invalid\nZJUNETSB_USER=test\n"
                        f"ZJUNETSB_PASSWORD=$(touch {marker}) #=x\n")
        subprocess.run(["bash", str(script), "check-env", str(path)], check=True)
        assert not marker.exists()
        assert subprocess.run(["bash", str(script), "check-env", str(example)],
                              stderr=subprocess.DEVNULL).returncode != 0


if __name__ == "__main__":
    if sys.argv[1] == "mock":
        mock_py(int(sys.argv[2]))
    else:
        test_env()
        check(sys.argv[1])
        print(sys.argv[1], "control and configuration tests passed")
