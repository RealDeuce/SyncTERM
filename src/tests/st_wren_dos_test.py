"""Run a DOS terminal from a connected Wren key hook on an ordinary ANSI entry."""
from pathlib import Path
import shutil
import struct
import sys

from st_migrated_control_test import connection, receive


def prepare(root):
    scripts = root / "scripts"
    scripts.mkdir(exist_ok=True)
    addons = Path(__file__).resolve().parents[2] / "addons"
    for filename in ("lod_gterm.wren", "pit_terminal.wren"):
        shutil.copyfile(addons / filename, scripts / filename)

    directory = root / "dosbox-x" / "PIT"
    directory.mkdir(parents=True)
    # DOS starts an EXE with DS pointing to its PSP. Echo the command tail
    # (through its CR), then one received COM1 byte, leaving the rest for ANSI.
    code = bytes.fromhex(
        "be8100"        # mov si,81h
        "bafd03 ec a820 74fb"  # wait for COM1 transmit holding register empty
        "baf803 ac ee 3c0d 75ef"  # lodsb / out dx,al / cmp al,13 / jne
        "bafd03 ec a801 74fb"  # wait for COM1 line-status data ready
        "baf803 ec ee"  # echo received octet
        "b8004c cd21"   # exit
    )
    header = struct.pack("<14H", 0x5a4d, 32 + len(code), 1, 0, 2, 0x20, 0xffff,
                         2, 0x100, 0, 0, 0, 0x1c, 0)
    image = header.ljust(32, b"\0") + code
    (directory / "PROBE.EXE").write_bytes(image)
    pterm = directory.parent / "PIT417"
    pterm.mkdir()
    (pterm / "PTERM.EXE").write_bytes(image)
    lod = directory.parent / "LOD"
    lod.mkdir()
    (lod / "GTERM.EXE").write_bytes(image)


script = r'''
import "syncterm" for Session, Conn, Hook, Key, IOErr
var session = Session.current
var path = "s:\\pit\\probe.exe"
Hook.onKey(Key.f10) {|event|
  var status = session.runDos(path, "COM 1")
  Conn.sendText("DONE %(status)")
  return true
}
Hook.onKey(Key.f9) {|event|
  var wire = session.claimWire()
  var busy = session.runDos(path)
  wire.release()
  for (bad in ["C:\\PIT\\PROBE.EXE", "S:\\..\\PROBE.EXE", "S:\\PIT\\PROBE.BAT",
               path + "\0suffix"]) {
    if (session.runDos(bad) != IOErr.invalidArgument) Fiber.abort(bad)
  }
  if (session.runDos("S:\\PIT\\MISSING.EXE") != IOErr.notFound) Fiber.abort("missing EXE")
  for (args in ["x\0y", "a\nb", "a" * 126]) {
    if (session.runDos(path, args) != IOErr.invalidArgument) Fiber.abort("invalid tail")
  }
  if (busy != IOErr.busy) Fiber.abort("claimed wire")
  Conn.sendText("CHECKED")
  return true
}
Conn.sendText("READY")
'''
with connection(Path(sys.argv[1]), sys.argv[2], script=script, prepare=prepare) as (client, root, peer, send):
    receive(peer, b"READY")
    client.key("f9")
    receive(peer, b"CHECKED")
    for octet in (b"\x00", b"\xfe"):
        client.key("f10")
        receive(peer, b"COM 1\r")
        if octet == b"\xfe":
            client.command_key(48)
            client.wait_text("DOS Scrollback")
        send(octet + b"AFTER")
        assert receive(peer, b"DONE 0") == octet + b"DONE 0"
        client.wait_text("AFTER")
    client.key("f10")
    receive(peer, b"COM 1\r")
    client.key("escape", modifiers=2)
    receive(peer, b"DONE 0")
    send(b"RESUMED")
    client.wait_text("RESUMED")


# COM1 output from the stock 4.17 door (PIT417E.ZIP, PIT.EXE), from startup
# through the last cursor address before it waits for the remote terminal.
prompt = (Path(__file__).with_name("dosbox") / "pit417.bin").read_bytes()
with connection(Path(sys.argv[1]), sys.argv[2], options="WrenScripts=pit_terminal\nBPSRate=19200\n",
                prepare=prepare) as (client, root, peer, send):
    send(prompt.replace(b"GRAPHICS TERMINAL", b"GRAPHICS EMULATOR"))
    send(b"\x1b[5n")
    assert receive(peer, b"\x1b[0n") == b"\x1b[0n"
    for _ in range(2):
        # Split in the invitation and withhold the final cursor-address byte.
        split = prompt.index(b"GRAPHICS TERMINAL") + len(b"GRAPHICS")
        send(prompt[:split])
        client.wait_text("Please activate your")
        send(prompt[split:-1])
        client.wait_text("key to continue.")
        send(prompt[-1:])
        receive(peer, b"1 19200\r")
        send(b"!\x1b[5n")
        assert receive(peer, b"\x1b[0n") == b"!\x1b[0n"


# LoD 5.11's stock welcome starts GTERM ahead of the first version query.
# A session entering directly at the game menu can instead see the query first.
welcome = b"Welcome to Land Of Devastation. (C) 1991 Scott Baker. Version 5.11."
with connection(Path(sys.argv[1]), sys.argv[2], options="WrenScripts=lod_gterm\n",
                prepare=prepare) as (client, root, peer, send):
    send(welcome.replace(b"5.11", b"5x11") + b"\\HE\x08\\GF\x08\\GE!\x1b[5n")
    assert receive(peer, b"\x1b[0n") == b"\x1b[0n"

    send(b"\\\\G")
    client.wait_text("\\\\G")
    send(b"E\x08\x08\x08")
    receive(peer, b"COM 1 BAUD 9600\r")
    send(b"!\x1b[5n")
    assert receive(peer, b"\x1b[0n") == b"!\x1b[0n"

    # A menu refresh after DOS exits should keep the user in SyncTERM.
    send(b"\\GE\x08\x08\x08\x1b[5n")
    assert receive(peer, b"\x1b[0n") == b"\x1b[0n"

    send(welcome.replace(b"Devastation", b"Devasta\x1b[1mtion"))
    receive(peer, b"COM 1 BAUD 9600\r")
    send(b"?\x1b[5n")
    assert receive(peer, b"\x1b[0n") == b"?\x1b[0n"
