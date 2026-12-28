"""Start the shipped server on loopback and exercise it with BreRun's production reader."""
import argparse
from contextlib import contextmanager, ExitStack
import os
from pathlib import Path
import selectors
import socket
import struct
import subprocess
import tempfile

from pc_interop_fixture import ROOT, build_client, prepare_game, verify_game

LOOPBACK = "127.0.0.1"


def process_line(process, timeout):
    with selectors.DefaultSelector() as selector:
        selector.register(process.stdout, selectors.EVENT_READ)
        if not selector.select(timeout):
            raise AssertionError(f"Child process did not respond within {timeout} seconds")
    return process.stdout.readline().decode().strip()


@contextmanager
def serve(binary, share, port):
    log = share.parent / "server.log"
    with log.open("ab") as errors, subprocess.Popen(
        [binary, "--bind", LOOPBACK, "--port", str(port), share],
        cwd=share.parent, stdout=subprocess.PIPE, stderr=errors,
    ) as process:
        try:
            ready = process_line(process, 10)
            prefix = f"LISTEN {LOOPBACK}:"
            assert ready.startswith(prefix), (ready, log.read_text())
            actual_port = int(ready[len(prefix):])
            assert 0 < actual_port < 65536 and (port == 0 or actual_port == port)
            yield actual_port
        finally:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
                raise AssertionError("Server did not stop with an open connection") from None


def discover(port):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.settimeout(3)
        sock.sendto(b"NXN1?", (LOOPBACK, port))
        reply, peer = sock.recvfrom(1024)
        assert peer == (LOOPBACK, port)
        assert reply == b"NXN1!" + struct.pack("<H", port), reply


def request(sock, action, offset=0, size=0, path=b""):
    sock.sendall(struct.pack("<4sIQII", b"NXN1", action, offset, len(path) if path else size, 0) + path)
    header = bytearray()
    while len(header) < 16:
        part = sock.recv(16 - len(header))
        assert part, "Server closed before sending the status"
        header.extend(part)
    magic, status, count = struct.unpack("<4sIQ", header)
    assert magic == b"NXN1"
    return status, count


def check_split_images(share, port):
    for leaf in ("cart.xci","demo.nsp"):
        stem = "/" + leaf
        (share / (leaf + ".00")).write_bytes(b"abcd")
        part = share / (leaf + ".01")
        part.write_bytes(b"efgh")
        with socket.create_connection((LOOPBACK,port),timeout=3) as sock:
            assert request(sock,1,path=stem.encode()) == (0,8)
            assert request(sock,2,2,5) == (0,5)
            with sock.makefile("rb",buffering=0) as stream:
                data = bytearray()
                while len(data)<5:
                    chunk = stream.read(5-len(data))
                    assert chunk
                    data.extend(chunk)
                assert data == b"cdefg"
            part.write_bytes(b"replacement")
            assert request(sock,2,4,1) == (3,0)
        with socket.create_connection((LOOPBACK,port),timeout=3) as sock:
            assert request(sock,1,path=stem.encode()) == (3,0)
    print("Split NSP and XCI over TCP: cross-part read, replacement and reconnect passed.")


def check_io_errors(share, port):
    probe = share / "set/prepared/control.nacp"
    probe.write_bytes(b"0123456789")
    with socket.create_connection((LOOPBACK, port), timeout=3) as sock:
        status, size = request(sock, 1, path=b"/set/prepared/exefs/subsdk9")
        assert status and not size
        assert request(sock, 1, path=b"/set/prepared/control.nacp") == (0, 10)
        probe.write_bytes(b"12")
        status, size = request(sock, 2, offset=2, size=8)
        assert status and not size, "A shortened file was reported as a successful read"
    probe.unlink()


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--binary", type=Path, help="Test the packaged native executable instead of building it")
args = parser.parse_args()
with tempfile.TemporaryDirectory(prefix="brerun-pc-server-") as name:
    work = Path(name)
    share = work / "share"
    game = prepare_game(share)
    cache = work / "cache"
    cache.mkdir()
    client = build_client(work)
    if args.binary:
        binary = args.binary.resolve(strict=True)
    else:
        binary = work / "brerun-server"
        env = dict(os.environ, GOPROXY="off", GOWORK="off", GOTOOLCHAIN="local")
        env.setdefault("GOCACHE", str(work / "go-cache"))
        subprocess.run(["go", "build", "-o", binary, "."], cwd=ROOT / "tools/brerun-server",
                       env=env, timeout=180, check=True)


    with ExitStack() as cleanup:
        with serve(binary, share, 0) as port:
            discover(port)
            generation = verify_game(client, port, cache, game)
            check_io_errors(share, port)
            check_split_images(share, port)
            (share / "test.nup.001").write_bytes(b"01234")
            (share / "test.nup.002").write_bytes(b"56789x")
            subprocess.run([client, f"192.168.2.7:{port}", "--joined-nup"], check=True, timeout=10)
            print("Joined NUP over TCP: part boundary, EOF, cancellation passed.")
            interrupted = cleanup.enter_context(subprocess.Popen(
                [client, f"192.168.2.7:{port}", "--wait-for-disconnect"],
                stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1"},
            ))
            cleanup.callback(interrupted.kill)
            assert process_line(interrupted, 5) == "READING"
        # Resume the same open BreRun session after the server process has exited.
        interrupted.communicate(input=b"\n", timeout=8)
        assert interrupted.returncode == 0

    with serve(binary, share, port) as restarted:
        discover(restarted)
        assert verify_game(client, restarted, cache, game) == generation

print("BreRun PC Link: discovery, real client, split boundary reads, cache, live truncation, shutdown and restart passed.")
