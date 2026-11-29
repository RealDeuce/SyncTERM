"""Exercise Settings > DOS Shell and inspect files through the host filesystem."""
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/testing"))
from syncterm_control import ALT
from syncterm_fixture import click_text, fixture, listener, receive, write_script


def prepare(root):
    upload = root / "uploads"
    upload.mkdir()
    (upload / "SOURCE.TXT").write_bytes(b"from upload\r\n")
    dosdir = root / "dosbox-x"
    dosdir.mkdir(exist_ok=True)
    # Report success from DOS only after the BIOS timer advances.
    (dosdir / "TICKS.COM").write_bytes(bytes.fromhex(
        "30e4 cd1a 89d3"  # BIOS clock, save the low tick word in BX
        "30e4 cd1a 39da 74f8"  # poll until DX differs
        "b259 b402 cd21 c3"))  # write Y to stdout, then exit
    (dosdir / "LINES.BAT").write_bytes(b"@echo off\r\nticks.com > TICK.TXT\r\n" + b"".join(
        b"echo History-%02d\r\n" % n for n in range(50)) + b"echo caf\x82\r\necho done > DONE.TXT\r\n")
    (dosdir / "MOUSE.COM").write_bytes(bytes.fromhex(
        "b81300 cd10"             # VGA 320x200 graphics
        "b800a0 8ec0 31ff"        # ES:DI = video memory
        "b80101 b9007d f3ab"      # fill the screen blue
        "31c0 cd33"               # reset the DOS mouse
        "b80500 31db cd33"        # read and clear left-button press count
        "85db 74f5"               # wait until the guest receives a press
        "b80300 cd10 b8004c cd21" # restore text mode and exit
    ))
    for dots, clock in ((8, "0c01"), (9, "24fe")):
        # Force VGA sequencer register 1 bit 0, independently of the BIOS
        # default. Put a horizontal rule and an A in the final two columns.
        (dosdir / f"DOT{dots}.COM").write_bytes(bytes.fromhex(
            "b80300 cd10"                   # BIOS mode 3, 80x25
            "bac403 b001 ee 42 ec" + clock + " ee"
            "b800b8 8ec0 bfdc01 fc"         # ES:DI = row 2, column 78
            "b8c41e ab b8412f ab"           # yellow rule on blue, white A on green
            "31c0 cd16 3c71 75f8"           # BIOS keyboard, wait for q
            "b80300 cd10 b8004c cd21"))
    (root / "syncterm.lst").write_text(f"UploadPath={upload}\n")


