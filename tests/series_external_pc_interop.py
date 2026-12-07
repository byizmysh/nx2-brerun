"""Run with nx2-usb-romfs/tools/net_image_server.py as the sole positional argument."""
import hashlib
import importlib.util
from pathlib import Path
import socket
import sys
import tempfile
import threading

from pc_interop_fixture import build_client, prepare_game, verify_game

if len(sys.argv) != 2:
    raise SystemExit("Pass the local path of the upstream net_image_server.py reference implementation.")
reference = Path(sys.argv[1]).resolve()
spec = importlib.util.spec_from_file_location("reference_nxn1", reference)
server = importlib.util.module_from_spec(spec)
spec.loader.exec_module(server)
server.say = lambda text: None

with tempfile.TemporaryDirectory(prefix="brerun-external-pc-") as name:
    work = Path(name)
    share = work / "share"
    game = prepare_game(share)
    cache = work / "cache"
    cache.mkdir()
    client = build_client(work)
    errors = []
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(2)
        listener.settimeout(8)
        port = listener.getsockname()[1]

        def serve():
            try:
                for _ in range(2):
                    conn, _ = listener.accept()
                    conn.settimeout(5)
                    server.serve(conn, str(share), "test")
            except BaseException as e:
                errors.append(e)

        thread = threading.Thread(target=serve, daemon=True)
        thread.start()
        verify_game(client, port, cache, game)
        thread.join(6)
        assert not thread.is_alive() and not errors, errors

print("PC reference server to scan and verified cache, split image reads, reconnection and cleanup passed.")
print("Reference SHA-256:", hashlib.sha256(reference.read_bytes()).hexdigest())
