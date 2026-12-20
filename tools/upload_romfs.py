#!/usr/bin/env python3
"""Stream a loose Switch 2 game or RomFS image to the full-SD FTP server."""
import argparse
import contextlib
import ftplib
import hashlib
from pathlib import Path
import re
import struct
import uuid

from recovery_guard import RECORDS, EXTERNAL_OWNER

BLOCK = 256 * 1024


def require(ok, message):
    if not ok:
        raise ValueError(message)


def name_ok(name):
    require(name and len(name.encode()) <= 160 and name[0] != '.' and name == name.strip(' .')
            and not re.search(r'[\x00-\x1f\x7f\\/:*?"<>|]', name), f"Invalid game folder name {name!r}")
    return name


def regular(path):
    require(not path.is_symlink() and path.is_file(), f"Expected a regular file at {path}")
    st = path.stat()
    return st.st_size, st.st_mtime_ns, st.st_ino


def sources(source):
    """Only copy the image and game resources. Never walk save or account folders."""
    require(not source.is_symlink(), "Choose the original file or folder")
    game = source.is_dir() and source.name.casefold() != "romfs.bin"
    image = source / "romfs.bin" if game else source
    require(not image.is_symlink(), "RomFS cannot be a symbolic link")
    extra = {}
    if game:
        exefs = source / "exefs"
        require(not exefs.is_symlink() and exefs.is_dir(), "Game folder needs exefs/")
        for leaf in exefs.iterdir():
            require(re.fullmatch(r'(?:main|main\.npdm|(?:rtld|sdk|subsdk[0-9])(?:\.stub)?)', leaf.name),
                    f"Unknown ExeFS file {leaf.name}")
            extra['exefs/' + leaf.name] = leaf
        require({'exefs/main', 'exefs/main.npdm'} <= extra.keys(), "Missing main or main.npdm")
        for name in ('icon.jpg', 'control.nacp', 'title.txt', 'version.txt', 'direct.txt'):
            file = source / name
            if file.exists():
                extra[name] = file
        for key, file in extra.items():
            size = regular(file)[0]
            if key.endswith('.stub'):
                require(size == 0 and key[:-5] not in extra, f"Conflicting ExeFS marker {file}")
            else:
                require(0 < size < 2**32, f"Invalid size of {file}")
    siblings = sorted(image.parent.glob('romfs.bin.*')) if image.name == 'romfs.bin' else []
    require(not (image.exists() and siblings), "Two RomFS layouts found")
    if image.is_dir() or siblings:
        paths = siblings or sorted(image.iterdir())
        prefix = 'romfs.bin.' if siblings else ''
        require(0 < len(paths) <= 64 and all(p.name == f'{prefix}{i:02}' for i, p in enumerate(paths)),
                "Use consecutive RomFS parts from 00 to 63")
    else:
        paths = [image]
    sizes = [regular(p)[0] for p in paths]
    require(all(s > 0 for s in sizes), "Empty input part")
    total = sum(sizes)
    with paths[0].open('rb') as f:
        header = f.read(80)
    require(len(header) == 80, "Missing RomFS header")
    h = struct.unpack('<10Q', header)
    require(h[0] == 80 and 80 <= h[9] <= total and all(80 <= h[i] <= total - h[i+1] for i in (1, 3, 5, 7)),
            "Not a complete RomFS image. Send NUP/NSP/NSZ/XCI archives through Transfers.")
    return paths, extra, total


def listing(ftp, path):
    return {name.casefold(): facts['type'] for name, facts in ftp.mlsd(path) if name not in ('.', '..')}


def check_idle(ftp):
    root = listing(ftp, '/')
    if EXTERNAL_OWNER in root:
        require('.layered' not in listing(ftp, '/' + EXTERNAL_OWNER),
                f"Finish donor recovery in {EXTERNAL_OWNER} first")
    if 'switch' in root:
        switch = listing(ftp, '/switch')
        for folder in ('nx2-brerun', 'nx2-brerun-test'):
            if folder in switch:
                require(not RECORDS.intersection(listing(ftp, '/switch/' + folder)), "Finish donor recovery in BreRun first")
    for folder in ('nx2-relink', 'nx2'):
        if folder in root:
            require(not RECORDS.intersection(listing(ftp, '/' + folder)), "Finish donor recovery first")
    return root