def drag(client, snapshot, start, end, *, grid=None, modifiers=0):
    m = snapshot.metadata
    columns, rows = grid or (m["columns"], m["rows"])

    def point(cell):
        x, y = cell
        return (m["destination_x"] + (2 * x + 1) * m["destination_width"] // (2 * columns),
                m["destination_y"] + (2 * y + 1) * m["destination_height"] // (2 * rows))

    client.mouse(*point(start), action=1, buttons=1, modifiers=modifiers)
    client.mouse(*point(end), buttons=1)
    client.mouse(*point(end), action=1)


def blue_graphics(f):
    return (f.metadata["columns"] == 1 and f.primary[0] & 0xffff00 == 0
            and f.primary[0] & 255 > 100 and len(set(f.primary)) == 1)


def check_dot_width(client, dots):
    client.text(f"dot{dots}")
    client.key("enter")
    width = 80 * dots
    left = 78 * dots

    def ready(frame):
        return (frame.metadata["columns"] == 1 and frame.metadata["plane_width"] == width
                and frame.primary[32 * width + left] & 0xffffff == 0x0000aa
                and frame.primary[32 * width + left + dots] & 0xffffff == 0x00aa00)

    guest = client.wait_for(ready)
    # VGA line graphics extend the horizontal-rule glyph to the cell edge.
    edge = 79 * dots - 1
    assert any((guest.primary[y * width + edge] & 0xffffff) == 0xffff55 for y in range(32, 48))
    m = guest.metadata

    def point(px, py):
        return (m["destination_x"] + (2 * px + 1) * m["destination_width"] // (2 * width),
                m["destination_y"] + (2 * py + 1) * m["destination_height"] // (2 * m["plane_height"]))

    client.command_key(48)
    history = client.wait_text("DOS Scrollback")
    assert history.metadata["cell_width"] == dots and history.metadata["plane_width"] == width
    client.key("escape")
    client.wait_for(ready)
    client.command_key(24)
    client.mouse(*point(edge, 40), action=1, buttons=1)
    view = client.wait_for(lambda f: f.metadata["columns"] == 80 and
                           f.primary[32 * width + left] == guest.primary[32 * width + left] ^ 0xffffff)
    assert view.metadata["cell_width"] == dots and view.metadata["plane_width"] == width
    for y in range(31, 49):
        for x in range(left - 1, edge + 3):
            mask = 0xffffff if left <= x <= edge and 32 <= y < 48 else 0
            assert view.primary[y * width + x] == guest.primary[y * width + x] ^ mask, (dots, x, y)
    client.mouse(*point(edge, 40), action=1)
    client.wait_for(lambda f: f.metadata["columns"] == 1 and f.clipboard == "─")
    client.command_key(24)
    client.text("q")
    client.wait_for(lambda f: f.metadata["columns"] == 1 and not ready(f))


with fixture(Path(sys.argv[1]), reports=sys.argv[2], settings="ScrollBackLines=20\n", prepare=prepare) as (client, root):
    for launch in range(2):
        click_text(client, client.wait_text("DOS Shell"), "DOS Shell")
        frame = client.capture()
        if "DOS Shell" in frame.text:
            click_text(client, frame, "DOS Shell")
        client.wait_for(lambda f: f.metadata["columns"] == 1 and len(set(f.primary)) > 1)
        if launch == 0:
            client.text("lines")
            client.key("enter")
            client.wait_for(lambda _: (root / "dosbox-x/DONE.TXT").exists())
            assert (root / "dosbox-x/TICK.TXT").read_bytes() == b"Y"
            client.command_key(48)  # Alt+B / Cmd+B
            view = client.wait_text("DOS Scrollback")
            assert "café" in view.text
            live_top = int(re.search(r"History-(\d+)", view.lines[0])[1])
            oldest = "History-%02d" % (live_top - 20)
            client.key("home")
            view = client.wait_text(oldest)
            assert view.lines[0].startswith(oldest)
            drag(client, view, (0, 0), (9, 0))
            client.wait_for(lambda f: f.clipboard == oldest)
            client.key("end")
            bottom = client.wait_text("café")
            row = next(y for y, text in enumerate(bottom.lines) if "History-48" in text)
            col = bottom.lines[row].index("History-48")
            client.key("escape")
            guest = client.wait_for(lambda f: f.metadata["columns"] == 1)
            grid = (bottom.metadata["columns"], bottom.metadata["rows"] - 1)
            drag(client, guest, (col, row), (col + 2, row), grid=grid)
            assert client.capture().clipboard == oldest
            client.command_key(24)  # Alt+O / Cmd+O reclaims the DOS mouse.
            drag(client, guest, (col + 8, row), (col + 9, row + 1), grid=grid, modifiers=ALT)
            client.wait_for(lambda f: f.clipboard.splitlines() == ["48", "49"] and f.metadata["columns"] == 1)
            client.command_key(24)
            drag(client, guest, (col, row), (col + 2, row), grid=grid)
            assert client.capture().clipboard.splitlines() == ["48", "49"]
            client.text("mouse")
            client.key("enter")
            graphics = client.wait_for(blue_graphics)
            client.command_key(24)
            drag(client, graphics, (0, 0), (2, 0), grid=grid)
            client.command_key(48)
            view = client.wait_text("DOS Scrollback")
            assert "café" not in view.text  # The VGA mode switch discarded the live text grid.
            client.key("escape")
            graphics = client.wait_for(blue_graphics)
            assert graphics.clipboard.splitlines() == ["48", "49"]
            client.command_key(24)
            drag(client, graphics, (0, 0), (2, 0), grid=grid)
            client.wait_for(lambda f: f.metadata["columns"] == 1 and len(set(f.primary)) > 1)
            for dots in (9, 8):
                check_dot_width(client, dots)
        lines = ["echo settings > SHELL.TXT", "copy U:\\SOURCE.TXT D:\\COPY.TXT",
                 "echo forbidden > U:\\WRITE.TXT", "echo cache > C:\\CACHE.TXT"]
        if "--runtime" in sys.argv[3:]:
            lines.extend("copy Z:\\APP\\" + name + " D:\\" + name
                         for name in ("DPMI16BI.OVL", "LTERM.DLL", "RTM.EXE"))
        if launch:
            lines = ["echo second > SHELL.TXT"]
        for line in [*lines, "exit"]:
            client.text(line)
            client.key("enter")
        client.wait_text("Directory: Name")
        assert (root / "dosbox-x/SHELL.TXT").read_text().strip() == ("second" if launch else "settings")
        assert (root / "downloads/COPY.TXT").read_bytes() == b"from upload\r\n"
        assert not (root / "uploads/WRITE.TXT").exists()
        assert (root / "cache/CACHE.TXT").read_text().strip() == "cache"
        if "--runtime" in sys.argv[3:]:
            for name in ("DPMI16BI.OVL", "LTERM.DLL", "RTM.EXE"):
                assert (root / "downloads" / name).read_bytes() == (Path(sys.argv[4]) / name).read_bytes()


def connected_menu(root):
    write_script(root, "main_menu", '''
import "syncterm_menu" for Menu
class MainMenu {
  static run(current, connected) {
    if (connected && Menu.load(null) == null) {
      if (Menu.dosShell() != 0) Fiber.abort("DOS shell failed")
    }
    return null
  }
}
''', "menu")


with listener() as server, fixture(
        Path(sys.argv[1]), reports=sys.argv[2], prepare=connected_menu,
        extra=[f"raw://127.0.0.1:{server.getsockname()[1]}"], settings="PromptSave=false\n",
        script='''
import "syncterm" for Conn, Hook, Host, Key
Hook.onKey(Key.f10) {|event|
  Host.editBBSList()
  Conn.sendText("RESUMED")
  return true
}
Conn.sendText("READY")
''') as (client, root), server.accept()[0] as peer:
    receive(peer, b"READY")
    client.key("f10")
    client.wait_for(lambda f: f.metadata["columns"] == 1 and len(set(f.primary)) > 1)
    for line in [r"echo online > C:\CACHE.TXT", "exit"]:
        client.text(line)
        client.key("enter")
    receive(peer, b"RESUMED")
    owner, = (root / "cache").glob("*/syncterm-cache-name.txt")
    assert owner.read_text() == "127.0.0.1"
    assert (owner.parent / "CACHE.TXT").read_text().strip() == "online"
    assert not (root / "cache/CACHE.TXT").exists()
