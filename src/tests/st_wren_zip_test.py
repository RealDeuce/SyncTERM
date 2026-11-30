#!/usr/bin/env python3
"""Exercise the ZIP binding through a connected Wren VM with independent ZIP fixtures."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause

import argparse
import os
from pathlib import Path
import struct
import sys
import warnings
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "testing"))
from syncterm_fixture import SOURCE, fixture, listener, receive


def prepare(root, available):
    downloads = root / "downloads"
    entries = root / "syncterm.lst"
    with entries.open("a", encoding="utf-8") as stream:
        stream.write(f"DownloadPath={downloads}\n")
    for name in ("output", "select", "crc-output", "linked", "tree", "vanishing"):
        (downloads / name).mkdir()
    if not available:
        (downloads / "unavailable").touch()
    with zipfile.ZipFile(downloads / "fixture.zip", "w", zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("nested/data.bin", b"\x00\xff" * 256)
        archive.writestr("empty/", b"")
        archive.writestr("good.won", b'{"answer":[42,true]}')
        archive.writestr("bad.won", b"[1,")
        archive.writestr("empty.bin", b"")
        archive.writestr("cafe\u0301.txt", b"unicode")
    crc = downloads / "crc.zip"
    with zipfile.ZipFile(crc, "w", zipfile.ZIP_STORED) as archive:
        archive.writestr("first.bin", b"first")
        archive.writestr("bad.bin", b"damaged")
        archive.writestr("last.bin", b"last")
        offset = archive.getinfo("bad.bin").header_offset
    data = bytearray(crc.read_bytes())
    name_size, extra_size = struct.unpack_from("<HH", data, offset + 26)
    data[offset + 30 + name_size + extra_size] ^= 1
    crc.write_bytes(data)
    (downloads / "crc-output" / "bad.bin").write_bytes(b"previous")
    with zipfile.ZipFile(downloads / "unusual.zip", "w") as archive:
        entry = zipfile.ZipInfo("link")
        entry.create_system = 3
        entry.external_attr = 0o120777 << 16
        archive.writestr(entry, b"target")
    with zipfile.ZipFile(downloads / "invalid-name.zip", "w") as archive:
        archive.writestr("valid.bin", b"valid")
        archive.writestr("../invalid", b"invalid")
    with warnings.catch_warnings():
        warnings.filterwarnings("ignore", "Duplicate name", UserWarning, module="zipfile")
        with zipfile.ZipFile(downloads / "duplicate.zip", "w") as archive:
            archive.writestr("same.bin", b"first")
            archive.writestr("same.bin", b"second")
    (downloads / "zero.zip").touch()
    (downloads / "source.bin").write_bytes(b"original")
    (downloads / "vanishing" / "old.bin").touch()
    (downloads / "tree" / "nest").mkdir()
    (downloads / "tree" / "empty").mkdir()
    (downloads / "tree" / "nest" / "é.bin").write_bytes(b"tree")
    (root / "outside").mkdir()
    (root / "outside" / "original").write_bytes(b"untouched")
    if os.name != "nt":
        (downloads / "linked" / "stale" / "child").mkdir(parents=True)
        (downloads / "linked" / "directory").symlink_to(root / "outside", target_is_directory=True)
        (downloads / "linked" / "file").symlink_to(root / "outside" / "original")
        (downloads / "tree" / "excluded").symlink_to(root / "outside", target_is_directory=True)
        os.link(downloads / "fixture.zip", downloads / "linked" / "archive-hardlink")
        os.link(root / "outside" / "original", downloads / "linked" / "plain-hardlink")
        (downloads / "link-tests").touch()


def check_results(root, available):
    downloads = root / "downloads"
    if not available:
        assert not (downloads / "unavailable.zip").exists()
        assert list((downloads / "output").iterdir()) == []
        return
    config = b'{"answer":[42,true]}'
    assert (root / "script-data" / "manifest.won").read_bytes() == config
    assert (downloads / "output" / "nested" / "data.bin").read_bytes() == config
    assert (downloads / "output" / "café.txt").read_bytes() == b"unicode"
    assert (downloads / "output" / "empty").is_dir()
    assert (downloads / "output" / "empty.bin").read_bytes() == b""
    assert {p.name for p in (downloads / "select").iterdir()} == {"nested", "good.won", "copy.bin", "safe.txt"}
    assert (downloads / "select" / "nested" / "data.bin").read_bytes() == b"\x00\xff" * 256
    assert (downloads / "select" / "copy.bin").read_bytes() == b"\x00\xff" * 256
    assert (downloads / "select" / "safe.txt").read_bytes() == b"invalid"
    assert {p.name for p in (downloads / "crc-output").iterdir()} == {"first.bin"}
    assert (downloads / "crc-output" / "first.bin").read_bytes() == b"first"
    assert {p.name for p in (root / "outside").iterdir()} == {"original"}
    assert (root / "outside" / "original").read_bytes() == b"untouched"
    if (downloads / "link-tests").exists():
        assert (downloads / "linked" / "file").is_symlink()
        assert (downloads / "linked" / "plain-hardlink").read_bytes() == config
    with zipfile.ZipFile(downloads / "mapped.zip") as archive:
        assert set(archive.namelist()) == {"paths/renamed.bin", "blank"}
        assert archive.read("paths/renamed.bin") == b"changed"
        assert archive.read("blank") == b""
        assert archive.testzip() is None
    with zipfile.ZipFile(downloads / "tree.zip") as archive:
        assert set(archive.namelist()) == {"nest/", "nest/é.bin", "empty/"}
        assert archive.read("nest/é.bin") == b"tree"
    with zipfile.ZipFile(downloads / "empty.zip") as archive:
        assert archive.namelist() == []
    assert not set(downloads.rglob("*.syncterm-tmp-*"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable")
    parser.add_argument("available", type=int, choices=(0, 1))
    parser.add_argument("--reports", required=True)
    args = parser.parse_args()
    source = (SOURCE / "src/scripting/wren_host/tests/zip.wren").read_text(encoding="utf-8")
    with listener() as server:
        entries = ("[ZIP test]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                   f"Port={server.getsockname()[1]}\nHidePopups=true\nNoStatus=true\n")
        with fixture(args.executable, entries=entries, script=source, reports=args.reports,
                     prepare=lambda root: prepare(root, args.available)) as (client, root):
            client.wait_text("ZIP test")
            client.key("enter")
            with server.accept()[0] as peer:
                receive(peer, b"ZIP-TEST-DONE")
                check_results(root, args.available)
                if args.available and (root / "downloads" / "link-tests").exists():
                    linked = root / "downloads" / "linked"
                    (root / "outside" / "child").mkdir()
                    (linked / "stale").rename(linked / "retired")
                    (linked / "stale").symlink_to(root / "outside", target_is_directory=True)
                    peer.sendall(b"#")
                    receive(peer, b"ZIP-LINK-SWAP-DONE")
                    assert list((root / "outside" / "child").iterdir()) == []
                    assert list((linked / "retired" / "child").iterdir()) == []


if __name__ == "__main__":
    main()