class Slice:
    def __init__(self, blocks, size):
        self.blocks = blocks
        self.left = size
        self.hash = hashlib.sha256()

    def read(self, size):
        if not self.left:
            return b''
        chunk = self.blocks(min(size, self.left))
        require(chunk, "Source became shorter during upload")
        self.hash.update(chunk)
        self.left -= len(chunk)
        return chunk


def upload(connect, source, game, part_size):
    name_ok(game)
    require(0 < part_size <= 4000 << 20, "Choose a part size of 1 to 4000 MiB")
    paths, extra, total = sources(source)
    before = {p: regular(p) for p in paths + list(extra.values())}
    count = (total + part_size - 1) // part_size
    require(count <= 64, "More than 64 parts. Use a larger part size.")
    target = '/Games/' + game
    work = '/Games/.brerun-upload-' + uuid.uuid4().hex
    expected = {}

    def send(ftp, name, read, size):
        chunk = Slice(read, size)
        ftp.storbinary('STOR ' + work + '/' + name, chunk, blocksize=BLOCK)
        require(not chunk.left, f"Short upload of {name}")
        expected[name] = (size, chunk.hash.digest())

    def verify(ftp, base):
        for name, (size, digest) in expected.items():
            sha = hashlib.sha256()
            remaining = size

            def receive(data):
                nonlocal remaining
                remaining -= len(data)
                require(remaining >= 0, f"Unexpected data in {name}")
                sha.update(data)

            ftp.retrbinary('RETR ' + base + '/' + name, receive, blocksize=BLOCK)
            require(not remaining and sha.digest() == digest, f"Readback failed for {name}")

    with connect() as ftp:
        if 'games' not in check_idle(ftp):
            ftp.mkd('/Games')
        require(game.casefold() not in listing(ftp, '/Games'), "The game folder already exists. Nothing overwritten.")
        ftp.mkd(work)
        print(f"Temporary folder {work}", flush=True)
        ftp.mkd(work + '/romfs.bin')
        if extra:
            ftp.mkd(work + '/exefs')
        for name, file in extra.items():
            with file.open('rb') as f:
                send(ftp, name, f.read, before[file][0])
        with contextlib.ExitStack() as stack:
            files = iter(stack.enter_context(p.open('rb')) for p in paths)
            current = next(files)

            def read(n):
                nonlocal current
                while current:
                    data = current.read(n)
                    if data:
                        return data
                    current = next(files, None)
                return b''

            for i in range(count):
                print(f"Sending {i+1}/{count}", flush=True)
                send(ftp, f'romfs.bin/{i:02}', read, min(part_size, total-i*part_size))
            require(not read(1), "Source grew during transfer")
        require(all(regular(p) == stamp for p, stamp in before.items()), "Source changed during transfer")
    with connect() as ftp:
        print("Checking SHA-256 before publication", flush=True)
        verify(ftp, work)
        check_idle(ftp)
        require(game.casefold() not in listing(ftp, '/Games'), "Another folder appeared. Staged files kept.")
        require(listing(ftp, work + '/romfs.bin') == {f'{i:02}': 'file' for i in range(count)},
                "Unexpected file in staged RomFS")
        ftp.rename(work, target)
    with connect() as ftp:
        verify(ftp, target)
    print(f"Verified {count} parts, {total} RomFS bytes at {target}/romfs.bin")
    if not extra:
        print("Only RomFS was supplied. The game also needs its original exefs/ folder.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path, help='Game folder including exefs/, or just a RomFS image')
    parser.add_argument('--host', required=True, help='IP address shown in full-SD FTP')
    parser.add_argument('--port', type=int, default=1425)
    parser.add_argument('--game', help='New folder name under SD:/Games')
    parser.add_argument('--part-mib', type=int, default=2048)
    args = parser.parse_args()
    source = args.source.absolute()
    name = args.game or (source.parent.name if source.name == 'romfs.bin' else source.stem if source.is_file() else source.name)

    def connect():
        ftp = ftplib.FTP(timeout=45)
        try:
            ftp.connect(args.host, args.port)
            ftp.login()
            return ftp
        except Exception:
            ftp.close()
            raise

    try:
        upload(connect, source, name, args.part_mib << 20)
    except (ftplib.Error, OSError, EOFError, ValueError) as error:
        parser.exit(1, f"Upload stopped. Check the printed folder before retrying. {error}\n")


if __name__ == '__main__':
    main()
