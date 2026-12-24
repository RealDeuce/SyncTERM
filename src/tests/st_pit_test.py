"""Exercise PIT graphics sessions through the bitmap console."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import argparse
import hashlib
import itertools
import json
from pathlib import Path
import socket
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "testing"))
from syncterm_fixture import click_text, fixture, listener

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "terminal/pit/tests"))
from packets import ACK, OFFER_415, YES, Door, entry, gameplay


ADVISORY_NAME = bytes.fromhex("18 02 00 50 00 f0 b2 04")
OPENING = bytes.fromhex("05 18 01 00 05 0a 1e 04 18 02 00 01 00 f0 e3 04") + ADVISORY_NAME


def receive(peer, expected):
    buf = bytearray()
    while len(buf) < len(expected):
        part = peer.recv(len(expected) - len(buf))
        assert part, (bytes(buf), expected)
        buf.extend(part)
    assert bytes(buf) == expected, (bytes(buf), expected)


# Original PITPCX.NDF VILLAGE.PCC, rectangle (160,0) through (239,99), between building hotkeys.
# The digest covers the independently extracted EGA indices in row order.
EGA = (0, 0xaa, 0xaa00, 0xaaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa,
       0x555555, 0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff)
VILLAGE = "c79835196f71ab9b12cfdace0cd3277f4792690d9b3354d1c43b3c467747d081"
# Entire GAMBLE1.PCC picture from PITPCX.NDF.
GAMBLING_LOBBY = ((0, 0, 640, 101), "e0f4fa1514461842b6cfe9a632de6a6b03d10a6d4051357a3a31f6a5aba8eb92")

# Remaining digests use original PTERM 4.17 screenshots, retaining one logical
# scanline per doubled EGA pair. The menu crops exclude the DOS mouse cursor.
FAST_LOGIN = "9ce7276ed1b7a2596436b03a076ef43778f7804d70a58fc9fa192af0c4791702"
SHOP = "f2765b2a170de8809ada3236cdb57f3cbc77d78598260ccec5e753a0aeebd9d4"
SHOP_MENU = "2ba6947734110da128366610c583078d9849cf142afb83193a1f9c87d3e86e16"
VILLAGE_MENU = "28ec3b1766c1abf12357213bd5c688c37597856a733280d89fa4d4c4fbce0b3a"
VILLAGE_STATS = "1813cc0814e1f24e5575edaaf78e1c07117586bec094a104d217e22b90ef75c8"
CATALOG_TITLE = "7fbfd0ab737ed4f58455e791934487e0fc006deaf19f6fadaa05c1aa82905931"
CATALOG_SCROLL = "958074a479fdb9624af255ff44d503e972f8b5e61e7c4766cdc1f4f3a7dbf791"
CATALOG_ROWS = ("1d251d555771543b58c5fc01943000d44870700f2bbd755813f2bfa6111b5bed",
                "7aabd342f3f058f3f3b14f12e750328e164538e4bd533a2acd201409de53540e")

# Attack and Fire from the original arena-moved-pterm.png. For empty
# ammunition, clear Fire's PIT.MNU bounds to EGA 7 as PTERM does at 0xe15d.
ARENA_ATTACK_FIRE = ((207, 146, 319, 172), "3ce668afd8c3e063a4b8c6bdda7e1a2f1f4a08bd19c9838ecda7a92cfbf77fdf")
ARENA_ATTACK_ONLY = ((207, 146, 319, 172), "b22b3fe8be9b7b1085da7c08da14f4ba9c754f0bf26144a28d61f272394f0513")
# Original ARENA-A.PCC, placed by PTERM's direction reader at (207,146).
ARENA_DIRECTIONS = ((207, 146, 431, 172), "39529d9460c2c9a211721dd9775ccef1df799cc2563b15b41faaad406c8ad5ca")
# The original arena-ready-pterm.png shows the opponent panel and both poses.
# The Thief is two tiles farther east in this replay, over identical floor pixels.
ARENA_ENTRY_SCREENS = {
    2024: (((438, 104, 634, 150), "4156c85410af4fa86ac1e740b4b52577243fb01a2cc8639ec929ae106090c57a"),),
    2046: (((180, 70, 200, 80), "c2979db95e3c12017a00f1604e866078d3d6f3864de4664711e2c2b1898ad776"),
           ((260, 70, 280, 80), "409be187730d36a163523383a7f8edb48935b871b62086cb397b5d61d92dcdb8")),
}
ARENA_RANGED_TURNS = {
    2057: (ARENA_ATTACK_FIRE,),  # Fire direction cancelled.
    2157: (ARENA_ATTACK_ONLY,),  # Burst used the last bullet.
    # First east step, including both the vacated and occupied tiles.
    2175: (ARENA_ATTACK_ONLY,
           ((180, 70, 220, 80), "1ef11cffd956c3932e825cadf8ce3aa6912e4265aa042152d230757e3637c73a")),
}


def region(frame, bounds, digest):
    if (frame.metadata["plane_width"], frame.metadata["plane_height"]) != (640, 200):
        return False
    for plane in (frame.primary, frame.alternate):
        indices = bytearray()
        left, top, right, bottom = bounds
        for y in range(top, bottom):
            for value in plane[640*y + left:640*y + right]:
                rgb = (value if value & 0x80000000 else frame.palette[value]) & 0xffffff
                if rgb not in EGA:
                    return False
                indices.append(EGA.index(rgb))
        if hashlib.sha256(indices).hexdigest() != digest:
            return False
    return True


def village(frame):
    return region(frame, (160, 0, 240, 100), VILLAGE)


def host_point(frame, x, y):
    m = frame.metadata
    px = m["destination_x"] + (2*x+1) * m["destination_width"] // (2*m["plane_width"])
    py = m["destination_y"] + (2*y+1) * m["destination_height"] // (2*m["plane_height"])
    return px, py


def point(client, frame, x, y, action, buttons):
    client.mouse(*host_point(frame, x, y), action=action, buttons=buttons)


def presented_region(frame, bounds, digest):
    left, top, right, bottom = bounds
    indices = bytearray()
    for y in range(top, bottom):
        for x in range(left, right):
            px, py = host_point(frame, x, y)
            rgb = frame.rgb[py * frame.metadata["output_width"] + px] & 0xffffff
            if rgb not in EGA:
                return False
            indices.append(EGA.index(rgb))
    return hashlib.sha256(indices).hexdigest() == digest


def click(client, frame, x, y, buttons=1):
    point(client, frame, x, y, 1, buttons)
    point(client, frame, x, y, 1, 0)
    # Park the software cursor outside the next reference crop.
    point(client, frame, 639, 199, 0, 0)


def check_menu_font(frame, height):
    # Literal S from the bundled CP437 English font at each native height.
    rows = {8: "78cce0701ccc7800", 16: "00007cc6c660380c06c6c67c00000000"}
    assert (frame.metadata["cell_width"], frame.metadata["cell_height"]) == (8, height)
    y, x = next((y, line.index("SyncTERM Online Menu")) for y, line in enumerate(frame.lines)
                if "SyncTERM Online Menu" in line)
    cell = frame.cells[y * frame.metadata["columns"] + x]
    stride = frame.metadata["plane_width"]
    for plane in (frame.primary, frame.alternate):
        for dy, bits in enumerate(bytes.fromhex(rows[height])):
            start = (height * y + dy) * stride + 8 * x
            expected = [cell.foreground if bits & (0x80 >> dx) else cell.background for dx in range(8)]
            assert list(plane[start:start + 8]) == expected, (height, dy, bits)


def catalog(frame, selection):
    return (region(frame, (92, 10, 547, 21), CATALOG_TITLE)
            and region(frame, (218, 28, 249, 95), CATALOG_SCROLL)
            and region(frame, (256, 29, 539, 99), CATALOG_ROWS[selection]))


def shop(frame):
    return (region(frame, (160, 0, 240, 100), SHOP)
            and region(frame, (6, 130, 264, 185), SHOP_MENU)
            and region(frame, (283, 101, 640, 188), VILLAGE_STATS))


def village_menu(frame):
    return (village(frame) and region(frame, (6, 116, 264, 185), VILLAGE_MENU)
            and region(frame, (283, 101, 640, 188), VILLAGE_STATS))


def pointer_reply(client, peer, chunk, actions):
    if not actions:
        return False
    key, position, ready = actions[0]
    marker = bytes((5, 24, 1, 0, ord(key)))
    if marker not in chunk:
        return False
    begin = chunk.index(marker)
    receive(peer, chunk[:begin])
    frame = client.wait_for(ready)
    if key == "W":
        click(client, frame, 630, 197)
        click(client, frame, *position, buttons=4)
        # Original mouse-cursor-near and mouse-cursor-far PTERM captures.
        near, far = (60, 15, 76, 23), (370, 80, 386, 88)
        point(client, frame, *near[:2], 0, 0)
        near_ink = "d900f5d1d543a6a9930f0ec6cc20008e3b0ef915d8a911af642cacc496e99a07"
        near_floor = "62657cf869dbd582248b36a268eb691425839a51a3f29ab68e722ff85581957a"
        far_ink = "1f49bc2a509f4acc287106c28886d8db8f2fe9d180108be3e048ba5daa95ba8e"
        near_frame = client.wait_for(lambda f: presented_region(f, near, near_ink))
        assert region(near_frame, near, near_floor)
        # Exercise distinct host pixels within the same logical scanline when scaled.
        px, py = host_point(near_frame, *near[:2])
        m = near_frame.metadata
        top = m["destination_y"] + (near[1] * m["destination_height"] + 199) // 200
        for n in range(8):
            client.mouse(px, py if n % 2 else top)
        settled = client.wait_for(lambda f: f.metadata["events_dequeued"] >= m["events_dequeued"] + 8)
        # The live minute counter can cross a boundary during input.
        clock = slice(188 * 640, 198 * 640)
        if near_frame.primary[clock] == settled.primary[clock]:
            assert settled.metadata["generation"] == m["generation"]

        started = time.monotonic()
        for x in range(100, 220):
            point(client, frame, x, 52, 0, 0)
        point(client, frame, *far[:2], 0, 0)
        far_frame = client.wait_for(lambda f: presented_region(f, near, near_floor)
                                    and presented_region(f, far, far_ink))
        frames = far_frame.metadata["generation"] - settled.metadata["generation"]
        assert frames <= 2 + 100 * (time.monotonic() - started), frames
        # PIT's hold control enters Weapon Shop by dragging onto its hitbox.
        point(client, frame, 4, 118, 1, 1)
        point(client, frame, *position, 0, 1)
        point(client, frame, *position, 1, 0)
        point(client, frame, 639, 199, 0, 0)
    else:
        click(client, frame, *position)
    # The original recording used the keyboard for Fast Login. Clicking Yes
    # sends its uppercase shortcut, as in the later native PIT.MNU clicks.
    expected = bytes.fromhex("05 18 01 00 59 56 1e 04") if key == "y" else chunk[begin:]
    receive(peer, expected)
    actions.pop(0)
    return True


# PTERM 4.17 offline challenge, in offer order. Each digest covers the whole
# opaque dialog, including the comparison fields and both action buttons.
OFFERS = (
    ("T", "94db93ead085ae2c304022c63cb584f42df2f9d12b7c8eaf645e64f1f7a79eed"),
    ("L", "3c78140442f39b9240ede2e86c943fdf76d658b4810a19caa4132795b42f119e"),
    ("L", "85c7a95b518d8715b4f6eb56f338e23d17d9bec1a82d11128953cadfd34bccd4"),
    ("T", "055919d8c6f27ad85f324d8ea6333a1d010cd7b0dd7970493e931a81980aaa3c"),
)


def offer_reply(client, peer, chunk, offers):
    # The fixture's raw entries are the rank and the empty victory comment.
    prefix = len(chunk) - len(chunk.lstrip(b"\x06"))
    receive(peer, chunk[:prefix])
    data = chunk[prefix:]
    if data in (b"1\r", b"\r"):
        if data.startswith(b"1"):
            client.text("1")
        client.key("enter")
    elif data.startswith(b"\x05\x18\x01\x00") and data[4] >= 32:
        key = chr(data[4])
        if key in ("T", "L"):
            expected, digest = next(offers)
            assert key == expected
            frame = client.wait_for(lambda f: region(f, (11, 45, 627, 153), digest))
            click(client, frame, 175 if key == "T" else 460, 133)
        else:
            client.text(key)
    receive(peer, data)


# Original PTERM 4.17 screens after the indicated keystrokes. The sale dialogs
# include the quote, both lines of prose, buttons and (for Hands) the portrait.
SALE_DIALOG = (147, 53, 491, 146)
VILLAGE_PANEL = (283, 101, 640, 188)
REFUSAL = (119, 29, 519, 86)
# Both withdrawal captures start with one loss, and leave two active Thieves.
WITHDRAWAL_PANEL = (VILLAGE_PANEL, "853597adadf589d0075020f87101b9e4f0bd2984e41308cec584f9087bc85771")
# Original PTERM left clicks dismiss two pages and then choose Today in the restored log.
SCREEN_CLICKS = {
    "multiline-page-unavailable": {4: (620, 180)},
    "multiline-page-boundaries": {22: (500, 173)},  # Quit from the restored chat menu.
    "multiline-checkpoints-pending-log": {2: (637, 198), 4: (290, 158), 5: (178, 160)},
    "mouse-registration": {0: (270, 115), 1: (522, 47), 2: (326, 66), 6: (620, 180)},
    "returning-dark-avenger": {1: (620, 180)},
}
LOCAL_DISMISSALS = {
    "display-arena-save": ((165, 58, 473, 139), "ebd7da842b7d48192423988c9134b9762f0acc6d9215100213c7cdbe9922dcde"),
    "display-arena-forfeit": ((165, 58, 473, 139), "7539b77c5262c29913ca55fc51205de5ba9aa35632b943ca2cc2f3432894d0b4"),
}
WAGER_DIALOG = (195, 62, 441, 133)
WAGER_FIELDS = (219, 90, 424, 119)
# Original reel windows and raised handle before each result record.
SLOT_SPIN = {
    0x60f: "52fe3f197e8416961ea23b042b9c230fe33621035847ec2d118dfb8572fd21a6",
    0x618: "fd1d29bcc669b0e292315525d4e152ec1823bebd11f04309a9bc9df0a840f3a4",
    0x61f: "cecc6c595c47a8454d128a9bc9f865481e5dea8954782e9677f26aa5ceb8348a",
}
CLASS_CAPTURES = {"custom-magic-classes": "display-magic-shop",
                  "custom-arena-classes": "display-healer-options-arena"}
ARENA_CAPTURES = ("audio-arena-defeat", "arena-walk", "arena-ranged-native-depletion",
                  "display-arena-save", "display-arena-forfeit", "bbs-handoff-arena-save", "arena-enemy-retreat-typed",
                  "arena-level-50-attacks", "arena-level-cutoff-native-terminate-missing")
MESSAGE_CAPTURES = ("multiline-checkpoints-tavern-poor", "multiline-page-unavailable",
                    "returning-login-probe-ten", "returning-login-probe-corrupt")
BOUNDARY_CAPTURES = (*MESSAGE_CAPTURES, *CLASS_CAPTURES, *ARENA_CAPTURES, "equipment-shop-native-projectile-wrap", "magic-shop-native-wrap",
                     "multiline-page-boundaries", "returning-dark-avenger", "returning-consecutive-ambushes",
                     "avenger-expiry-417", "avenger-expiry-418", "avenger-expiry-current",
                     "player-state-three-multiline", "multiline-no-weapon-417", "multiline-no-weapon-418",
                     "multiline-no-weapon-418-cancel", "multiline-no-weapon-418-aim")

# PTERM 4.17 scene 104 uses the same boxed notice for arena resume and both
# ambushes. Start with the original arena-resume-pterm.png box and replace only
# the caption with the original MENU9.FNT glyphs, at PTERM's 0x27e21 coordinates.
# The two messages are stored at DS:42c4 and DS:42df in the unpacked executable.
AVENGER_NOTICE = ((189, 80, 449, 119), "bd21f112b85ca5568fa37f3b6a57058a45d0a5f2495133130e988201391ee6fb")
ASSASSIN_NOTICE = ((189, 80, 449, 119), "e6a0048c2ce3bd61d19132ad3c9ee3f78af546cde77ee1dc2885ec9a80a17855")
# The busy-player caption at DS:42a2 uses the same PTERM notice routine.
BUSY_NOTICE = ((189, 80, 449, 119), "c99266da4a7149bef302cd6cbd45743f0c05dfc2d17321fdc7a1195363c08a6f")

# Button interiors constructed from original MENU9.FNT at PTERM's 0xbb8b
# label origin. Checked the same layout against arena-item-categories,
# arena-item-potions and arena-lobby-before from the original DOS captures.
CAFE_OPTION = ((204, 84, 316, 93), "db8451f639608bf9ca7cef807a4e337960c73fce91855b0b6f42ef0b895b3524")
BANDITS_OPTION = ((7, 119, 92, 128), "04f78d7a582ea774989438539ae35f762376eeada7c604f668944cd7d9314ded")

# PTERM 4.17 message coordinates and the original MENU9/CHG9 font rasters.
# The page fixture uses multiline-page-native-node1 through the first rejected
# page and its dismissal, then the recorded Quit sequence from multiline-page-boundaries.
SCREEN_CHECKS = {
    "arena-level-cutoff-native-terminate-missing": {
        # First line of scene 92's announcement, drawn with the original MENU9.FNT.
        7: ((135, 51, 438, 60), "f2e4277fc65100c40059604b5cad3b0ccebb5fc334b6d335386e1734cc95a74b"),
    },
    "multiline-page-unavailable": {
        4: ((194, 76, 429, 85), "af1054f897d290756dcb84a4621401221e66217c1515596608182b4a4dbea7ae"),
        5: ((149, 71, 191, 121), "8465830825be485d6332b62c4262faa0335d76185fc5d6868edf17ea13789fc6"),
    },
    "multiline-checkpoints-tavern-poor": {
        **dict.fromkeys(range(3, 7), ((9, 122, 276, 131), "5174001f1a3f072c9dcd3b4f8772bb699dd2259cc98681d826258d9b36e11e18")),
        7: ((9, 122, 276, 131), "a22bf2b27bb5a256d17db52ed1744e7e560fd97addbfef72138bfc64bd4a64f1"),
    },
    "returning-login-probe-ten": {
        2: ((65, 146, 215, 155), "a8d41614d3f62be99b82d4ee2743073717ee4c47dd5c362be6994d8e1145a2bd"),
    },
    "returning-login-probe-corrupt": {
        0: ((132, 67, 492, 76), "f14d1b7dd0f9f1bf94fa53bd025f24ec267f25be51c7903f9a796d9215af410e"),
    },
    "custom-magic-classes": {
        5: CAFE_OPTION,  # Buy, Identify and Sell offer the same mixed-case category.
        6: ((84, 68, 565, 77), "10ba1c6ea1cac2a20c75faf2f55d1fbde2ca88dbc23a282dabeafc9c12b39b54"),  # BUY ITEM: CAFé
        11: CAFE_OPTION,
        12: ((53, 66, 586, 75), "ce57f86d333f85156f86a548ae85e76fcdd201427563da41bcc3fcc10757549f"),  # IDENTIFY CAFé MENU
        16: CAFE_OPTION,
        17: ((53, 66, 586, 75), "48c43d1c3be9d155b1b4cb3a39c6a5d15512ef8a9400b400af8d6efc29014d14"),  # SELL CAFé
    },
    "custom-arena-classes": {2: BANDITS_OPTION, 4: BANDITS_OPTION, 6: BANDITS_OPTION},
    "player-state-three-multiline": {0: BUSY_NOTICE},
    "returning-dark-avenger": {1: AVENGER_NOTICE},
    "avenger-expiry-417": {1: AVENGER_NOTICE},
    "avenger-expiry-418": {1: AVENGER_NOTICE},
    "avenger-expiry-current": {1: AVENGER_NOTICE},
    "returning-consecutive-ambushes": {1: AVENGER_NOTICE, 5: ASSASSIN_NOTICE},
    "mouse-registration": {
        0: ((225, 110, 415, 121), "46c752cd20579430a11fd899bb918fa8ad179b2cbabafd7185956798114add8a"),
        1: ((7, 9, 631, 128), "9088904e9b553bf9b5a2bb668661a33b238e13abd3f40edd68e7da27b19c7d77"),
        2: ((7, 9, 631, 128), "dd3e35573fc3f0f8dccaed7bde812e2d42235148b66779d56bf9ba4c58e8844b"),
        3: ((7, 9, 631, 128), "ee172ef0ac5ab471fe3f7335613ea5ce2f6fc53a2793bdbab559e71c5f43af93"),
        6: ((7, 128, 631, 188), "aafdc6637d87911a0dce00532a4cf6ef4cce236c037c0c3e672d7acfaebf64a4"),
        # Fast Login after dismissing the notice, including the top of the footer.
        # The mouse from the dismissal is at (620,180).
        7: ((0, 128, 616, 189), "6e0ae797092978ab5daea492198d55e9da75a06da8ce37978b26d2a44a86cfef"),
    },
    "display-gambling": {
        # Entry, then Quit from blackjack, stud, craps, slots and roulette.
        **dict.fromkeys((2, 10, 17, 24, 31, 38), GAMBLING_LOBBY),
        39: ((160, 0, 240, 100), VILLAGE),
    },
    "display-gambling-slots-spin": {},
    "bbs-handoff-arena-save": {},
    "display-battle-log-instructions": {
        2: ((21, 31, 623, 151), "eccd8d41968fe2d78f68589d2898bec1bfa9c717bed480a85a5f9256709be78c"),
    },
    "roulette-wager-reedit": {
        10: (WAGER_FIELDS, "756fef404c2a96d06f4ed4b7b1a18bd5cb639d22b5b5bffe3297be5cd145ed10"),
        14: (WAGER_FIELDS, "dbf5433c315c05c3fd29eef1eb83901b6051dfe4d32303bf1dec9ebd7e2d2071"),
        16: (WAGER_FIELDS, "4c2a02cc2b9f335795dc99197fdbb83d90cb3db3412904353fa22fe81457cae9"),
    },
    "display-gambling-local-wager": {
        4: (WAGER_DIALOG, "d1788b58f8421eb40c2b2c0ebbadae639cb89ae80ef4c4be9ac5976658e4f697"),
        6: (WAGER_DIALOG, "8820a08215000b684fc2e7009e1e993f67a8b043289550c961c7519c1031a50b"),
        8: (WAGER_DIALOG, "ed1c80322dd683df060b29a12e658944e95cc9c54e6213a9389ad91e9dccd07b"),
    },
    "display-arena-save": {1: ((170, 72, 470, 126), "a38848439c175d6f3195de9e1f33b10b2acab86acc5127b22476f17fb59cae5f")},
    "display-arena-forfeit": {1: ((170, 72, 470, 126), "a38848439c175d6f3195de9e1f33b10b2acab86acc5127b22476f17fb59cae5f")},
    "display-hangup-penalty": {1: ((80, 16, 560, 151), "692e688c584db6cad1f404f9dee90010b00a37c0181016e21343704d0333659e")},
    "multiline-checkpoints-pending-log": {
        2: ((112, 64, 526, 112), "6b19f806c4c3230cce4f49c5eda567868ea509d405b7364ab8cf60a1ee5d4519"),
        4: ((112, 64, 526, 112), "4ccc3f3de97132315dc8f562ce8a71c25cc8c28290159a9f9e0ee275945e1a51"),
        5: ((112, 64, 526, 112), "028fd3836fd985ed2bcc0c4bb37dd6869a6b28e3b6afaa97e494b94a599c6692"),
    },
    "multiline-challenge-control-node1": {
        3: ((153, 61, 486, 72), "567ae0f0a7dbf92f103130caf5df42bbb0c1df261d21d6de7963482dfb5a6f3d"),
        # The response and status fields from PTERM's 0x22b1d failure dialog.
        10: ((244, 91, 470, 111), "3a867c6860f66caedc617dc76e01d50afe19357f389aec1619ea95343486a0a3"),
        15: ((244, 91, 470, 111), "8add4a71595406a8c4b78303af22a503033314db3c6b86884d258e42c601b5c1"),
        20: ((244, 91, 470, 111), "582bef42e258fee0f0335cbacb14a030f221def02715487188133221fe2451ff"),
    },
    # Thief name and equipment, from arena-walk-0-pterm.png.
    "arena-exit-native-mercy": {
        2: ((438, 104, 634, 150), "4156c85410af4fa86ac1e740b4b52577243fb01a2cc8639ec929ae106090c57a"),
        4: ((6, 174, 319, 184), "9b89a29e83ffe4d7fd800a39d28e2620218442c61d97619bfa532052721f26f2"),
        5: WITHDRAWAL_PANEL,
    },
    # PTERM resurrection-killer capture. Exclude the cursor at (0,0) and the clock.
    "returning-resurrection-killer": {
        1: ((0, 7, 640, 188), "799085afdf7540e70517200aa8c5c0ae9c0ea606deb3641c7fcb045a9e887f73"),
    },
    # PTERM's original lobby, both dialogs, and the active caller after each Quit.
    "display-healer-options-arena": {
        2: ((0, 8, 640, 188), "bf9dd59ed504dd60defae9eb61c005227651eb74f96adc743863bef6a3fab12a"),
        3: ((0, 8, 640, 188), "c97835eb6d237d280ae0055983931bc9eaded64d119abe44be4c2ebc5b1163e6"),
        4: ((0, 8, 640, 188), "bf9dd59ed504dd60defae9eb61c005227651eb74f96adc743863bef6a3fab12a"),
        5: ((0, 8, 640, 188), "ddc2f63e33ffdbaade2b8ed94a0043a5b7a06bf8326dd426afe85d50b975c7d3"),
        6: ((0, 8, 640, 188), "bf9dd59ed504dd60defae9eb61c005227651eb74f96adc743863bef6a3fab12a"),
    },
    "audio-arena-defeat": {},
    # PIT/PTERM 4.17 DOS pair, S/N then S/Y, before the next framed key.
    "village-character-reset": {
        2: ((0, 8, 640, 188), "8a2b318da5c032bc9bcbc1d318d76ad5812414f0cdaea2e660a5468f8cb42295"),
        3: ((0, 8, 640, 188), "f42521bacffd37e030cdb8a0136cdc37f662ad6eadc99fbd80a4b9bca00817be"),
        4: ((0, 8, 640, 188), "8a2b318da5c032bc9bcbc1d318d76ad5812414f0cdaea2e660a5468f8cb42295"),
        5: ((0, 8, 640, 188), "749bf01d1392c67e41d353c8dfb2e5db6d6d029beb5263aaee08f958ab892782"),
    },
    # Original arena-walk-0 through arena-walk-5 frames, covering the complete
    # playfield, combat panels and action buttons above the persistent footer.
    "arena-walk": {
        i + 2: ((0, 0, 640, 188), digest) for i, digest in enumerate((
            "ce8c05bb04ae3c08f9c1155fda0db8b06180e08d8fa3e728957e6eafb12c912e",
            "0a559c3971b064d451b7923762f7d9d356daeb61b69a67a30314830fdaab4537",
            "1e9e3f20a2c5ccc6ab9de3fa857cb03e8cb1efcdfe96a8800eb5630bf2c75249",
            "4d0d8ab746ff36ec608375243a699756c29ead89d295031a9cc611d2c6e19cd0",
            "9ffb541794ca97642f91919f134008783373b284a2ce9eee85773b3d60276bb6",
            "ee7f9bad385d9cfa6dd1db659e79eafdbeb65d7e698a4ba72fca3f2b49d9d672",
        ))
    },
    "arena-enemy-retreat-typed": {2: ((160, 0, 240, 100), VILLAGE)},
    # Variant of pit418-arena-kill-promotion. The last attack in the saved
    # round earns level 50. The door accepts A without a direction until
    # the refresh, then expects three A/1 pairs and a pass on the next turn.
    "arena-level-50-attacks": {7: ARENA_DIRECTIONS, 9: ARENA_DIRECTIONS, 11: ARENA_DIRECTIONS},
    "arena-exit-native-retreat": {8: WITHDRAWAL_PANEL},
    "arena-projectile-style-1": {},
    "multiline-no-weapon-417": {6: ARENA_ATTACK_ONLY, 7: ARENA_DIRECTIONS},
    "multiline-no-weapon-418": {6: ARENA_ATTACK_ONLY},
    "multiline-no-weapon-418-cancel": {6: ARENA_ATTACK_ONLY},
    "multiline-no-weapon-418-aim": {6: ARENA_ATTACK_ONLY, 7: ARENA_DIRECTIONS},
    "arena-ranged-native-depletion": {
        3: ARENA_DIRECTIONS,
        17: (VILLAGE_PANEL, "fcfc1152aca6579768f4b59fb5551ac554b45c83605e7d79afe22c46b49e1c78"),
    },
    "equipment-shop-native-hands": {
        3: (SALE_DIALOG, "a63d17d3afba193f7bfbde0a282e17a359bb2950297c2fd3719fc2ed42fbf797"),  # offer 50
        4: (SALE_DIALOG, "475e36d3c7cb8af381414a6b3e62dbd505db51644008de9eea50d410c01f396d"),  # offer 55
        5: ((147, 39, 491, 160), "f88ae551210f9b6fd2145d0416123e28c51cb492b5c89bc3d3cc8c564e3eb3de"),  # troll
    },
    "equipment-shop-native-sell": {
        7: (SALE_DIALOG, "fd1286e4d12a027dfa5e151a63a211b7fb1a3404d59b1ef26738e3c955acbe6a"),  # fourth haggle
        18: (VILLAGE_PANEL, "05bd460f1ce2017d62af3f966bacca0946f02805a4b10a2e7114a81abc39facd"),  # 1223 gp.
    },
    "equipment-shop-native-projectile-wrap": {
        # Original PTERM 4.17: Up from the first row, Down from the last,
        # then Up again and an unbound Z before buying.
        4: ((256, 29, 539, 89), "0f7ae23bc91a956be23cd5574604c6fbd1d0309b57d32e6b539399e0477edea7"),
        5: ((256, 29, 539, 89), "d1b94d427da720e01e4cb044acecea5cffb3d5b798094f33662985ddd0ba44dd"),
        7: ((256, 29, 539, 89), "0f7ae23bc91a956be23cd5574604c6fbd1d0309b57d32e6b539399e0477edea7"),
        9: ((6, 130, 640, 185), "0b12dca05178c2ff76bd574a4afed7637e8d2d2aa53fa07a497d9e24c7048919"),  # Shop, 109A and 1000 gp.
    },
    "magic-shop-native-wrap": {
        # PTERM highlights the last ring, first ring, then last ring again.
        5: ((539, 117, 547, 125), "cb4cdf1351c7b7812e52b873640ab20bd748a7142ffec144b18439bc8b833924"),
        6: ((539, 87, 547, 95), "cb4cdf1351c7b7812e52b873640ab20bd748a7142ffec144b18439bc8b833924"),
        7: ((539, 117, 547, 125), "cb4cdf1351c7b7812e52b873640ab20bd748a7142ffec144b18439bc8b833924"),
        9: ((438, 174, 496, 184), "4eb9f6b4dc2b46a98d84ce0bba5ed1d68e4579e6d838de227351afbd24907af5"),  # 75000 gp after buying Penchand.
    },
    "multiline-page-boundaries": {
        3: ((109, 34, 118, 142), "2bc6ea5bc4c5060774036b3d87507b643282ca5feda0690e7923f19af6138206"),  # Options at Joystick.
        4: ((109, 34, 118, 142), "3e8dfdfba1dfd3b0f085c4a6728c24a896ab6bfa46dae58a6a39daca39cea1f8"),  # Options back at Alias.
        9: ((149, 71, 191, 121), "8465830825be485d6332b62c4262faa0335d76185fc5d6868edf17ea13789fc6"),  # Up and Prev at the top.
        14: ((149, 71, 191, 121), "0ca9d6cd605d7809080991faab49a02d81e4ae58dd15a755adb51fe9d623adf0"),  # Down leaves node 4 selected.
        17: ((149, 71, 191, 121), "82f4a1baeab0acf107301a90d89623e26a7153b3d04f09fbbbbf74b32cbecd84"),  # Down and Next leave node 8 selected.
        19: ((149, 71, 191, 121), "5bb64d5645bc9d69b6e52f1d1b5669d4de3d5acec8413cc41a494b3066cea25d"),  # Prev retains the relative row.
        20: ((149, 71, 191, 121), "60733e07ab2937db385999c702ffd82cf6a4d4477de19e3fa8921c705afe92e5"),  # Bottom selects node 8.
        21: ((149, 71, 191, 121), "8465830825be485d6332b62c4262faa0335d76185fc5d6868edf17ea13789fc6"),  # Top selects node 0.
        22: ((424, 168, 618, 178), "073824e882a4b5904223f9a95c42dc4c77ee667fa89285bdec50b710e9f121bf"),  # Restored chat Quit.
    },
    "equipment-shop-native-projectiles": {
        10: (REFUSAL, "b4bcbc1785450d93d5e279d6a0c20f68dbc735cd8d3db08ae529c29ced1034ce"),  # wrong ammo
        13: (REFUSAL, "184278a2743193c2fb37da97f631b52c7edd19b2447c11d595e08dc462828faa"),  # cost
        19: ((256, 29, 539, 89), "6a2eb7f4191de739c8af84bc68f0ecc0abe07a456f8932c53b45a9864c6435e7"),  # six lots
        21: (REFUSAL, "ff692ff17631bb220af3d770d5db767593992c32d809e7c9dddc5c48be43cd7e"),  # 999 cap
        23: (SALE_DIALOG, "e28ab44b8d254862e5a894a7284f6ea9e82d97f85a154b24ac29dd657a1a5808"),  # no haggles
        24: (VILLAGE_PANEL, "cd5912505d6d8cec5c0908fd4f0bbb1e11a12efea64c2fd7144d30f62b999ca5"),  # 999B, 0 gp.
    },
}


def screen_reply(client, peer, chunk, keys, checks, clicks, capture):
    if capture == "mouse-registration":
        if chunk == b"\r":
            # Signup clears the menu hitboxes before accepting the raw alias.
            frame = client.wait_for(lambda f: region(f, *checks[keys]))
            del checks[keys]
            click(client, frame, 326, 66)
            client.key("enter")
            receive(peer, chunk)
            return keys + 1
        if chunk.startswith(b"\x06\x06\r\r"):
            # The door groups the alias-result ACK, both raw phrase Returns
            # and the framed Space from clicking the confirmation.
            receive(peer, chunk[:2])
            for _ in range(2):
                client.key("enter")
                receive(peer, b"\r")
            chunk = chunk[4:]
            keys += 2
    marker = chunk.find(b"\x05\x18\x01\x00")
    wager_entry = capture in ("display-gambling", "display-gambling-local-wager",
                              "display-gambling-slots-spin", "roulette-wager-reedit")
    if wager_entry and marker > 0 and chunk[0] != 6:
        for byte in chunk[:marker]:
            check = checks.pop(keys, None)
            if check:
                client.wait_for(lambda f: region(f, *check))
            if capture == "display-gambling-local-wager" and keys == 4:
                client.text("5")
                receive(peer, b"5")
                client.key("backspace")
                receive(peer, b"\x08")
                client.wait_for(lambda f: region(f, *check))
            if byte == 13:
                client.key("enter")
            elif byte == 8:
                client.key("backspace")
            else:
                client.text(chr(byte))
            receive(peer, bytes([byte]))
            keys += 1
        chunk = chunk[marker:]
        marker = 0
    if chunk == b"2\r":
        # PTERM's mouse-multiline-node1 recording clicks Quit through the
        # node-number dialog. The door ACKs the click and keeps editing.
        check = checks.pop(keys, None)
        if check:
            frame = client.wait_for(lambda f: region(f, *check))
            # The raw editor in the original received two Q frames during one hold.
            for x, action in ((499, 1), (500, 0)):
                point(client, frame, x, 174, action, 1)
                receive(peer, bytes.fromhex("05 18 01 00 51 5e 1e 04"))
                peer.sendall(b"\x06\x06")
            point(client, frame, 500, 174, 1, 0)
        client.text("2")
        client.key("enter")
        keys += 2
    elif marker >= 0 and (chunk[marker + 4] == 13 or 32 <= chunk[marker + 4] <= 126):
        receive(peer, chunk[:marker])
        chunk = chunk[marker:]
        check = checks.pop(keys, None)
        if check:
            try:
                frame = client.wait_for(lambda f: region(f, *check))
            except TimeoutError as exc:
                raise AssertionError(f"Unexpected PIT screen after {keys} keys: {check}") from exc
        if capture == "arena-ranged-native-depletion" and keys == 3:
            # The Fire direction poll hides the pointer. Clicking the underlying
            # Attack hitbox sends nothing before the recorded keypad 5.
            click(client, frame, 265, 153)
        key = chr(chunk[4])
        if capture == "mouse-registration" and keys == 0:
            # Move within Color Yes while the door still owes the click its ACK.
            x, y = clicks[keys]
            point(client, frame, x, y, 1, 1)
            receive(peer, chunk)
            point(client, frame, x + 1, y, 0, 1)
            client.wait_for(lambda f: f.metadata["events_dequeued"] >= frame.metadata["events_dequeued"] + 2)
            return keys + 1
        if capture == "mouse-registration" and keys == 2:
            click(client, frame, 522, 47)  # The previous music buttons have gone.
        if keys in clicks:
            assert check, "A click must wait for its recorded screen"
            if key == "\r":
                # An original keyboard dismissal can also be a framed Space
                # from the full-screen mouse option.
                assert chunk == bytes.fromhex("05 18 01 00 0d 02 1e 04")
                chunk = bytes.fromhex("05 18 01 00 20 2f 1e 04")
            click(client, frame, *clicks[keys])
        elif key == "\r":
            client.key("enter")
        else:
            client.text(key)
        keys += 1
    receive(peer, chunk)
    return keys


NO = bytes.fromhex("18 01 00 4e 41 1e 04")


# MENU9.FNT "v4.xx" with the two-pixel grey shadow on red. The 4.17
# rectangle also matches the original roulette-number.png footer.
VERSION_LABEL = {
    415: "5799be4fd3fdfd804fa761930dcf8ac1f3ba44bf52e602e411fc255c8e3b445b",
    417: "34f2709d4d640f0ad808d8abf1ab8f7ce1edaa25b95ea0bb56633465b2e8adb1",
    421: "3dd47e82934a0bc5722cd8b46d864550fdb362972ab6d138f3b0aa313027630f",
}


def negotiate(peer, version):
    receive(peer, OPENING)
    peer.sendall(ACK * 3 + YES)
    receive(peer, ACK)
    peer.sendall(bytes.fromhex("18 01 00 58 57 1e 04"))
    receive(peer, ACK + bytes.fromhex("18 02 00 a5 01 01 59 04"))
    if version != 421:
        peer.sendall(ACK + NO)
        receive(peer, ACK + OFFER_415)
    peer.sendall(ACK + (YES if version else NO))
    receive(peer, ACK)


def text_entry(client, peer, capture, version):
    # Replace the DOS handshake, then replay startup up to the first raw field.
    negotiate(peer, version)
    footer = ((68, 188, 100, 197), VERSION_LABEL[421 if version == 421 else 417])
    client.wait_for(lambda f: region(f, *footer))
    door = Door()
    pairs = gameplay(capture)
    if version == 421:
        pairs = door.convert(pairs)
    for host, reply in pairs:
        peer.sendall(host)
        if reply in (b"\r", b"1"):
            break
        if capture == "mouse-registration" and reply.endswith(b"\x05" + YES):
            client.wait_for(lambda f: region(f, *footer)
                            and region(f, (276, 76, 308, 85), VERSION_LABEL[version]))
        if b"\x05\x18" in reply:
            client.text("é" + chr(reply[-4]))  # Menu commands stay ASCII.
        receive(peer, reply)
    else:
        raise AssertionError("missing editor")

    chat = entry(b"\x05", raw=True) + entry(b"\x06") + entry(b"\x0d")

    def send_chat(extra=b""):
        data, ack = door.send(chat + extra)
        peer.sendall(data)
        receive(peer, ack)

    if capture == "raw-amount-clock-chat":
        # This door reported game release 417 after negotiating wire 421.
        # Accents must still work in chat, including over a numeric field.
        client.text("é3")
        receive(peer, b"3")
        client.wait_for(lambda f: region(f, *footer))
        send_chat()
        client.text("Café")
        receive(peer, b"Caf\x82")
        return

    # All 34 extra letters, plus DEL, Greek, drawing, control-glyph and
    # unmappable characters. A following ASCII byte bounds the wire check.
    letters = "ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜáíóúñÑß"
    client.text("α│♥£☃\x7f" + letters + "!")
    receive(peer, b"!" if version == 415 else letters.encode("cp437") + b"!")
    if version == 415:
        return

    # Independent 8x9 glyph rows from PITFNT.NDF (both MENU9 and CHG9).
    def glyph(frame, x, y, rows, fg, bg):
        pixels = bytes(fg if row & (128 >> col) else bg for row in rows for col in range(8))
        return region(frame, (x, y, x + 8, y + 9), hashlib.sha256(pixels).hexdigest())

    sharp_s = bytes.fromhex("00 00 3e 63 7e 63 63 7e 60")
    acute_e = bytes.fromhex("0c 18 00 3e 63 7f 60 63 3e")
    client.key("backspace")
    client.event(8, 0x82)  # Direct codepage byte replaces the 35th character.
    receive(peer, b"\x08\x82")
    client.wait_for(lambda f: glyph(f, 277 + 34*9, 76, acute_e, 14, 9))

    # Interrupt the alias with operator chat. Both panes have independent
    # cursors, and closing chat resumes the same field with framed keys.
    send_chat(entry(b"\xb3\x82", raw=True))
    client.text("αß")
    receive(peer, b"\xe1")
    client.wait_for(lambda f: glyph(f, 5, 21, acute_e, 14, 0) and glyph(f, 5, 97, sharp_s, 11, 0))
    send_chat()
    client.key("backspace")
    backspace = bytes.fromhex("05 18 01 00 08 07 1e 04")
    receive(peer, backspace)
    # A clock change crossing the key consumes no input. ACK the event,
    # then send the same key with its ENQ without another local keystroke.
    clock, ack = door.send(entry(b"\x05", raw=True) + entry(b"\x06") + entry(b"\x0a"))
    peer.sendall(clock)
    receive(peer, ack + backspace)
    peer.sendall(ACK)
    client.text("│ß")
    receive(peer, bytes.fromhex("05 18 01 00 e1 ee e1 04"))
    peer.sendall(ACK)
    client.wait_for(lambda f: glyph(f, 277 + 34*9, 76, sharp_s, 14, 9))


def recovery(args, encoding):
    with listener() as server:
        settings = (f"[Dungeon]\nConnectionType=Raw\nAddress=127.0.0.1\nPort={server.getsockname()[1]}\n"
                 f"ScreenMode=80x25\nEncoding={encoding}\nGraphics=Off\n")
        with fixture(args.executable, entries=settings, reports=args.reports) as (client, _):
            client.wait_text("Dungeon")
            client.key("enter")
            with server.accept()[0] as peer:
                peer.settimeout(7)
                peer.sendall(b"\x1b[8;13HBBS-PROMPT>\x1b[6n")
                receive(peer, b"\x1b[8;24R")
                prompt = client.wait_text("BBS-PROMPT>")

                def select(action):
                    client.command_key(44)
                    click_text(client, client.wait_text("SyncTERM Online Menu"), "Terminal")
                    menu = client.wait_text("The PIT! Terminal")
                    other = "Stop" if action == "Start" else "Start"
                    assert f"{other} The PIT! Terminal" not in menu.text
                    click_text(client, menu, f"{action} The PIT! Terminal")

                select("Start")
                # Raw TCP must deliver all three records before the first ACK.
                # A rejection with a later record in flight cannot be retried.
                receive(peer, OPENING)
                peer.sendall(b"\x06\x06\x15\x15")
                client.wait_text("Protocol failure.")
                client.key("enter")
                client.wait_text("BBS-PROMPT>")

                # Only the final record can be retried in place.
                select("Start")
                receive(peer, OPENING)
                peer.sendall(b"\x06\x06\x06\x06\x15\x15")
                for _ in range(2):
                    receive(peer, ADVISORY_NAME)
                    peer.sendall(b"\x15\x15")
                client.wait_text("Protocol failure.")
                client.key("enter")
                client.wait_text("BBS-PROMPT>")

                for capture, version in (("mouse-registration", 421), ("mouse-registration", 415),
                                         ("raw-amount-clock-chat", 421)):
                    select("Start")
                    text_entry(client, peer, capture, version)
                    client.key("escape", modifiers=2)
                    client.wait_text("BBS-PROMPT>")

                # Retry on this socket and stop from the menu with the ACK withheld.
                select("Start")
                receive(peer, OPENING)
                select("Stop")
                restored = client.wait_text("BBS-PROMPT>")
                assert restored.metadata["plane_height"] == prompt.metadata["plane_height"]
                assert restored.application.get("connected") == 1
                client.text("z")
                receive(peer, b"z")
                peer.sendall(b"\x1b[6n")
                receive(peer, b"\x1b[8;24R")

                # The stop released the wire reservation and the graphics page.
                select("Start")
                receive(peer, OPENING)
                client.key("escape", modifiers=2)
                client.wait_text("BBS-PROMPT>")
                client.text("y")
                receive(peer, b"y")

                # Reject both offers. The BBS prompt shares the dismissal ACK's packet.
                select("Start")
                negotiate(peer, None)
                client.text(" ")
                receive(peer, bytes.fromhex("05 18 01 00 20 2f 1e 04"))
                peer.sendall(ACK + b"\r\nBACK-IN-ANSI>")
                client.wait_text("BACK-IN-ANSI>")

                # A final 421 timeout shares a TCP write with the ANSI prompt.
                select("Start")
                negotiate(peer, 421)
                door = Door()
                startup, ack = next(door.convert(gameplay("bbs-handoff-village-exit")))
                peer.sendall(YES + startup)
                receive(peer, ACK + ack)
                timeout, ack = door.send(entry(b"\x05", raw=True) + entry(b"\x06") + entry(b"\x0c"))
                peer.sendall(timeout + b"\r\nAFTER-421>")
                receive(peer, ack)
                client.wait_text("AFTER-421>")


def duel_no_weapon(root, capture):
    # Replay the original challenge and setup until the first local turn.
    legacy = capture == "multiline-no-weapon-417"
    source = (root / "multiline-combat-node1.jsonl").read_text().splitlines()
    rows = []
    for side, group in itertools.groupby(map(json.loads, source), key=lambda r: r[1]):
        data = "".join(r[2] for r in group)
        if side == "host" and data == "05180100fef1e104":  # Original first-turn idle key.
            break
        if side == "host" and data.startswith("183000536c696e6700"):
            # None descriptor recorded in arena-ranged-native-no-weapon.
            data = ("1830004e6f6e6500000000000000000000000000000000000000000000000000"
                    "000000000000000000000000000d0000000000aab804")
        if side == "host" and not legacy and data == "180200a101015d04":
            data = "180200a201015e04"  # Release word from pit418-tavern-repeat-hire.
        rows.append((0, side, data))
    else:
        raise AssertionError("Missing first local Arena turn")
    rows += [(0, "client", "0518010046491e04"), (0, "host", "0606")]  # Uppercase F and ACK.
    if legacy:
        rows += [(0, "client", "05180100636c1e04"), (0, "host", "0606")]  # Cancel aim.
    elif capture == "multiline-no-weapon-418-aim":
        rows += [(0, "client", "0518010036391e04"), (0, "host", "0606")]  # Aim east.
    elif capture == "multiline-no-weapon-418-cancel":
        # The door waits for the announced cancel ACK before sending the turn marker.
        rows += [(0, "host", "05180100636c1e04"), (0, "client", "0606")]
    # Next turn, peer-ready event, peer has left, and chat status.
    for data in ("180100000f1e04", "0518010006091e04", "1801000f001e04", "180100000f1e04",
                 "1802000000f0e204", "180100000f1e04", "180100010e1e04"):
        rows += [(0, "host", data), (0, "client", "0606")]
    # Quit chat and then the village, followed by the simulated BBS prompt.
    rows += [(0, "client", "05180100717e1e04"), (0, "host", "0606180100000f1e04"),
             (0, "client", "06060518010078771e04"), (0, "host", "06061b5b306d0d0a4242532d50524f4d50543e")]
    return rows


def avenger_expiry(root, capture):
    rows = []
    for timestamp, side, data in map(json.loads, (root / "returning-dark-avenger.jsonl").read_text().splitlines()):
        if side == "client" and data == "05180100757a1e04":  # First combat command (Use Item).
            break
        if capture != "avenger-expiry-417" and side == "host" and data == "180200a101015d04":
            data = "180200a201015e04"  # Registration version word from the 4.18 door.
        rows.append((timestamp, side, data))
    else:
        raise AssertionError("Missing Dark Avenger combat command")
    # Expiry announcement and selector from bbs-handoff-arena-save. Only
    # the tagged 4.18 door also sends a save/forfeit decision during an ambush.
    rows.extend([(0, "host", "0518010006091e04"), (0, "client", "0606"),
                 (0, "host", "18010006091e04"), (0, "client", "0606")])
    if capture == "avenger-expiry-418":
        rows.extend([(0, "host", "180100000f1e04"), (0, "client", "0606")])
    rows.append((0, "host", b"\x1b[8;13HBBS-PROMPT>".hex()))
    return rows


def run(args, encoding, manual=False, capture="bbs-handoff-village-exit", zero_time=False):
    checks = SCREEN_CHECKS.get(capture, {}).copy()
    keys = 0
    host_bytes = 0
    shot_start = None
    pointer = capture == "multiline-weapon-shop"
    loot = capture == "victory-equipment-offers"
    offers = iter(OFFERS)
    root = Path(__file__).resolve().parents[1] / "terminal/pit/tests"
    path = root / (CLASS_CAPTURES.get(capture, capture) + ".jsonl")
    actions = [
        ("y", (381, 136), lambda f: region(f, (332, 131, 433, 142), FAST_LOGIN)),
        ("W", (52, 122), village_menu),
        ("H", (65, 122), shop),
        ("2", (238, 90), lambda f: catalog(f, 0)),
        ("Q", (152, 93), lambda f: catalog(f, 1)),
        ("Q", (202, 178), shop),
        ("X", (185, 178), village_menu),
    ]
    no_weapon_duel = capture.startswith("multiline-no-weapon-")
    expiry = capture.startswith("avenger-expiry-")
    if expiry:
        rows = avenger_expiry(root, capture)
    elif no_weapon_duel:
        rows = duel_no_weapon(root, capture)
    else:
        rows = [json.loads(line) for line in path.read_text().splitlines()]
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen()
        listener.settimeout(10)
        entry = (f"[Dungeon]\nConnectionType=Raw\nAddress=127.0.0.1\nPort={listener.getsockname()[1]}\n"
                 f"ScreenMode=80x25\nEncoding={encoding}\nGraphics=Off\n")
        if manual:
            entry += "DetectPIT=false\n"
        with fixture(args.executable, entries=entry, reports=args.reports) as (client, _):
            client.wait_text("Dungeon")
            client.key("enter")
            with listener.accept()[0] as peer:
                peer.settimeout(7)
                client.wait_for(lambda f: f.application.get("connected") == 1)
                for index, (side, group) in enumerate(itertools.groupby(rows, key=lambda r: r[1])):
                    chunk = b"".join(bytes.fromhex(r[2]) for r in group)
                    if side == "host":
                        if capture == "mouse-registration" and keys == 1 and chunk.startswith(b"\x06\x06"):
                            peer.sendall(chunk)
                            # PTERM 0bcee holds the gray Color Yes border until release.
                            held = client.wait_for(lambda f: region(f, (226, 110, 314, 111),
                                hashlib.sha256(bytes([7]) * 88).hexdigest()))
                            point(client, held, 300, 47, 0, 1)
                            point(client, held, 300, 47, 1, 0)
                            host_bytes += len(chunk)
                            continue
                        if capture == "arena-level-cutoff-native-terminate-missing" and host_bytes == 2309:
                            # The final equipment record starts scene 91. Withhold the
                            # first recorded Space until the timed picture gives way to PITWIN2.
                            assert chunk.startswith(b"\x18\x20\x00Loin Cloth")
                            started = time.monotonic()
                            peer.sendall(chunk)
                            client.wait_for(lambda f: region(f, (10, 5, 629, 162),
                                "4feab0a8a9187eda0daa3bf04627761d64228afc95dd22b9b9ad108ff7ec2750"))
                            if encoding == "UTF-8":
                                # 29632 flushes this early key. The next client
                                # frame must still be the recorded Space.
                                client.text("z")
                            client.wait_for(lambda f: region(f, (210, 45, 370, 105),
                                "d8a8874c5c94acb6114ff281985c08a7906b50bddd66b19df5e045a69b9bb7ac"))
                            assert time.monotonic() - started >= 2
                            host_bytes += len(chunk)
                            continue
                        if capture == "arena-level-cutoff-native-terminate-missing" and chunk.startswith(b"\x06\x06\x1b[0m"):
                            # The fixture disables voice output. PTERM fills its exit
                            # gauge and holds it one more second before handing off.
                            started = time.monotonic()
                            peer.sendall(chunk)
                            client.wait_text("BBS-PROMPT>")
                            assert time.monotonic() - started >= 2.55
                            host_bytes += len(chunk)
                            continue
                        # Replace the first fixed-width name and its frame checksum.
                        if capture == "custom-magic-classes" and chunk.startswith(b"\x18\x66\x00Ring"):
                            assert len(chunk) == 108 and chunk.endswith(bytes.fromhex("e7 95 04"))
                            chunk = chunk[:3] + b"Caf\x82" + chunk[7:-3] + bytes.fromhex("6b 21 04")
                        if capture == "custom-arena-classes" and chunk.startswith(b"\x18\xb4\x00Trainees"):
                            assert len(chunk) == 186 and chunk.endswith(bytes.fromhex("1e 21 04"))
                            chunk = chunk[:3] + b"Bandits\0" + chunk[11:-3] + bytes.fromhex("e4 48 04")
                        if capture == "arena-walk" and keys >= 3:
                            # ACK the step, then hold the door's next turn record.
                            # The player should already occupy the destination.
                            assert chunk.startswith(b"\x06\x06\x18")
                            peer.sendall(chunk[:2])
                            client.wait_for(lambda f: region(f, *checks[keys]))
                            host_bytes += 2
                            chunk = chunk[2:]
                        if capture == "arena-enemy-retreat-typed" and host_bytes == 0x805:
                            # Hold the Thief's move into the opening. PTERM prints "Thief is
                            # Retreating..." before #EM_10, centered in white CHG9 glyphs.
                            assert chunk == bytes.fromhex("18 02 00 0c 47 b7 ee 04")
                            client.wait_for(lambda f: region(f, (9, 175, 317, 184),
                                "7987e0eb9db656da7dbf3416f06affe447a23cfda97e28720c58fc16cfbd733f"))
                        if capture == "arena-ranged-native-depletion" and host_bytes in ARENA_ENTRY_SCREENS:
                            # Hold the local position and the first turn marker respectively.
                            entry_screens = ARENA_ENTRY_SCREENS[host_bytes]
                            client.wait_for(lambda f: all(region(f, *view) for view in entry_screens))
                        if capture == "arena-ranged-native-depletion" and host_bytes in ARENA_RANGED_TURNS:
                            ranged_turn = ARENA_RANGED_TURNS[host_bytes]
                            # Release the key ACK, then look for the action strip
                            # and, after the east step, the moved sprite in the same frame.
                            if chunk.startswith(b"\x06\x06"):
                                peer.sendall(chunk[:2])
                                host_bytes += 2
                                chunk = chunk[2:]
                            assert chunk == bytes.fromhex("18 01 00 00 0f 1e 04")
                            client.wait_for(lambda f: all(region(f, *view) for view in ranged_turn))
                        if capture == "display-gambling-slots-spin" and host_bytes in SLOT_SPIN:
                            # Deliver the pull ACK separately and hold each result until its
                            # preceding frame has reached both bitmap blink planes.
                            digest = SLOT_SPIN[host_bytes]
                            if host_bytes == 0x60f:
                                assert chunk.startswith(b"\x06\x06")
                                peer.sendall(chunk[:2])
                                chunk = chunk[2:]
                                host_bytes += 2
                            client.wait_for(lambda f: region(f, (392, 9, 640, 98), digest))
                        if capture == "arena-projectile-style-1" and host_bytes == 0x807:
                            shot_start = time.monotonic()  # direction ACK and first attack word
                        if capture == "arena-projectile-style-1" and host_bytes == 0x811:
                            # The client ACKed the first word after the shot. Hold the
                            # next word and inspect the restored target on both planes.
                            assert time.monotonic() - shot_start >= 0.65
                            client.wait_for(lambda f: region(f, (340, 50, 360, 60),
                                "409be187730d36a163523383a7f8edb48935b871b62086cb397b5d61d92dcdb8"))
                        if capture == "arena-projectile-style-1" and host_bytes == 2109:
                            # Hold the next turn. The 2-point hit takes the Thief from
                            # 400 to 398 HP, leaving the top row black at PTERM's 0x109d5.
                            assert chunk == bytes.fromhex("18 01 00 00 0f 1e 04")
                            bar = hashlib.sha256(bytes(6) + bytes([9]) * (37 * 6)).hexdigest()
                            client.wait_for(lambda f: region(f, (322, 106, 328, 144), bar))
                        if capture == "audio-arena-defeat" and host_bytes == 2131:
                            # Before the defeat selector, PTERM has painted zero HP.
                            # Its inclusive fill leaves one yellow scanline at the base.
                            bar = hashlib.sha256(bytes(37 * 6) + bytes([14]) * 6).hexdigest()
                            client.wait_for(lambda f: region(f, (313, 106, 319, 144), bar))
                        if zero_time and host_bytes == 0x585:
                            # Replace CHECK_TIME_LEFT in the original login. The live door
                            # returns to ANSI immediately after the zero record's ACK.
                            assert chunk == bytes.fromhex("18 04 00 8c 0a 00 00 e3 4b 04")
                            peer.sendall(bytes.fromhex("18 04 00 00 00 00 00 3f 7b 04")
                                         + b"\x1b[0;0 D\x1b[=1n")
                            receive(peer, b"\x06\x06\x1b[=1;")
                            report = bytearray()
                            while len(report) < 64 and not report.endswith(b"n"):
                                byte = peer.recv(1)
                                assert byte
                                report.extend(byte)
                            version, *fields = report.split(b";")
                            assert version.isdigit() and fields == [b"0", b"0", b"0", b"0", b"0n"], report
                            peer.sendall(b"\x1b[6n")
                            receive(peer, b"\x1b[2;1R")
                            peer.sendall(b"BBS-PROMPT>")
                            break
                        if capture == "bbs-handoff-arena-save" and host_bytes == 0x778:
                            # The original door has begun announcing expiry. Cross it with a
                            # direction key which the door discards while waiting for its ACK.
                            assert chunk == bytes.fromhex("05 18 01 00 06 09 1e 04")
                            client.text("8")
                            receive(peer, bytes.fromhex("05 18 01 00 38 37 1e 04"))
                        # Stop between the first row's colour and the second row's open record.
                        if capture == "display-battle-log-instructions" and host_bytes == 0x62b:
                            client.wait_for(lambda f: region(f, (21, 31, 623, 41),
                                "267b214b9ee6b0246af7ac3d15f6bd742fa7565e73bdaa3714ffdb01a167076f"))
                        host_bytes += len(chunk)
                        if index == 0 and manual:
                            peer.sendall(b"\x1b[8;13HBBS\x1b[6n")
                            receive(peer, b"\x1b[8;16R")
                            client.command_key(44)
                            click_text(client, client.wait_text("SyncTERM Online Menu"), "Terminal")
                            click_text(client, client.wait_text("Start The PIT! Terminal"), "Start The PIT! Terminal")
                        else:
                            if manual and chunk.startswith(b"\x06\x06\x1b[0m"):
                                peer.sendall(chunk[:2] + b"\x1b[6n")
                                receive(peer, b"\x1b[8;16R")
                                chunk = chunk[2:]
                            # Fragment the invitation including the two final cursor homes.
                            if not index:
                                # The independent login probes activated PTERM after the first home.
                                # Complete the stock invitation for SyncTERM's auto-detection.
                                if capture in ("returning-login-probe-ten", "returning-login-probe-corrupt"):
                                    chunk += b"\x1b[1;1H"
                                if encoding == "UTF-8":
                                    chunk = chunk.decode("cp437").encode("utf-8")
                                peer.sendall(chunk[:-3])
                                chunk = chunk[-3:]
                            peer.sendall(chunk)
                    else:
                        if capture in SCREEN_CHECKS:
                            keys = screen_reply(client, peer, chunk, keys, checks,
                                                SCREEN_CLICKS.get(capture, {}), capture)
                            continue
                        if loot:
                            offer_reply(client, peer, chunk, offers)
                            continue
                        if pointer:
                            if not pointer_reply(client, peer, chunk, actions):
                                receive(peer, chunk)
                            continue
                        for key in b"yx":
                            suffix = bytes((5, 24, 1, 0, key))
                            if suffix in chunk:
                                split = chunk.index(suffix)
                                receive(peer, chunk[:split])
                                if key == ord("x"):
                                    client.wait_for(village)
                                    client.command_key(44)
                                    check_menu_font(client.wait_text("SyncTERM Online Menu"), 8)
                                    client.key("escape")
                                    client.wait_for(village)
                                    client.command_key(35)
                                    confirm = client.wait_text("Are you sure?")
                                    click_text(client, confirm, "No")
                                    client.wait_for(village)
                                client.text(chr(key))
                                chunk = chunk[split:]
                        receive(peer, chunk)
                if capture == "arena-walk":
                    # The original recording stops at the input after the fifth step.
                    client.wait_for(lambda f: region(f, *checks[keys]))
                    del checks[keys]
                if capture in ("arena-walk", "arena-projectile-style-1", "returning-consecutive-ambushes"):
                    assert not checks
                    client.key("escape", modifiers=2)
                    client.wait_for(lambda f: f.metadata["plane_height"] != 200)
                    peer.sendall(b"\r\nBBS-PROMPT>")
                if capture == "audio-arena-defeat":
                    # The capture ends on the lethal-hit menu. Complete its
                    # framed dismissal before handing the stream back to ANSI.
                    client.key("enter")
                    receive(peer, bytes.fromhex("05 18 01 00 0d 02 1e 04"))
                    peer.sendall(b"\x06\x06")
                if pointer or loot or capture in ("returning-resurrection-killer", "returning-dark-avenger", "audio-arena-defeat",
                                                  "player-state-three-multiline",
                                                  "mouse-registration", "village-character-reset"):
                    assert not pointer or not actions
                    assert not loot or next(offers, None) is None
                    peer.sendall(b"\r\nBBS-PROMPT>")
                if capture in LOCAL_DISMISSALS:
                    # The recorded ANSI prompt is already queued. Save uses Return,
                    # while forfeit expires after PTERM's three-second local wait.
                    client.wait_for(lambda f: region(f, *LOCAL_DISMISSALS[capture]))
                    if capture == "display-arena-save":
                        client.key("enter")
                prompt = client.wait_text("BBS-PROMPT>")
                if expiry:
                    assert prompt.lines[7][12:23] == "BBS-PROMPT>"
                if capture == "returning-login-probe-corrupt":
                    assert prompt.lines[0].rstrip() == "[ERROR]: CORRUPTION - Player's BBS Game Data File Is Corrupt!"
                if zero_time:
                    assert [line.rstrip() for line in prompt.lines[:4]] == [
                        "<[ YOU HAVE NO TIME LEFT IN THE PIT! ]>", "BBS-PROMPT>", "", ""]
                    # The ANSI palette begins at console index 16. DOS used attribute 07h.
                    assert all((cell.foreground, cell.background) == (16 + 7, 16)
                               for cell in prompt.cells[:4 * prompt.metadata["columns"]])
                if manual:
                    assert prompt.lines[7][12:15] == "BBS"
                    assert prompt.lines[8].startswith("BBS-PROMPT>")
                if (expiry or no_weapon_duel or zero_time or capture in LOCAL_DISMISSALS
                        or capture in ("roulette-wager-reedit", "bbs-handoff-arena-save")):
                    client.text("z")
                    receive(peer, b"z")
                assert not checks, checks
                if capture == "bbs-handoff-village-exit" and not manual and not zero_time:
                    client.command_key(44)
                    check_menu_font(client.wait_text("SyncTERM Online Menu"), 16)
                    client.key("escape")
                    client.wait_text("BBS-PROMPT>")
                    # Cancel a second session while it is waiting for its first ACK.
                    invitation = b"".join(bytes.fromhex(r[2]) for r in
                                         itertools.takewhile(lambda r: r[1] == "host", rows))
                    peer.sendall(invitation)
                    receive(peer, OPENING)
                    client.key("escape", modifiers=2)
                    client.wait_for(lambda f: f.metadata["plane_height"] == prompt.metadata["plane_height"])
                    peer.sendall(b"\r\nCANCEL-RESUMED>")
                    client.wait_text("CANCEL-RESUMED>")
                    peer.sendall(invitation)
                    receive(peer, OPENING)
                    client.command_key(35)
                    client.wait_text("Are you sure?")
                    client.text("y")
                    assert peer.recv(1) == b"", "Disconnect sent a PIT key"
                    client.wait_text("Dungeon")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("executable")
    parser.add_argument("--reports", required=True)
    parser.add_argument("--capture", action="append", choices=BOUNDARY_CAPTURES)
    parser.add_argument("--encoding", choices=("CP437", "UTF-8"), default="CP437")
    parser.add_argument("--recovery", action="store_true")
    args = parser.parse_args()
    if args.recovery:
        for encoding in ("CP437", "UTF-8"):
            recovery(args, encoding)
        sys.exit(0)
    if args.capture:
        for capture in args.capture:
            run(args, args.encoding, capture=capture)
        sys.exit(0)
    run(args, "CP437", False)
    run(args, "UTF-8", True)
    run(args, "CP437", capture="multiline-checkpoints-village", zero_time=True)
    run(args, "CP437", capture="multiline-weapon-shop")
    run(args, "UTF-8", capture="victory-equipment-offers")
    run(args, "UTF-8", capture="multiline-checkpoints-pending-log")
    run(args, "UTF-8", capture="arena-projectile-style-1")
    for capture in SCREEN_CHECKS:
        if capture not in BOUNDARY_CAPTURES:
            run(args, "CP437", capture=capture)
