# Terminal conformance coverage

The connected receive path lives in `src/terminal/session`. A transfer that
has taken ownership receives its wire bytes directly. During terminal input,
protocol detection observes the original bytes. The session decodes text for
glyph-based graphics commands and preserves the original octets for binary
command arguments and escape sequences. BIG, IGS, OO][, RIP 1.54, RIP 3 and
SkyPix have their own parsers under `src/terminal`. Their ordinary text reaches
CTerm for emulation and console presentation. The selected emulation defines
the meaning of terminal controls. Graphics adapters may observe terminal state
and use existing terminal operations. Received ANSI BS moves the cursor back
one position on the line and preserves the cell, including its rendition.

Connected bitmap tests exercise Wren shortcuts in the three native door
clients using CP437 and UTF-8 sessions. PIT opens the Online Menu and the
disconnect confirmation, restores the village on dismissal, and accepts the
ordinary exit key. The Online Menu title is checked on both bitmap planes
against the CP437 8×8 glyph inside PIT and the 8×16 glyph back at the BBS.
A separate confirmation during its handshake hangs up
without sending a game key. GTERM acknowledges a map record whose remaining
bytes arrive while a dialog is open past the receive timeout. Metal Knights
restores its splash artwork after the Online Menu and preserves a typed
command across a delayed map catalogue reply and a cancelled disconnect.

The PIT! 4.17 application test replays a returning player's original door
conversation through a bitmap TCP session. It checks automatic entry in
CP437, manual Online Menu entry in UTF-8, the village artwork in both pixel
planes, and the ANSI prompt immediately after the last graphics acknowledgment.
The zero-time login case replaces the recorded time allowance with zero and
sends the BBS font query alongside that last record. It checks the final PIT
ACK, the ANSI reply, and input at the BBS prompt. A DOS PTERM 4.17 replay
returned in BIOS video mode 3 with `<[ YOU HAVE NO TIME LEFT IN THE PIT! ]>`
alone on the first row, in light gray on black. The BIOS cursor was at row 2,
column 1. The bitmap test checks the cleared invitation, colors, cursor report,
and BBS output starting at that cursor. A normal village exit from a manual
launch checks restoration of the original BBS text and cursor position.
A startup recovery test in CP437 and UTF-8 rejects the first handshake and
checks that the error dialog leaves the BBS session available for a retry.
With the next handshake awaiting a reply, the Online Menu shows Stop in place
of Start. The test stops PIT, checks the restored text and cursor report, then
starts again and cancels with Ctrl-Esc on the same TCP connection.
The native serial replays cover combat through defeat and victory, a saved
battle on expiration, offline challenge loot, banking, poker and hiring an
assassin. Two simultaneous node recordings cover both sides of a player duel.
A raw input replay interleaves the clock and sysop chat with an amount prompt.
The multiline weapon-shop recording follows Fast Login, hand weapons, a row
change, both Quit actions and village exit. After the catalog closes, the door
sends the one-byte page status (`#MPT_10`) and waits for its frame ACK before
accepting the shop Quit key. The bitmap test clicks through the recording
and compares the catalog title, scroll buttons, seven name/price rows and
selection with original PTERM pixels. It also checks the shop and village
menus and their complete player stats panel on entry and return. The panel
comparison covers the CHG9 glyphs, field positions and colours, and portrait.

Four original PIT/PTERM recordings cover equipment purchases, ordinary sales,
the special Hands sale and projectiles. After three sale haggles the fourth
opens a dismissal without a price frame. Selling Hands for the first time
ends graphics mode after the dismissal ACK. The bitmap test compares the 50
and 55 gold offers, the troll portrait and the return to ANSI. The ordinary
sale recording finishes with 1,223 gold and all three equipment slots cleared.
The projectile recording checks both highlighted quotes, all six lot sizes,
three refusal messages, and the final shop panel with 999 bullets and zero gold.
The expected pixels come from PTERM 4.17 at the corresponding user inputs.
A separate multiline PIT/PTERM 4.17 recording wraps the projectile selection in
both directions, presses an unbound key and buys 100 Arrows. The bitmap test
checks the selected rows against PTERM, then verifies that Quit shows the
Weapons shop with 109 Arrows and 1,000 gold. The replay follows both page-status
exchanges and the village exit through the BBS prompt sent after the door returns.

Two more PIT/PTERM 4.17 replays cover menu boundaries. The Magic Shop wraps
from the first ring to the last and back, then buys Penchand for 25,000 gold.
The bitmap test checks both highlights and the remaining balance after Quit.
The multiline replay wraps Options from Alias to Joystick and back, then
opens Page User with nodes 0 through 8. It checks the selected node and the
door's row replies at the ends of both pages, including the shorter last page.
Prev retains the relative row, Bottom selects the last node, and Top selects
the first node. The replay clicks Quit in the restored chat menu and
continues through the village exit.

The single-line arena recordings cover firing with empty ammunition, firing at
an adjacent opponent, and trying to fire without a ranged weapon. After a
miss and a burst that exhausts the ammunition, the bitmap test checks the
village panel against PTERM with 6,030 points, one win and zero bullets.
Two original PIT/PTERM 4.17 recordings check each shot in a burst. The
[player's Sling burst](../src/terminal/pit/tests/arena-ranged-native-burst.jsonl)
starts with a miss and ends with two hits. The
[opponent's Sling volley](../src/terminal/pit/tests/arena-enemy-salvo-defeat.jsonl)
continues for two more shots after the first hit defeats the player.
`st_pit_display` enables Sound Effects in the replay profiles and checks
the firing cue, three firing pose frames, and projectile motion before
each shot's result record.
The peer holds the next Arena turn record after canceling Fire, after spending
the last bullet, and after moving east. The test compares the available actions
on both bitmap planes and checks the moved sprite and action strip in the same
frame.
The connected duel replay starts with no ranged weapon and sends uppercase F.
The 4.17 replay checks the direction prompt and cancels it. Two 4.18
variants advance to the opponent's turn, one directly and one after the
terminal acknowledges the door's announced cancellation. All three check the
hidden Fire action, return to multiline chat, and exit to a responsive ANSI
BBS prompt in CP437 and UTF-8.
Two resumed fights begin with one loss and two active opponents. One player
receives a mercy roll of 6 followed by 5, and the other cancels a melee attack
and escapes through the wall opening. The test checks PTERM's mercy notice
and the village panel showing three losses in both cases. The walk recording
compares all 640 × 188 game-area pixels at rest and after each of five eastward
moves with the original `arena-walk-0` through `arena-walk-5` PTERM frames.
The peer acknowledges each step and withholds the next turn record until the
new walking pose and the vacated tile match on both bitmap planes.
The direction poll checks the full ARENA-A.PCC keypad. The resurrection-killer
recording checks the title, killer's taunt, priest's message and cleared area
against the DOS capture, excluding the pointer and persistent footer. A lethal
enemy volley also runs through its final dismissal and back to ANSI.
Two original-door replays complete Immortal promotion and both dismissals.
They cover the equipment-only exchange and the exchange with a prior
Immortals table. A PIT 4.18 wire replay opens the assassin rankings twice
in one session and verifies reuse of the first catalog.
The connected Arena expiry test crosses a direction key with the door's expiry
announcement, checks both event acknowledgments and the battle-save decision,
then checks that a key typed at the restored BBS prompt reaches the peer.
The village mouse test compares the presented ARROW7 pointer against PTERM's
near/far screenshots and checks that the underlying village pixels stay intact.
It exercises repeated motion within one logical pixel, the 100 Hz cursor update
limit during a burst, and entry into Weapon Shop by dragging with the left button
held. A click during the Fire direction poll leaves the next wire key to the keyboard.

### PIT 4.17 sound effects

With the player's Sound Effects setting enabled, PTERM 4.17 selects
`WELCOME.VOC` (65) after the Fast Login answer at `0x27419`. Its closing
routine plays `EXIT01.VOC` (63) then `EXIT02.VOC` (64) at `0x8a23` and
`0x8a2f`, after the gauge and before returning to text mode. SyncTERM waits
for each voice to finish before proceeding. The raw ANSI music setting is
independent of these cues.

`st_pit_audio` checks cue order and serial boundaries against the original
PIT/PTERM recordings, including new-player registration, exit, Arena defeat
and save, and play with Sound Effects off. The combat checks cover blocked
movement and shots, aimed magic, and incoming duel attacks. Variants of the
DOS captures exercise a missed shot, a peer staying on the same tile, and
opponent attacks while the player is blind. Short Arena cues are queued
without waiting for playback to finish.

The shop replays check the opening sale cue and the cues after dismissing
the exhausted haggle, Hands sale, and accepted Tavern trade dialogs.
`st_pit_display` checks that the duel firing and hit cues bracket the
attack frames before damage arrives. It also checks that the closing voices
follow the gauge on a normal exit, a Hands sale, an Immortal promotion,
and the Tavern alley ending. The alley replay uses the DOS door probe
that forces the stranger's roll to 1.

`st_pit_formats` compares all 66 decoded
samples against the extracted PITVOC WAVs, and `pit_effect_overlap` checks
the three voices' resampled stereo PCM and overlapping Arena effects through
the pull mixer. These checks run without physical audio output.

### PIT 4.17 dynamic screens

The `st_pit_display` replay checks 129 display expectations from 33 original DOS
door and PTERM 4.17 sessions. Of those, 123 use screenshots indexed in the PIT
protocol project's `captures/pterm-display/screens.tsv`. Four additional [roulette screenshots](../src/terminal/pit/tests/reference/roulette)
were recorded here using PIT 4.17 and PTERM 4.17 on a private DOSBox display.
The expected SHA-256 hashes cover 118 complete 640 × 200 EGA rasters, eight signup screens above the footer
(excluding the pointer at the top left), one input field and two date-corrected battle log rows. Both rows in each scanline pair of the
640 × 400 DOS captures were verified identical before conversion. At the indexed
serial byte each comparison uses one presented frame. Whole-frame checks include
the footer and software pointer. Partial chat and page messages use the raw byte position.
The original draw traces establish the local second change during input waits
and the delay between the final byte and carrier loss.
See the [screenshot manifest](../src/terminal/pit/tests/display.tsv).

The signup replay follows the color and music prompts, the three ANSI menu
buttons, the accepted choice beside the alias and phrase fields, and the final
notice through its bottom bevel on the first row of the status bar. After
dismissal, the replay compares Fast Login and that same row with the original
PTERM Fast Login screenshot. The connected mouse-registration replay checks
the restored area on both bitmap planes, the framed clicks and raw Returns,
and clicks on the former music and menu buttons after each prompt advances.
It holds Color Yes through the door's acknowledgment, drags onto Music Yes,
then releases and clicks Music No. The wire must carry one answer per question.

The village character-reset recording comes from the original DOS PIT and
PTERM 4.17 with a disposable level-3 player. The player chose Suicide twice,
declined once, confirmed once, then exited with X. The connected replay checks
the confirmation and both resulting village screens against PTERM. On Yes,
PTERM reads the melee, ranged and armor records, keeps the alias, and returns
directly to the village. The DOS door saved level 1, 10/10 health, 200 gold on
hand and zero in the bank on normal exit.

The Healer and Options captures cover entry, the price and status fields,
raw amount and alias editing, cure and potion feedback, and the temporary
Yes/No and ANSI menu buttons. Both dialogs are checked over the village
and the Arena lobby, including the restored screen immediately after Quit.
The connected Arena lobby replay checks the restored menu at its next input wait.
The chat capture checks that queued peer text and the current channel count appear
after leaving the Healer.

The bank controls cover the limit, raw editor, rejection, accepted transfer and
withdrawal limit. Other controls cover Fast Login and recovery, the instruction
index and Arena chapter navigation, and both pages of the battle log. The two log
expectations correct the original DOS date `11/29/126` to `11/29/26` by moving
the last two digit glyphs left six pixels in the reference image. The replay also
checks the first two rows at their individual colour-record acknowledgments
against the corresponding regions of the first-page screenshot. The connected
test holds the second row on the server until the first row is visible.

The wager checks cover the empty and typed Amount field, its separate prompt,
and the no-bets dismissal. The connected blackjack case types a digit, erases
it, submits `11` and verifies the raw bytes and both bitmap planes. The roulette
wager regression combines a reference login with four observed spin counts
and the wager edits `1`, `12`, `124` against an initial balance of 61. It
continues the rejected wager with Backspace and Return, another spin and a
normal exit. The connected test compares the prefilled and rejected wagers
against the DOS captures and sends a text key at the BBS prompt after Quit.
The original roulette session also checks the prefilled number picker.
Registration and offline victory use the input-field regions specified in the
manifest. The chat challenge number uses a whole-frame check.

The comparisons cover the Arena action and direction prompts, melee, ranged
fire, mercy, loot, rewards and defeat. The PIT project's `docs/assets.adoc`
visibility controls and the Arena captures show cell 25 for the initial visible
opponent in a resumed fight. PTERM takes the pose from local scratch bytes
beyond the seven-byte actor header at `0x2bd03` and `0x2bd2f`. Fresh fights
initialize those fields separately. The saved-battle and forfeit notices stay
visible while the door can already send ANSI. The connected bitmap test checks
local dismissal by key and timeout, and checks framed dismissals for resume and
the prior-hangup penalty.

The fresh and resumed single-line Arena replays check that sample 52
(`BATTLE02.VOC`) is requested after the player modifier record (`#PP_10`) is
acknowledged, before the positions arrive, matching PTERM 4.17's call at
`0x1503c`. They also check for a duplicate request at the end of setup.
PTERM's entrance trace shows the combat panel before the cue, then the actors
and wall as their coordinates become available. The connected resume
replay holds the local position until the opponent panel is visible, then
holds the first turn marker until both starting sprites are visible.
The Healing Elixir replay compares the restored playfield before the item
descriptor and the updated health and result text before the next turn marker.
Those expectations use the original `arena-local-item-use` display trace and
the corresponding PTERM image. The tavern replay checks the debited cash
before the advice selector, using the unchanged cash field from the advice
screenshot and its earlier draw in `tavern-rankings.trace`.

The Arena projectile tests replay the original PTERM 4.17 spinning shot and
northwest beam controls. The original delay routine at `0x5f7d` polls the BIOS
tick count at `0040:006c`. Successive sprite holds are about 54.925 ms. A beam
holds for one tick per half-tile stamp in each direction. SyncTERM targets
60 Hz between these positions and retains the total travel and cleanup time.
The two 12-tick recordings each take 659 ms in the replay clock.

The tile checksums in `src/terminal/pit/tests/projectile-tiles.tsv` come from
the original video-memory reads in the PIT project's
`captures/arena-projectile-pixels.tsv`. They cover the spinning shot's 12
stamps and the beam's six stamps, six erasures and final target restore.
Two intermediate spin positions use the original RNG00 mask and ink planes
composited over the captured floor. The impact replay checks all eight
frame holds and restoration before the door supplies the damage record.
Connected CP437 and UTF-8 tests hold the door's next attack word and check
the restored target on both bitmap planes.

Twenty-four gambling checkpoints compare full frames on the original visible
page in draw order. They cover the slot handle and each reel before the next
result arrives, blackjack deals, hits, double-down and dealer reveals, the five
Stud backs and faces, the Craps rolling pose and masked dice, and the roulette
ball's movement, wrap and final parked position. The 11-pocket roulette replay
checks 37 timed frames over 616 ms, all pocket changes, and intermediate ball
pixels against the original mask and ink. DOS captured the first counter update
with the ball erased. The replay checks the moving sprite and the original
full-frame background at that boundary. The connected bitmap replay
holds each slot result until both blink planes show the preceding reels.
After quitting each of the five games, it checks both planes against the
original `GAMBLE1.PCC` lobby picture before sending another key. A final
Quit must restore the village. Paired DOS recordings with effects enabled and
disabled check the card sound requests
and frame delays. The timing reference is DOSBox at 18,000 fixed cycles with the
stock PC speaker.

The remaining captures cover tavern prices, advice, rankings, assassination,
blackout and theft, results in all five gambling games, magic equipment,
purchases, duplicate rings, identification and sale quotes, plus multiline chat
and paging on both nodes. The original draw order and key boundaries are
described in the PIT project's `docs/pterm-display.adoc`.

### PIT 4.17 display coverage limits

The following screens still contain substitute rendering or lack a matched
original frame. An original PTERM bitmap paired with its wire trace and
triggering input identifies the remaining dynamic fields and page changes.

| Screen or routine | Cases without a matched reference frame |
| --- | --- |
| Startup and Options | Alternate signup answer captions, the Immortals table and the Options alias retry with a restored BBS name. |
| Persistent footer | Retry and suspended states, and the five-minute adjustment events. |
| Arena and duels | Other combat messages and gauges, multiweapon opponents, inventory and spell effects, ambushes and multiplayer turns. |
| Bank, magic shop, battle log and instructions | Shop quantities, other equipment slots and quoted properties, previous-day logs and other instruction chapters. |
| Tavern and rankings | Other ranking rejections and intermediate theft and encounter frames. |
| Gambling | Additional hands and payout combinations. |
| Multiline and sysop screens | Other challenge and duel states, remaining chat event types, sysop chat and their restored pages. |
| Pointer and input | Cursor visibility in remaining prompts, held-button repeat and release timing, and temporary hitboxes independent of visible buttons. |

The shared GLF, PCC, font and sprite primitives have separate resource tests.
The equipment purchase/sale and loot comparisons above cover their recorded
states. Other branches still need matching reference frames.

Two challenge recordings cover an availability change after confirmation is
offered, a timeout on each node, a late acceptance and a subsequent decline.
In the connected bitmap test, clicking Quit while the target-number field is
open sends a framed uppercase Q. After the door acknowledges it, typing 2 and
Return sends the raw node number and the challenge continues through BBS exit.
The click coordinates and wire reply come from PTERM's two-node mouse capture.

Multiline recordings exercise all 50 documented calls where PIT checks for a
pending page in the village, shops, tavern, gambling lobby, arena lobby,
rankings and battle log. The gambling bank recording uses an independent
client because stock PTERM waits for an extra frame when returning from
banking. Two single-line log recordings check Next after a failed seek or a
missing file using the last count sent by the door.

The connected bitmap test receives one page before the first log row and
another after Next at the end of the log. It compares the title, sender and
body with original PTERM 4.17 screenshots, dismisses each with a mouse click,
then checks the restored log and clicks Today. The wire checks cover both
framed Space replies, the Today hotkey and the final return to ANSI.

The offline victory bitmap test compares all four trade dialogs with captures
from PTERM 4.17. The original door offered a Short Sword, Short Bow, Padded
Cloth and Healing Elixir in order. Each pixel check covers the opaque dialog,
including both item columns and the action buttons. The test clicks Take or
Leave, verifies each reply, and follows the session back to the BBS.
The saved-arena pixel check uses the original PTERM right-wall capture,
including the player sprite, across all 640 × 101 playfield pixels.
The ambush tests replay a Dark Avenger encounter and a consecutive
assassin encounter through the bitmap backend in CP437 and UTF-8.
The expected notice crops use the original PTERM resume dialog, which
shares the scene and caption routine, with the ambush captions from
the DOS executable drawn using the original MENU9.FNT glyphs. A click
outside the panel sends framed Space and dismisses the Dark Avenger notice.
The same bitmap tests check the early multiline busy-player warning.
The notice replays check the signup alias-check scene, ranking refusals,
the paid rival's quote and statistics, and multiline challenge failures
using the original glyphs, text, and positions. The stale-rank replay
skips the optional Return and checks that Quit works after the new rows.
A PCM digest checks all 66 voices against independent WAV extractions.
The recordings under `src/terminal/pit/tests` were captured from
the original 4.17 door using PTERM or an independent protocol client.

The LoD tests cover the 5.11 GTERM stream. The fixture in
`src/terminal/lod/tests/dos-client-probe.json` records serial exchanges
with the original DOS GTERM.EXE, including its executable hash. The bitmap
test replays that conversation in CP437 and UTF-8, then checks local input,
a partial-frame timeout, F10 restoration, and a second door visit.
The exit test sends the 5.11 team standings and the closing registration
text recorded on X-Bit or from an unregistered DOS GAME.EXE camp-out.
It checks the final RANK acknowledgement and full-screen BBS output arriving
in the same read as the closing text. First activation creates the BBS's
LOD directory. The client requests remote ANSI when matching assets exist
only outside the connected BBS's cache and the built-in library has no match.
With an empty BBS cache, complete terrain, inventory and scene regions are
checked against RGB digests from independent GTERM 5.11 PNG extractions.
The three scenes cover all three large-picture libraries. Each capture also
checks the header and Scott Baker's on-screen copyright against the original
8x8 font. The panel tests repeat the header check with a custom BBS font.
Synthetic resources in the BBS cache exercise local
ANSI checksum negotiation, bottom-up sprite rows, palette colors, mapper
packing, marker position and the orientation of both the local and saved scan.
The player status rows follow GTERM 5.11's terrain and character readout
(GT_DPMI.EXE display routine 02:3312). The connected test checks distance/zone,
danger, hunger names and colors, registration, and health, enemy, armor and
level-progress gauges across FULL, NOMAP, MISC and COMBAT updates. Each
gauge caption is right-aligned with a four-pixel gap before its track. The test
also checks inventory numbers, equipment roles, rank values and the song request
when playback is unavailable. A pull-mixer test checks PCM, channel level and
stop behavior from a one-note GDM module and decodes all twelve embedded
tracks to nonzero PCM with an empty cache. Connected captures check the
original 8x12 and 8x14 glyphs in the first and last ANSI rows and the
inventory layout at each height. The bitmap fixture disables physical audio. The decoder test also
covers malformed RLE, oversized packets, and FULL/NOMAP/COMBAT state merging.

The selected 5.11 door frames in `src/terminal/lod/tests/screens-511.json`
carry source stream hashes and byte offsets. Replaying the encounter in DOS
GTERM.EXE established independent RGB digests for the full enemy picture,
equipped sword, and full wasteland view after loot. The connected test
compares them through hits, a mid-fight NOMAP, defeat and recovery in CP437
and UTF-8. The map digest includes the stock tile frames and center marker.
The recorded ranking tests cover the flagged player in F2, grouped worth
in F3 and the door's completion score in F4.

The Metal Knights tests use serial recordings of the DOS 0.83β client
(METAL.EXE) and door (MK.EXE). The connected bitmap test negotiates from
a split invitation, plays a first turn, checks the map in the connected
entry's cache, and returns to an ANSI status query in both CP437 and UTF-8.
It also checks
password rejection and enrollment, mail composition, preview downloads and
cache reuse, built-in lobby and battlefield pixels in both render planes,
timeouts, and buying a Soldier by mouse. Preview, radar and satellite arrow
pans take six refreshes at 60 Hz. The renderer test checks sub-tile movement,
selection and viewport clipping on both pixel planes. The connected test checks
the seven-tile preview pan and exits during the return pan. The title
illustration and its prompt stay visible until a keypress. The replay checks that the first lobby request
waits for that keypress and that a door timeout during the pause returns to ANSI.
The lobby uses the landscape and beveled panel from the DOS client. METAL.EXE draws 5×8 glyphs from DATA.PIC at a six-pixel
horizontal pitch. Both render planes are checked against glyph masks from
DOSBox captures of METAL.EXE at 320×200. These cover the lobby title, list
label, game number and join command, the base menu, city title and shop headers.
The lobby replay also clicks a three-digit game number after paging.
Cached PIC files in the connected entry or a neighboring entry do not change
the stock artwork.
Separate member and guest sessions order Ground research through the city
menu and check the saved price, queue and project against the documented rules.
The guest also reaches the door's one-game enrollment limit. University tests
cover branch caps, insufficient funds, metropolitan queues and the final Air order. A
second connected replay selects a Commando from a stack, captures the
last opposing base and verifies the defeat mail, victory score, final
unit records and return to the BBS. The binary replay tests compare the
turn header, player records, unit batches, checksums, map edits, and score
with the DOS traffic. Cases cover daily city budgets, research completion,
all 33 unit purchases, the first city named from the built-in city list, roads,
resource claims, freight, wrecks, transports, combat, treaties, and base conquest. The conquest uploads send explicit dead slots beyond
the DOS client's shortened batch because the original door retains old
records in those positions. Recovery tests cover damaged records, retries,
map block boundaries, and a carrier cut before the final save acknowledgment.

Set `ST_MK_REFERENCE_DIRECTORY` to the original Metal Knights reference
directory when configuring a control-backend test build. With Pillow, the
art test starts with an empty cache and compares battlefield sprites, inspection
panels, player information, statistics, radar and the satellite legend with DOS
screenshots. The audio test compares all ten synthesized effects with independent WAV extractions. Bitmap fixtures disable physical
audio output. With NASM and DOSBox, the door test runs a disposable copy of
MK.EXE, creates a game, joins two other players, buys a unit and saves.
It then plays a prepared final battle and drops the carrier during the victory
acknowledgment. A fresh MK.EXE process confirms both player outcomes, the
cleared enemy units, the defeat message and the 15-point Hall of Fame entry.

The Thieves' Guild tests replay the Atari v2.5b door protocol. The native test
splits the identification and mixed command stream at every byte boundary and
checks both startup clips, their interruption by host output, the login
greeting level, the PSG cue and ocean ambience with pull-only audio.
The connected test uses all three ST modes with IGS on and off, in CP437 and
UTF-8. It checks the online menu, host replies, Return, renegotiation and
screen restoration. During door detection it checks the lower title bitmap
against `TG_TITLE.DAT`, the fire palette and successive 32×43 torch frames
against `FRAMES.NEO`. Its complete 320×200 tavern and battle frames, including
the attack menu, come from the released Mythyn Software Emulator V2.0 running
in Hatari 2.6.1 with US TOS 1.04. Each expected SHA-256 covers the RGB pixels
of that original capture downsampled from 640×400 by nearest neighbour.
Randomized animation phases and physical sound playback are outside these comparisons.

The [DDO F/X inventory](DDOFX_CONFORMANCE.md) describes Professional client
launches. The CP437 and UTF-8 bitmap fixtures install a DOS client by ZMODEM,
check the result of a damaged update, and exchange binary bytes through COM1.
The same read carries the first guest byte and the next terminal command.
The DOS Shell bitmap fixture checks bounded DOS scrollback, CP437 text,
live and historical selection, and mouse handoff to a VGA graphics program.
A mode 3 program selects 8- and 9-dot VGA character clocks at 80 columns.
The fixture checks the selected pixels and their unselected neighbors at
the right edge of a horizontal rule in both the 640- and 720-pixel rasters.
The connected Wren DOS fixture checks COM1 and screen restoration when a
guest exits while its scrollback is open.

The editing suites check ANSI mode 4 insertion, replacement and DECRPM
in CP437 and UTF-8, including clipping at horizontal margins, autowrap,
both last-column policies, ICH, REP and reset. UTF-8 cases also check how
the row shifts when a grapheme changes width.

The native `cterm_text` test changes the shared console style, cursor, window
and alternate font bank between printable characters in CP437 and UTF-8.
The connected attributes suites check the text, colours, pixels and reported
cursor across a deferred wrap followed by an SGR reset. They also check SGR 4, 21
and 24 on printed spaces, a whole erased line, and UTF-8 wide text. They
verify both blink planes and the separate link dots. Attributed
selection and rendition reports retain the underline. The native console test
uses a scaled seven-pixel font with disjoint underscore rows and nonzero padding
bits to verify the extended rule reaches both edges. Double underline is checked
at heights of 1, 2, 3, 9 and 16 pixels. Both orders of SGR 4 and 21 are covered.

The CP437 and UTF-8 attributes suites check colon-delimited RGB foreground
and background followed by underline in one SGR. They verify the rendition
report, both pixel planes and the following reset. The native `cterm_numeric`
test feeds that sequence at every input split and also checks indexed colours
followed by SGR 24.

The CP437 and UTF-8 attributes suites check SGR 8 and 28 across colour changes,
inverse video, selection, and reset. They verify both pixel planes, retained
glyphs, rectangle edits, clipboard text and status replies.

The connected attributes suites also check SGR 5 and 6 in adjacent cells,
cancellation by SGR 25 and reset, and the exact status and selection replies.
The bitmap animation test checks slow text, fast text and the blinking cursor
at each millisecond of their 1064 ms period, including fractional tick boundaries.

The SGR 9/29 tests check strike placement at cell heights of 1, 8, 9, 14 and
16 pixels. The connected suites check both blink planes, underline composition,
line erasure, rectangle edits, wide text, reset and rendition reports.

The SGR 53/55 tests check a full-width top row at cell heights of 1, 9 and 16
pixels. Connected CP437 and UTF-8 tests cover both underline styles, blink,
reset, erasure, rectangle edits, rendition reports and attributed selection.
The UTF-8 test also checks both halves of a wide glyph.

The Unicode presenter tests cover all 95 printable ASCII characters at begin
and commit, plus bytewise revisions to composed accents and two-column
keycaps. The connected UTF-8 movement suite writes an ASCII letter over each
half of a keycap and checks the cleared neighbour's pixels and the cursor report.

Connected console input reaches Wren claims and hooks first. Keys passed by
Wren go through local session controls, graphics and then CTerm. A script
can forward a replacement with `CTerm.sendKey` at the graphics stage. Both
paths preserve input order when RIP3 suspends drawing. The `term_key_forward`
test checks hook timing, replacement, hotkey activation and exact wire order
on CP437 and UTF-8 connections. Claimed mouse events synchronize held buttons
so a local gesture cannot appear later as a fresh guest press. Graphics
receives pointer coordinates only for forwarded events. Drag-to-copy paints changes
to the selected cells at up to 100 Hz and takes the final endpoint from the
release. Mixed-width scrollback repaints its hover title when the URL changes.

`cterm` and the connected ANSI margins suites cover screen-clear history bounds
for ED2 and FF, with origin mode on/off, and preserved rows outside the cleared
window. Repeating a whole-page clear on identical space cells leaves the ring
position unchanged. A different cell attribute or a graphics pixel preserves
the page. Native cases also position the terminal within a larger console.
The margins suites also check cursor placement after selecting an origin, saving
modes, and restoring a changed, unchanged, or unsaved origin mode.
The connected CP437/UTF-8 suites check complete cell and solid-colour pixel rows
for LF, RI, SU, SD, IL and DL in small/large scroll regions, including oversized
counts and reset recovery. Native IL tests retain every input split and the
bottom-row boundary. Existing `st_console` tests cover row-ring wraps, copies
with/without a fill, both pixel phases and outside/status-row preservation.
Synthetic bottom-row streams distinguish writes ending in column 79 from
writes reaching column 80, including trailing spaces and ordinary glyphs.
With LCF off and autowrap enabled, the latter scroll immediately; a following
LF scrolls again. Enabled LCF defers wrapping; autowrap off prevents it.
Native 80x25/80x43 cases cover partial/full-height regions, status-row
reservation, split input, cursor and history counts in CP437/UTF-8. Connected
cases cover origin mode on/off, text and independently expected solid pixels.
The observed v1.10b failure to scroll on a partial-region wrap is a reference
bug, not the expected behavior. Both clients return DA
`ESC[=67;84;101;114;109;1;333c`. A captured Rainwire login includes explicit
`ESC[23;80H` followed by a space before its LF; remote artwork is not used as
an expected image.

`syncterm_behavior_petscii_banks` replays the banner prefix, text and seven
outline bytes from ticket 306 on C64 and both C128 screen modes. It checks
the C64 startup default, explicit lowercase profiles, both bank shifts,
retained text, white corner pixels in both bitmap phases, keyboard bytes
and local reset. The native `cterm_text` test splits input at every byte.

`syncterm_atascii_glyphs` exercises all 255 drawable ATASCII bytes and quoted
end-of-line in Atari and Atari XEP80 sessions with the Atari font. Each capture
checks the glyphs, cursor and both bitmap phases, including the quarter-block
orientations and normal/inverse pairs. Native tests check every input split,
the local inverse keyboard toggle, reset during ESC quoting, binary screen
saves, a scroll at the bottom-right corner, CP437 input with the Atari font,
and encoding of all 128 base glyphs.

`syncterm_vt52_c0` checks every printable C0 slot in received Atari ST text
against its glyph index, including the Fuji halves and Bob Dobbs quadrants.
Connected bitmap captures cover all three ST resolutions with IGS on and off
and Atari ST, CP437 and UTF-8 connections. They check the cursor, NUL padding,
backspace, a raw escape operand, UTF-8 private-use input and the original TOS
Fuji raster in both pixel phases. Native tests exercise clear/home, every input split,
a logo wrapped across the right margin and the Atari ST codepage round trip for every byte.

`syncterm_control_cp437_delivery` checks each drawable CP437 byte in an
ordinary TCP text stream. The peer waits for the cell to paint and the cursor
to advance before sending the next byte. The ANSI-BBS case checks the glyph
index in all 256 slots, using doorway quoting for the eight control bytes.
The RIPv1 and RIPv3 cases exercise the drawable bytes in each mode with
RIP command recognition enabled.

`syncterm_behavior_graphics_{cp437,utf8}` checks that partial OO][ banners
appear immediately and the next command can follow the banner in the same
receive. Active OO][ commands start with U+00BD (½), encoded as AB in CP437,
BD in ISO-8859-1, or C2 BD in UTF-8. Connected checks cover ordinary text
containing UTF-8 continuation byte AB, malformed UTF-8, negotiation replies,
menu artwork and return to terminal text.

`syncterm_control_transfer` checks ZMODEM detection over a live TCP connection.
The peer waits for each asterisk and each partial startup byte to reach the
terminal before sending the next. The four-byte upload and download triggers
open the file picker and start the receiver respectively. The test also checks
that terminal output resumes after the batch.

Per-BBS graphics caches retain the legacy `RIP/` and `SkyPix/` subdirectories;
APC uses the BBS cache root. The RIP interaction suites check icon writes,
file queries and playback isolation in CP437 and UTF-8. `syncterm_skypix_cache`
checks legacy `SkyPix/` cache hits and new uploads for both SkyPix variants,
encodings and status-row choices.

[Musicomm](MUSICOMM.md) has explicit local activation and raw-byte note
ownership independent of text emulation. `musicomm` checks literal
handshake/MIDI/end bytes, split input, queue drains, PSG fallback/voice stealing,
held pitches, abort and lifecycle cleanup without physical devices. MIDI
session boundaries reset inherited pan/pitch/pedals/controllers, clear software
synth effects and cached DSP output, and drain backend-reported PCM latency.
`music_stream` covers blocked/reset/error/shutdown paths and repeated silent
session boundaries; the optional FluidSynth `--reset` probe checks actual
renderer tails separately without physical output.
`syncterm_musicomm` checks the connected menu, all low bytes, recovery and
coherent blank-scene/cursor captures in ANSI, RIP 1.54, RIP 3 and Atari ST/IGS sessions, CP437
and UTF-8. Audio and MIDI are disabled in the application fixtures. This does
not claim physical MIDI, original sender timing or Atari hardware validation.

The [RIPscrip 3.0 conformance inventory](RIP3_CONFORMANCE.md) identifies the
reference revision and maps protocol requirements to connected tests.
[RIPterm 1.54](RIP154_CONFORMANCE.md) has its own compatibility suite and historical captures.
`syncterm_rip3_mouse_CP437` and `syncterm_rip3_mouse_UTF-8` cover connected
simple mouse fields, host execution, captured coordinates, deletion and native
text/graphics press feedback and the adopted PR #115 gesture/identity policy.
The bitmap backend records the URI from a clicked `$GOTOURL$` field and the
clipboard fallback for a URI with an unsupported scheme. Direct and hover
requests exercise the URL confirmation dialog, including cancellation,
acceptance, and dismissal before a clipboard write.
`syncterm_rip3_buttons_CP437` and `syncterm_rip3_buttons_UTF-8` exercise
plain `1U` buttons, native clipboard faces (including inactive/protected reads
and partial-viewport padding), classic/Dixon labels, pointer
activation, reset-before-host, shared capacity and deferred host failure
recovery on four connection rasters.
PR #117 defines positional payload splitting and half-open hit boundaries;
native tests cover raw limits, reversed/degenerate faces and viewport snapshots.
PR #123 `1k` tests cover all 256 flag combinations, disjoint contained/crossing/
outside classes, absolute normalized WORLD selectors, deletion before painting,
COPY index-0 cleanup, opaque screen-phase patterns and once-only selector paint.
They retain surviving captures, cancel deleted ones, continue failed paint attempts
and reject unsupported flags nonfatally. PR #122 supplies clipboard eligibility/
padding and per-type geometry. Literal ICON/hot rendering is covered below;
filename/label macro expansion and persistent groups are covered below.
Auto-stamp captures implemented plain/clipboard faces before their label, mutates
protected live style flags only on success, and recovers after capture/font
failures. Tests verify exported dimensions/colors and current-clipboard replacement.
`syncterm_rip3_keyboard_CP437` and `syncterm_rip3_keyboard_UTF-8` run PR #121
byte/default/wildcard vectors, event consumption, HKEY gates, pointer cancellation
and reset/delayed FIELDID lifetime through real keyboard events. Native forwarding
checks cover ANSI/RIP1/RIP3 and pointer-only disable. The same connected
fixtures check the permanently reset ANSI Keyboard Action Mode, Backspace
transmission and the independent RIP scene keyboard lock. The native text-window
test covers compound set/reset mode requests across receive splits.
The [RIPv3 inventory](RIP3_CONFORMANCE.md) covers drawing, text windows,
host responses, assets, reset and recovery. Its source-block inventory
identifies the native and connected tests for each requirement.

The [BIG inventory](BIG_CONFORMANCE.md) covers numeric input, graphics,
interactive commands and audio. Its connected fixture checks the indexed
planes, cells, palette, cursor, replies and retained state together.

CGA 80x25 adds a 640x200 PC raster with 80x25 8x8 cells, 4:3 display aspect,
PC blink and cursor scanlines6..7. Stable mode32 appears before EGA in ordered
screen/canvas pickers without renumbering existing mode values or the
ID-indexed Wren name catalog. Native mode/startup/settings/profile/connection
and Wren tests cover geometry, ordering and persistence. `syncterm_cga_mode`
checks eight coherent CP437/UTF-8, status on/off and reconnect captures with
literal full-block rasters in both blink phases, palette/cells/cursor and RGB
interior samples. Physical audio/MIDI are disabled. BIG uses this mode for its 640×200 profile.

RIP, IGS and BIG command rejections are nonfatal warnings at the graphics input
stage. Native recovery tests and `syncterm_behavior_session_modes` verify
following graphics and ANSI/VT52 handling, continued bidirectional connection
use, and the normal notice on later remote disconnect. A separate
`syncterm_screen_mode_apc` capture checks square-pixel presentation for a BBS
entry before and after a remote mode change.
RIPv1 now retains unfinished ANSI prefixes across SOH/STX graphics commands,
then applies completion suppression before resuming ANSI. Native split/bytewise
tests and the CP437/UTF-8 RIP wire suites check independent replies, cell colours,
cursor and both pixel phases; see [RIP154_CONFORMANCE.md](RIP154_CONFORMANCE.md).
RIP numeric fields now share signed base-36/low-word decoding and explicit
consumer byte/word conversions and index bounds. Exhaustive native word tests,
split-input vectors and coherent CP437/UTF-8 wire captures cover independent
numeric state, replies and dual-phase pixels, including the corrected 0.005
Bézier fallback. Remaining reference differences and safe rejection policies
are recorded in [RIP154_PARSER.adoc](RIP154_PARSER.adoc).
RIP `1G` now copies absolute screen regions with RIPv1 alignment quirks and
keeps its historical whole-plane, overlap, split-input and clipboard tests.
The separate RIPscrip 3.0 command, RIP_SCROLL, uses drawing-port bounds and
supports seven exposed-source fill modes. Connected CP437 and UTF-8 tests
cover absolute WORLD conversion, overlap and clipping, offscreen ports and
independent ANSI blink planes. [RIPv3 scroll coverage](RIP3_CONFORMANCE.md#connected-rip_scroll)

RIPv3 `1g` copies a rectangle to a new X/Y position and applies its fill
mode to the exposed source. Connected CP437 and UTF-8 tests cover diagonal
overlap, one-pixel copies, clipping, offscreen ports and independent ANSI
blink planes. [RIPv3 copy blit coverage](RIP3_CONFORMANCE.md#connected-rip_copy_blit)

RIPv3 `w` changes the positioned text window. The entry console retains its
selected raster, grid and local status row. Connected CP437 and UTF-8 captures
cover all five window fonts on 640×480, 800×600, 1024×768, 1280×800 and 720×400,
including font-specific cells, artwork in the default 640×350 WORLD, ANSI
resumption, and scene reset. The RIPv1 wire fixtures retain their original
canvas, status-font and historical pixel expectations.

RIPv3 HCL bitmap playback uses the current port and its stored image
rectangle. Connected CP437 and UTF-8 tests cover clipped screen and offscreen
draws with the existing indexed palette and dither renderer. [RIPv3 bitmap coverage](RIP3_CONFORMANCE.md#connected-hcl-bitmap-playback)

RIPv3 `$HOSTDIR$` and `2<ESC>` select a directory within the connected BBS's
RIP cache. Media lookup falls back to the read-only Global RIP Directory.
Connected fixtures check named overrides, bitmap reads and writes, `$FILEDEL$`
of cached files, protection of global and other-BBS files, and recovery after
malformed names. [RIPv3 host directory coverage](RIP3_CONFORMANCE.md#connected-ripv3-host-directory-selection)

RIPv3 `1F` reports resource metadata through the active connection.
Connected CP437 and UTF-8 fixtures cover exact reply bytes and bitmap alias
sizes. Native fixtures exercise open and metadata failures. [RIPv3 file-query coverage](RIP3_CONFORMANCE.md#connected-rip_file_query)

`$FILEEXISTS(filename)$` provides a presence result in RIPv3 query and
graphical fields. Connected CP437 and UTF-8 fixtures verify the cache lookup,
ordered alias rewriting and literal recovery from rejected calls. [RIPv3 FILEEXISTS coverage](RIP3_CONFORMANCE.md#connected-fileexists)

Wire `1D` defines variables in live RIPv3 sessions. The connected tests
exercise literal defaults, byte limits, confirmation, cancellation and
ordered queries in CP437 and UTF-8. Reconnection verifies persistence and
session-only overrides. [RIPv3 RIP_DEFINE coverage](RIP3_CONFORMANCE.md#connected-rip_define)

RIPv3 `D`, `d` and `2A` update and select the current drawing palette.
Live CP437 and UTF-8 fixtures verify six-bit PALENTRY replies, protection,
copy and restore, and recoloring of existing indexed pixels at portable
display precision. [RIPv3 palette coverage](RIP3_CONFORMANCE.md#connected-drawing-palette-commands)

RIPv3 tone variables use the mixer and resume the invoking query after
playback. Native request and PCM fixtures cover the tone sequences and
cancellation. Live CP437 and UTF-8 fixtures verify expansion and invalid
argument recovery with audio disabled. [RIPv3 tone coverage](RIP3_CONFORMANCE.md#connected-tone-variables)

RIPv3 `1R` and `$>NAME$` play cached scenes through the live console. Connected
CP437 and UTF-8 fixtures check nested return, persistent drawing state, local
ANSI text and partial sequence isolation, child reply ordering, `3e` pacing,
mouse actions and recovery after missing or recursive files. A `.TXT` scene
with an active article still executes its RIP commands and routes ordinary
text into that article. [RIPv3 scene playback coverage](RIP3_CONFORMANCE.md#connected-rip_read_scene)

RIPv3 `1T`, `1t` and `1E` lay out prewrapped text in global column slots.
Connected CP437 and UTF-8 tests verify original MicroANSI glyphs in both pixel
planes, literal text, viewport clipping and suppression, signed justification,
column transitions and recovery. Live Dixon and LITT.CHR cases independently
check stroke or outline placement, fit and advance. [RIPv3 column coverage](RIP3_CONFORMANCE.md#connected-prewrapped-column-text)

RIPv3 `1e` and nonzero-article `1T` accept inline or cached text. The same
connected fixtures check wrapping, search highlighting, definition changes
and return to ANSI at `1E` or `#`. [RIPv3 article coverage](RIP3_CONFORMANCE.md#connected-raw-article-flow-and-search-highlighting)

RIPv3 `1A` switches between independent article cursors and keeps their overflow
streams open. Connected CP437 and UTF-8 fixtures verify interleaved articles,
saved source replay, article zero, and malformed selectors.
[RIPv3 selection coverage](RIP3_CONFORMANCE.md#connected-article-selection)

RIPv3 `$OVERFLOW$` drives continuation scenes through the live connection.
Connected CP437 and UTF-8 fixtures click a pager field and verify saved-page
rendering, boundary recovery, reset scope and cache cleanup. Native tests
verify the two boundary notices and page-index truncation.
[RIPv3 pagination coverage](RIP3_CONFORMANCE.md#connected-article-pagination)

BIG's `cterm_big`/`syncterm_big_input` additionally verify every input split,
continued same-connection graphics/ANSI/replies and explicit last-error/count
diagnostics. Its native collection/fill/line/bar fixtures check retained
failure prefixes with successful terminal input/polls; pending commands,
sources, flow, replies and deferred pointer errors are cancelled on rejection.

Connected IGS tests verify that the transport owns flow control. They fence
drawing and playback with a version query and check the exact reply bytes,
including with custom X5 characters and large repeat counts. Serial profile
and driver tests cover the configured handshaking modes.

[IGS conformance](IGS_CONFORMANCE.md) covers parser splits, raw payloads,
indexed images, graphics, console state, input, scripts and sound. Connected
fixtures check the three ST modes, wire encodings, status choices, reset and
reconnect with physical audio disabled. The [IGS command inventory](../src/tests/igs/conformance.json)
identifies the native and connected tests for each command.

SkyPix has its own parser and Kick 1.3/3.1 rendering expectations documented
in [SKYPIX_CONFORMANCE.md](SKYPIX_CONFORMANCE.md). Its application test covers
both variants with status on/off, Latin-1/CP437/UTF-8, configurable pixel canvases,
native Amiga fonts and complete descenders, system-font UI isolation,
transfers and delay/reset/disconnect recovery. Diamond 20 cases check independent
cursor-probe coordinates, mask clipping and proportional advances in both
variants/encodings on Amiga 640x200 and 640x400, plus literal 8x8 CP437 UI in
both modes. The 400-line cases check native glyph rows below Y=199, exact
canvas/status clipping, aspect ratio, reset and directory geometry restoration.
Startup and full reset select sixteen colours; upper-pen pixel checks cover both
phase planes without a mode command. Explicit eight-colour selection retains
depth-reduction, brush-promotion and cursor-complement coverage.
Primitive rendering edits the native indexed/RGB raster in place and preserves
untouched phase pixels. Native tests check exact damage, canvas/stride boundaries,
transparent glyph revision and exhaustive brush minterms/masks; application tests
check literal corner clipping. See the SkyPix raster implementation notes for the
remaining restoration, depth and scrolling snapshots.
The RoF caller-header regression retains a native font-reset baseline across
horizontal ANSI movement, so the following line cannot erase the lower glyph
rows. Literal complete-scene expectations cover both phases, variants,
CP437/UTF-8, status choices and 640x200/640x400; native tests cover every input
split and horizontal/vertical movement aliases.
Status reserves a row inside the selected mode without changing resolution,
aspect or system grid: 640x200 remains 80x25, 640x400 remains 80x50. Current,
Custom and non-Amiga modes (including 80x43's six padding pixels) have literal
mode-table geometry/boundary expectations in both variants and status choices.
Native-font wrapping
checks actual advances, exact-edge cases, explicit flushes, disabled wrap,
widened boundary comparisons and Unicode revision without a second wrap.
Depth tests cover all sixteen pens, four-bit text foreground/background,
reset/reduction/expansion and both pixel planes. Brush tests cover palette
ownership, first-blit application, depth promotion and standard ByteRun1
no-op/128-byte boundaries without weakening transfer error recovery. Literal Diamond i/W rasters check both planes after
wrapping, BS-space in JAM1/JAM2 and tcsh's BS CSI K deletion sequence; native
tests check all erase-line modes against the current font's ascent/descent.
`syncterm_skypix_welcome` checks the captured RoF Times/15 network lines
against independent native-strike pixel-mask hashes, with both variants,
CP437/UTF-8, status choices and reset/replay. Times/15 uses its native seven-pixel
nominal width for BS/tabs and wrap-off positioning; wrapping itself uses
actual advances. The Kick 1.3 first-line expectation is independently revised
for per-character ROM clipping; the 3.1 mask and final positions remain intact.
Native compositor tests
verify cursor overlay pixels, capture exclusion, clipping and snapshot cleanup.
An identical-cell clear followed by explicit graphics and a status-row update
must retain literal primary/alternate raster colours;
native SkyPix cursor tests check idle stability and clean background restoration.
This is separate from the ANSI
CP437/UTF-8 inventory below and from the historical RIP captures.

SkyPix cursor rendering follows SkyTERM: exact nominal width at the text
baseline, complementing active native plane bits with no idle blinking or
separate overlay. `cterm_skypix_cursor` checks widths 8/9/12/20, clipping,
exact background restoration, the command-entry effect at the first bang,
unknown/rejected commands, font/reset transitions, Unicode revision, brushes
and absence of cursor ghosts in brushes and retired scrollback. Unlike SkyTERM,
the implementation tracks its actual live underline separately from its enable
flag, removing it before mutation and movement. `syncterm_skypix_cursor` checks complete literal scenes
in both planes, palette/state and menu snapshot restoration across both
variants, CP437/UTF-8, status choices and 640x200/640x400. Old position/raster
fixtures now gate cursor operations explicitly and observe logical positions
instead of relying on JR-Comm overlay metadata. The selected text geometry,
separate CR/LF and broader ANSI support remain as documented in the SkyPix
reconciliation table.

`syncterm_skypix_cache` checks command-16 types 2/3 as opaque cache uploads
in both variants, CP437/UTF-8 and status choices. Literal SOH/STX packets test
CRC retry and duplicate protection, LF/NUL/high bytes and padding, shared cache
hits across types 2/3/20, filename confinement, unsupported modes, cancellation,
disconnect cleanup and following terminal input. Reply-fenced captures check the
retained brush and palette together in both pixel planes. It also checks type-3
loading after receipt/cache hits, padding, odd lengths, invalid-load retention,
type-2/20 isolation and reset using coherent sample/pixel/palette observations.
Physical audio is disabled, so application tests claim loading and immediate
muted-play recovery, not audible output.

The [1.10 SkyPix report review](SKYPIX_110_REPORT.md) maps all six reported
issues to the current implementation and tests. `syncterm_skypix_report` checks
RIP identification isolation, immediate outline/fill, positioned text, named
font framing and reset/editor recovery using literal full-scene expectations.
It also checks Pearl/8 and Opal/9 selection with trailing empty and explicit
extra numeric parameters, right-edge advances, and height-zero reset on both
Amiga resolutions, Kick variants, encodings and status choices. String positions
are independent of numeric positions. Native parser cases check all input splits,
empty strings, the 17-field/32-digit/1,024-byte limits, long unterminated input
and EOF recovery; command-16 uploads and cache hits also carry extra fields.
It covers both variants, CP437/UTF-8 and status choices with reset/replay;
native `cterm_skypix` checks every input split and bytewise replay.
`amiga_font_report` checks all 65 embedded native files and exact native
metrics/ink hashes for all 35 strikes in each Kickstart profile. The user's current ACIS
screenshot is recorded separately as manual verification, not a pixel golden.

`cterm_skypix_audio` checks the independent signed-PCM vector and literal linear
interpolation results before the common mixer. Pull/fake backends verify channel-1
routing, quantized periods, varying buffer sizes, continuous repeat phase,
zero-as-one, bounded buffering above 131000 source bytes, parser holds, backend
latency/failure, disabled/unavailable output, allocation failure, previous-sample
retention, odd/max-length input, reset/EOF/shutdown and active destruction. No
device is opened and no physical Amiga waveform/filter or audible claim is made.
The Wren host test additionally drains a long-sample queue, then checks refill
while connected/menu input waits run with a hidden cursor; caller timeouts and
borrowed-owner removal on destruction are retained.

`syncterm_skypix_mouse` checks the documented literal controller-1 bytes,
native zero-based pixels at sub-cell positions and scaled drawable mapping,
with both variants/encodings/status choices. It checks bright/dim M, the
Alt/Command-O and online-menu gates, disabled button-state recovery, UI/status
exclusion, reset, and local wheel scrollback. Native tests cover invalid/missing
pixel coordinates, boundaries and ANSI mouse requests during SkyPix. Command-22
gadget definitions check inclusive foreground fills, replacement without erasing
old pixels, endpoint slots, invalid definitions and unchanged controller-1 clicks
inside/outside the rectangle. Native tests also check retained five-word records,
all input splits, clipping, numeric wrapping and full-reset cleanup.

`syncterm_graphics_scrollback` checks the shared history path in ordinary ANSI,
RIP v1/v3 and both SkyPix variants, with status on/off and CP437/UTF-8 where
applicable. Literal coloured rectangles and two blink planes survive live
viewing, scrolling, palette changes, disconnect and reopening from the directory.
The RIP cases include an actual RIP_PIXEL command. The RIPv3 case scrolls
three 19-pixel MicroANSI rows and checks the original scanlines in the
16-pixel display grid for both live and saved history. SkyPix includes native Pearl
g/p/y text after remote font selection. Clipped/overlapping Surface copies and
text overlays retain their expected pixels. Input replies fence one coherent
capture; source expectations are fixture colours and pinned glyph rows.
Native CTerm/history tests check that plain text rows retain just their cells
and original geometry, and that a single graphics cell retains both pixel
planes of its row. They also cover ring wrap, capacity trimming, terminal
reset, invalid requests and destruction.

`syncterm_mixed_scrollback` exercises IGS 80/40-column transitions with a
reserved status row, both blink planes, panning, source-text selection and
directory restoration. Its UTF-8 case resizes from 80 to 53 to 132 columns and
holds a drag at the right edge until column 80 enters view. The Wren host
fixture captures the built-in Prestel font and a G1 mosaic at 12×20, then
draws them beside 8×16 history in a 424-pixel viewport. At the 56-pixel pan
limit, adjacent viewport pixels 3 and 4 intersect different Prestel cells.
The fixture checks the glyph and mosaic scanlines and the selection bounds
against both connected and detached row readers.
The same fixture holds a drag at the top and bottom of ordinary scrollback
and checks the highlight and exact multi-page clipboard text in CP437 and
UTF-8. It covers connected scrollback, the disconnect prompt, and history
reopened from the directory.

`syncterm_skypix_scrolling` checks exact Diamond/20 bitmap scrolling and a stable
bottom cursor using literal colour stripes in both variants/encodings/status
choices. Partial history strips join the next scroll without a gap at the live
boundary, including in disconnected and directory views. Native tests check
both phases, palette changes while a strip is pending, ring wrap and capacity
limits, reset, detached snapshots, an off-grid 19-pixel overshoot, ordinary cell
scrolling after a fractional move, and exposed background through Ruby/12's
font-row remainder. The raster scroll reaches the drawable bottom, independently
of how many whole font rows fit; status and mode padding outside that drawable
area remain intact. Literal box outlines crossing the old font-row boundary
stay continuous through Times/15, Ruby/8 and grid-aligned Pearl/8 scrolls on
640x200/640x400 in both variants/encodings/status choices. Expected full-scene
pixels follow SkyTERM's documented ordinary ScrollRaster copy rule. The RoF
login screenshot/capture motivated this test but is not an expected raster.

`src/tests/st_terminal_conformance_test.py` runs the normal application through
its control bitmap backend and a private loopback Raw connection, in CP437 and
UTF-8. Each group is a separate CTest `syncterm_conformance_<group>_<encoding>`.
Enable `ST_CONSOLE_TEST` and run `ctest --test-dir <build> -R syncterm_conformance`.

This inventory tracks the local Synchronet termtest reference at SHA-256
`a8bc360b2b1cd9c1b6041160d3e994a410132418fb568a369f3a10724915ab00`. It includes all 149 active output
cases, its one commented historical regression, and all 59 keyboard cases.
Repeated names have `.2` suffixes. The JSON manifest beside the runner is the
machine-readable inventory; each group fails if it misses an assigned case.
Update both inventories when adding or changing coverage.

Expected cells, cursor coordinates, colours and replies are specified independently
of the emulator. A terminal status reply fences input processing; a single control
checkpoint then captures cells, palette, planes and application state together.
Keys travel through the real application input and connection paths. Version and
optional capability replies have bounded format expectations; supported fixed
replies are exact. Pixel assertions cover downloaded fonts, conceal, copy/paste,
blink planes and palette changes without assuming physical palette-bank numbers.

The `syncterm_screen_mode_apc` control-bitmap test switches all thirteen
wire types on raw connections. It checks source-framed results, native
text and keyboard bytes, CP437 and UTF-8 round trips, 71 nine-pixel columns
in a 641×350 raster, page retirement with a reserved status row, and
live IGS geometry. Captures check square pixels on Amiga and Atari ST,
custom ratios on the native byte modes, and restoration of the preset aspect
when the override is omitted. The test exercises engine restart and automatic
disabling, including requests from RIP and DDO text windows. The native `screen_mode`
and `cterm_apc` tests cover field parsing, aspect inheritance and split CTSV.

The `syncterm_graphics_apc` control-bitmap test negotiates every engine over a
raw connection. CP437 and UTF-8 peers check the ANSI `ESC _` and VT52 `ESC ;`
introducers in both directions, text after the other introducer, split framing,
same-read switches, idempotence, conflicting requests, scrollback and the live
Wren engine ID. The suite changes the ANSI grid to 53 columns and the Atari ST
raster from 640×200 to 320×200. VT52 lists IGS and rejects enable and disable
requests for the six other engines, including a profile-selected DDO engine.
The test also checks a DDO Lite version reply and the transition from an ANSI
DDO text window back to the Atari ST parser.

The `queries` group checks all five XTWINOPS size reports in CP437 and UTF-8,
including a reserved status row, scrolling margins, interleaved CT24BC colours
and ignored malformed queries. An XTWINOPS 8 resize to 29×53 (rows×columns)
checks live text, both sixel planes, cursor position, and the relocated
host-writable status row. Single-axis resizes and malformed requests are
followed by a size query. The native `cterm` test splits requests and queries
at every byte and checks transport size notifications and the full 640×350
raster in 80×43 EGA mode.

The `queries` group checks synchronized output (DEC private mode 2026) in
CP437 and UTF-8. It verifies the frame boundary within a single write,
live cursor and mode replies, repeated set/reset, and RIS. The native
`st_console_test_backend` fixture checks all eight blink/cursor phases against
literal colours, palette and cursor changes during a hold, console switching,
and publication on an idle connection after the three-second timeout.

The supplemental `syncterm_behavior_cterm_reset_cp437` and
`syncterm_behavior_cterm_reset_utf8` tests invoke Wren's direct `CTerm.reset()`
with RIP off/on. They check retained screen text, default modes/margins/colours,
cursor state and exact replies after incomplete escape/decoder input, repeated
reset, reset from an input hook and a pending RIP prompt. Related cells, palette,
pixels and state come from one fenced control capture. Truncated UTF-8 displays
the presentation font's dedicated boxed-cross decode-error glyph, whose 8x16
raster is independently specified; native capture tests separately check its
U+FFFD text callback. Native CTerm tests retain history checks and real failures
before/after reset effects. This adds no new RIS sequence semantics or native
reset algorithm, and does not claim audio/native-display coverage.

The `keyboard` group also checks physical Alt+Keypad decimal entry: codepage
bytes, leading-zero Unicode, non-BMP text on UTF-8 connections and non-BMP
mappings on ATASCII/PETSCII/Prestel codepage connections, duplicate native
text suppression, invalid values and focus-loss cancellation. These expectations
come from SyncTERM's documented input convention rather than termtest.js.
UTF-8 checks require Alt+255 and Alt+0255 to send U+00FF identically.
CP1251, KOI8-R, CP850 and ISO-8859-1 connections check both direct byte entry
and the corresponding Unicode entry against fixed wire bytes. Wren tests also
check queued and claimed input across encoding changes with an independent
display font, including Unicode numeric input in menus.
Native X11 tests separately cover keypad aliases that could trigger window
shortcuts. Wren compatibility-key tests retain their font-codepage decoding checks.

The supplemental `term_key_forward` C test checks the session's shared native
keyboard-forwarding boundary against fixed output bytes in UTF-8 and CP437,
with RIP off/on. It covers Unicode and non-BMP text, NUL, explicit numeric
bytes, Shift-Tab, DoorWay Up, unsupported Alt keys, physical edges with
reporting disabled, invalid scalars/events, and a stopped output queue.
Forwarding must bypass script hooks and local session commands. Numeric byte
0x82 must remain CP437 é in a RIP session, independent of the renderer's
internal UTF-8 mode. These are wire-boundary checks; the control-bitmap
keyboard suites above retain application-level keyboard coverage.

Tab-stop tests cover insertion at the end of the list, sorted insertion,
duplicate stops, and reinsertion after clearing the list. The latter must not
mistake stale allocation contents for an active stop; the focused C tests also
run these cases under sanitizers.
Default-stop coverage checks widths 1, 8, 9, 20, 80, 132, 145, 160 and 8192,
exact reports (including replies larger than the former fixed reply buffer),
right-edge wrapping and bottom-row scrolling. Resize tests preserve custom and
deleted stops across shrink/grow, extend defaults into new columns, and respect
clear-all until reset. No stop beyond the initialized width is required.

The additional `recovery` group runs 48 bounded cases with seed `0x43544552`,
including overlong parameters, malformed strings, invalid UTF-8 and random bytes.
Every case must recover known cells, margins and cursor coordinates and answer a
query. TCP write boundaries are not parser chunk boundaries: the existing
`cterm_text` C tests retain exhaustive split/bytewise decoder coverage. The native
`cterm` test moves the console cursor between a split ESC and its CSI parameters
and checks that it stays there until dispatch. The `movement` group checks
CUP and SGR with embedded NULs against expected cells, colour and cursor report.

`cterm_music_render` holds foreground ANSI playback, APC audio waits on
channels 0, 1, 2 and 15, BEL playback, response output and application APC
hooks while the real presentation worker flushes independent pixel damage
and renders both cursor blink phases through the shared bitmap presenter.
CP437 and UTF-8 cases retain bytewise music input and following-text ordering,
then check normal completion, flush cancellation, audio shutdown and reset
recovery. APC dispatch closes the active parser display's batch before cache
I/O or callbacks, including APCs routed from the status display to its parent.
BEL and response callbacks likewise release their batch for playback or
transport backpressure. These are native headless rendering tests using
pull-only audio, without physical audio or MIDI output.

`cterm_numeric` uses a pull-only audio runtime to check long ANSI music
parameters without opening a physical device. It covers leading zeroes,
values beyond signed/unsigned integer ranges, all five numeric fields,
clamping, silent out-of-range notes, exact frame counts, split capture,
invalid capture and reset recovery in CP437 and UTF-8. Font DCS and macro
parameters are checked before narrowing; the control-bitmap `extensions`
group additionally verifies that oversized macro fields cannot replace an
existing macro, using exact cursor positions in both encodings.

`cterm_sixel` checks literal expanded pixel rectangles, opaque/transparent
backgrounds, background-only images, single-pixel output, every input split
and bytewise input in CP437 and UTF-8. Oversized dimensions, repeats and
palette selectors exercise saturation before narrowing, clipped background
storage, the last palette entry, zero pixel sizes, and tall rows that scroll
above the viewport. Cancellation, a replacement string, viewport changes,
reset and destruction cover partial-image ownership and cursor restoration;
unchanged geometry and failed resize requests retain the pending image.
The control-bitmap `extensions` group checks both pixel planes and cursor
coordinates from one reply-fenced capture for normal and oversized sixel
sequences; these fixtures do not open physical audio devices.

`syncterm_emoji_aspect` checks the independent grinning-face ink extents in
square-pixel and 6:5 tall-pixel colour banks at 8, 14, and 16 pixels high,
using a single control capture for related cells, both pixel planes and cursor
state. It repeats after terminal reset. Native mode/aspect-only redraw,
threshold selection, compressed-stream validation and copied font ownership
are covered by the console colour-glyph tests. No auditory or native-display
coverage is inferred from these bitmap checks.

`syncterm_emoji_presentation` independently checks two-cell emoji presentation
and single-cell text presentation across 8-, 14-, and 16-pixel fonts, with
colour both enabled and disabled. It covers native narrow symbols such as
smiling faces, hearts, weather, vehicles, and the hut; repeated resets must
preserve cell pairs and cursor advancement. A keycap that widens at the right margin wraps
and leaves a space with the current colours over the original character.
At 8×8, the VS15 watch narrows in place and its former continuation becomes a
styled space under the cursor. Native tests also cover narrowing at the bottom
right with deferred wrap and after an immediate scroll.
CP437 byte output retains its
original cell width. Font tests separately verify that native monochrome
outlines remain unchanged, centered when emoji presentation needs two cells.

Audibility and physical speed pacing are explicitly partial below. Real OS
clipboard/window operations and native console/input integration remain backend
tests. This inventory does not claim coverage of every sequence in cterm.adoc,
or of terminal emulations other than ANSI-BBS. Keep the specialized CTerm, audio,
RIP, APC, transfer, native backend and lifecycle tests. The focused `cterm_apc`
fixture also checks that cache store/list operations cannot overwrite or expose
`syncterm-cache-name.txt`, the visible per-BBS ownership metadata.

These headless fixtures set `AudioModes=0`, so they do not open physical audio
devices. BEL/music cases check parsing only; silence here is not an audio pass.

RIPterm 1.54 compatibility has a separate [historical regression inventory](RIP154_CONFORMANCE.md),
including reference rasters, parser boundaries, button interaction and capture UI context.
Its CP437/UTF-8 interaction tests also check host-command templates, local playback
variables and pick-list input with coherent screen restoration.
In both RIP engines, `ESC[1!` switches the stream to terminal passthrough.
The literal four-byte `ESC[2!` resumes RIP parsing. Native tests check split
and overlapping prefixes. Connected CP437 and UTF-8 tests check disabled
RIP commands as ordinary text and command execution after re-enable.
RIP raster checks compare both blink phases against the historical graphics
references and add literal packed-index, viewport/stride, RGB fallback and
clipboard expectations. Flood fill restores v1.10a's two-phase viewport output;
the single-plane-source blit contract is checked explicitly.

Failures print the case identifier and retain the outgoing input, exact reply
bytes, case trace, coherent snapshot and PPM under the build's
`reports/test-control` directory. Recovery IDs include seed and iteration.

| Reference case | Line | Group | Assertion scope |
| --- | ---: | --- | --- |
| `NUL` | 209 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `BEL` | 214 | extensions | Partial: parsing/recovery only; audibility needs audio-device validation |
| `BS` | 220 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `HT` | 228 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `LF` | 235 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `CR` | 240 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `NEL` | 245 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `HTS` | 250 | movement | Custom tab stops, sorted and duplicate insertion, reinsertion after clear; expected cursor coordinates |
| `RI` | 257 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `APC` | 262 | extensions | String consumption and surrounding visible text |
| `DCS` | 267 | extensions | String consumption and surrounding visible text |
| `PM` | 276 | extensions | String consumption and surrounding visible text |
| `OSC` | 281 | extensions | String consumption and surrounding visible text |
| `SOS` | 287 | extensions | String consumption and surrounding visible text |
| `RIS` | 292 | movement | Cursor home after reset |
| `ICH` | 298 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `SL` | 314 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `CUU` | 327 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `SR` | 340 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `CUD` | 357 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `CUF` | 370 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `CUB` | 383 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `FNT` | 396 | extensions | Ten SGR font positions, bright/blink precedence, attributed selection, cross-codepage glyphs and clipboard text, and independent main/status fonts |
| `CNL` | 414 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `CPL` | 429 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `CHA` | 444 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `CUP` | 457 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `CHT` | 484 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `ED` | 504 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `EL` | 531 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `IL` | 554 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `DL` | 585 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `CTSAM` | 607 | extensions | Partial: parsing/recovery only; audibility needs audio-device validation |
| `BCAM` | 624 | extensions | Partial: parsing/recovery only; audibility needs audio-device validation |
| `DCH` | 630 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `SU` | 643 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `XTSRGA` | 662 | queries | Exact reply; version and optional capability formats validated |
| `SD` | 677 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `ECH` | 696 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `CVT` | 708 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `CBT` | 732 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `HPA` | 754 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `HPR` | 767 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `REP` | 780 | movement | Repeated graphic cells and resulting cursor |
| `DA` | 795 | queries | Exact reply; version and optional capability formats validated |
| `CTDA` | 804 | queries | Exact reply; version and optional capability formats validated |
| `VPA` | 813 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `TSR` | 821 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `VPR` | 832 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `CUP.2` | 845 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `TBC` | 872 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `BCDM` | 894 | extensions | Doorway NUL quoting displays a literal CP437 control glyph |
| `DECSET` | 900 | extensions | Exact X10 mouse button-down report from injected cell click |
| `HPB` | 927 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `VPB` | 940 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `BCRST` | 953 | extensions | Leaving doorway mode restores cursor sequence parsing |
| `DECRST` | 959 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `SGR` | 970 | attributes | Logical RGB cell colours and rendered planes. Connected RIP3 tests also check indexed foreground and background colours on entry in Custom screen mode. |
| `DSR` | 992 | queries | Exact reply; version and optional capability formats validated |
| `BCDSR` | 1004 | queries | Exact reply; version and optional capability formats validated |
| `CTSMRR` | 1018 | queries | Legacy and ten-position font reports, rejected assignments, reset, cell dimensions and enabled-mode report; both mode-80 states |
| `DECDSR` | 1039 | queries | Exact reply; version and optional capability formats validated |
| `DECSTBM` | 1060 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `DECSCS` | 1081 | queries | Partial: speed setting/report; physical pacing remains a timing test |
| `CTSMS` | 1090 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `DECSLRM` | 1123 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `SCOSC` | 1145 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `DECSC` | 1153 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `CT24BC` | 1161 | attributes | Logical RGB cell colours and rendered planes |
| `CTRMS` | 1177 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `SCORC` | 1211 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `DECRC` | 1219 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `DECTABSR` | 1227 | queries | Exact reply; version and optional capability formats validated |
| `DECRQCRA` | 1236 | queries | CRC-16 calculated independently over captured modern cell ABI |
| `DECINVM` | 1243 | extensions | Defined cursor macro invocation reaches expected coordinates |
| `CTOSF` | 1249 | extensions | All three font payload lengths consumed; exact downloaded 8x16 glyph raster |
| `CTELCF` | 1272 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `CTDLCF` | 1291 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `OriginMode` | 1301 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `CUUClamp` | 1330 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `CUDClamp` | 1336 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `CUFClamp` | 1342 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `CUBClamp` | 1348 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `HPBClamp` | 1354 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `VPBClamp` | 1360 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `DECRQSS_m` | 1366 | queries | Exact reply; version and optional capability formats validated |
| `DECRQSS_r` | 1382 | queries | Exact reply; version and optional capability formats validated |
| `DECRQSS_s` | 1395 | queries | Exact reply; version and optional capability formats validated |
| `CTSMRR_4` | 1409 | queries | Exact reply; version and optional capability formats validated |
| `CTSMRR_5` | 1429 | queries | Exact reply; version and optional capability formats validated |
| `CTSV` | 1439 | queries | CP437/UTF-8 wire replies restricted to BS–CR/SP–~; native α/β transliteration, every other byte, malformed input, long/empty/disabled versions and retained split-input framing |
| `CTQJS` | 1450 | queries | JPEG XL capability reply (not joystick) |
| `SGR256FG` | 1461 | attributes | Logical RGB cell colours and rendered planes |
| `SGR256BG` | 1479 | attributes | Logical RGB cell colours and rendered planes |
| `SGRRGBFG` | 1497 | attributes | Logical RGB cell colours and rendered planes |
| `SGRRGBBG` | 1515 | attributes | Logical RGB cell colours and rendered planes |
| `SGRBright` | 1533 | attributes | All eight bright foregrounds, bold and faint intensity, DEC mode 32 and SGR reports |
| `SGRNeg` | 1569 | attributes | Cell colours and rendered glyphs with intensity applied before reversal, including repeated SGR 7, SGR 22, SGR 27 and reset |
| `SGRConceal` | 1600 | attributes | Concealed pixels, selection reveal and restore, clipboard text, plain and attributed STS with codepage bytes and wide UTF-8 clusters, rectangle edits and reset |
| `OSC4` | 1619 | attributes | Logical palette change and single-entry reset |
| `OSC104All` | 1651 | attributes | Logical palette change and full palette reset |
| `DECSCUSR` | 1676 | attributes | Block/underline raster and blink for styles 1 through 4, DECTCEM visibility and mode reports, style changes while hidden, and saved visibility |
| `AutoWrap` | 1698 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `RIScroll` | 1720 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `LFScroll` | 1733 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `DECSETBlinkBG` | 1747 | attributes | Logical RGB cell colours and rendered planes |
| `CopyPaste` | 1769 | extensions | Exact pixel plane restored; text cells stay erased (not OS clipboard) |
| `DECDMAC` | 1787 | extensions | Hex-encoded macro definition and invocation reaches expected coordinates |
| `DECMSR` | 1809 | queries | Exact reply; version and optional capability formats validated |
| `DECCKSR` | 1820 | queries | Empty and defined-macro CRC-16 with echoed request IDs |
| `DECSTBMScroll` | 1831 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `DECSLRMScroll` | 1852 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `SGRDim` | 1866 | attributes | Eight indexed faint colours, intensity changes, reverse video, explicit colours, palette edits and resets, and rendition reports |
| `CR.2` | 1884 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `LF.2` | 1896 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `BS.2` | 1909 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `HT.2` | 1922 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `NEL.2` | 1934 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `RI.2` | 1942 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `HVP` | 1950 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `HTS.2` | 1961 | movement | Exact report for explicitly installed tab stops |
| `LCFFullLine` | 1987 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `LCFDSR` | 2029 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `Regressions` | 2045 | editing | Active regression here; commented out in reference |
| `DECERA` | 2058 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `DECFRA` | 2068 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `DECCRA` | 2076 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `DECIC` | 2084 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `DECDC` | 2096 | editing | Expected edited/scrolled cell contents and cursor coordinates |
| `DECSSDT_hide` | 2108 | extensions | Status type zero, main last-row text and cursor |
| `DECSSDT_host` | 2119 | extensions | Host status text and main text routed to their respective rows |
| `DECCARA` | 2134 | attributes | Logical RGB cell colours and rendered planes |
| `DECRARA` | 2151 | attributes | Logical RGB cell colours and rendered planes |
| `DECSACE` | 2168 | attributes | Stream versus rectangular attribute-change cell boundaries |
| `CT24BC.2` | 2186 | attributes | Logical RGB cell colours and rendered planes |
| `FETM` | 2201 | queries | Exact reply; version and optional capability formats validated |
| `TTM` | 2212 | queries | Exact reply; version and optional capability formats validated |
| `CVTwithVTS` | 2222 | movement | Expected cursor coordinates; defaults, clamping and tab stops |
| `OriginMode.2` | 2235 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `SLMargins` | 2246 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `SRMargins` | 2256 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `CTSMS_CTRMS` | 2267 | margins | Expected cursor/cells or exact mode replies across margin/wrap transitions |
| `SGRNoBlink` | 2284 | attributes | Logical RGB cell colours and rendered planes |
| `SGRNormInt` | 2296 | attributes | Logical RGB cell colours and rendered planes |
| `SGRDefFG` | 2308 | attributes | Logical RGB cell colours and rendered planes |
| `SGRDefBG` | 2320 | attributes | Logical RGB cell colours and rendered planes |
| `SGRBrightBG` | 2332 | attributes | All eight bright backgrounds, slow and rapid blink, DEC mode 33, reverse video, resets and SGR reports |
| `DECRQSS_*x` | 2346 | queries | Exact reply; version and optional capability formats validated |
| `DECRQSS_*r` | 2352 | queries | Exact reply; version and optional capability formats validated |
| `OSC8` | 2359 | extensions | Hyperlink cell bounds and exact opened URI |
| `IN:Up` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:Down` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:Right` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:Left` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:Home` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:End` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:PgUp` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:PgDn` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:Ins` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:Del` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:BkSp` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:S-Tab` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:F1` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:F2` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:F3` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:F4` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:F5` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:F6` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:F7` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:F8` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:F9` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:F10` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:F11` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:F12` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:S-F1` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:S-F2` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:S-F3` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:S-F4` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:S-F5` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:S-F6` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:S-F7` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:S-F8` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:S-F9` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:S-F10` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:S-F11` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:S-F12` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:C-F1` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:C-F2` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:C-F3` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:C-F4` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:C-F5` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:C-F6` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:C-F7` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:C-F8` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:C-F9` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:C-F10` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:C-F11` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:C-F12` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:A-F1` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:A-F2` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:A-F3` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:A-F5` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:A-F6` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:A-F7` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:A-F8` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:A-F9` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:A-F10` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:A-F11` | input_keys | keyboard | Exact encoded bytes from injected normalized key |
| `IN:A-F12` | input_keys | keyboard | Exact encoded bytes from injected normalized key |

Custom font assignments are additionally checked by
`syncterm_font_assignments_CP437` and `syncterm_font_assignments_UTF-8` through
the control bitmap backend. Independent 256-glyph fixtures assert exact raster
columns for all four source attribute combinations, masked changes, untouched
assignments, retained cells, failed selection and reset recovery in coherent
captures. Native `cterm` tests cover per-geometry remote mapping metadata and
restoration; these checks do not claim new remote-font protocol behavior.

MIDI's `music_parse`, `music_decode`, `music_calibrate`, `music_player` and
`music_stream` tests
independently check all 84 ANSI pitches, existing articulation/frame rounding, SMF0/1/RMID,
tempo/running status/SMPTE, split SysEx, FIFO limits, internal PCM bounds,
external channel-zero gain/fade/wait/cancellation and runtime shutdown. The
calibration tests check independent K-weighted sine references, separate
channel DC offsets,
DC-only silence, silent/error paths and state
restoration using the actual ANSI synth voice. Literal program messages and
file/ANSI transitions check voice selection without changing MIDI-file
instruments. PCM player captures check fixed source calibration with unchanged
channel gains, wide mixing before clipping and fade/recovery behavior. Final
PCM power diagnostics exclude DC independently in each stereo channel.
Live MIDI shares the worker and decoder, retaining partial messages, running
status, SysEx and held voices across writes. Literal split-input tests cover
wire recovery and realtime; injected-sink tests cover bounded continuous PCM,
raw/file/ANSI transitions, copied FIFO ownership/backpressure, completion
positions, flush/fade/error recovery and in-flight shutdown quiescence.
IGS N uses this queue; its parser/session coverage is tracked separately in
the IGS inventory. No physical-device coverage is implied.
Optional final-output captures support independent loudness comparisons;
unweighted RMS is not used to claim equal perceived loudness.
Manually selected synth checks compare onset and sustained levels across
eight pitches and verify dry ANSI/file-effect restoration where supported.
They render into discarded buffers or the pull-only mixer without devices.
The `extensions` control group checks the unavailable replies for MIDI (102)
and tracker modules (103), rejected cache paths, channel 0 state, and
seven-octave ANSI capture recovery in CP437 and UTF-8. The native CTerm
test sends split `QueueModule` APCs and pulls PCM from a silent XM followed
by an audible MOD, checking FIFO order, completion and channel 0 controls.
These tests do not claim native MIDI-device or auditory coverage. MIDI and
PCM masks are both disabled in shared headless application fixtures.


The connected RIPv3 suites run over TCP in both CP437 and UTF-8. They
check button and pointer input, font metrics, grouped and resident queries,
table copy and restore, text-window and viewport reset, and clipboard paste.
Text-window cases retain ordinary ANSI text and cursor state in the same
capture as the RIP graphics. The [RIPv3 inventory](RIP3_CONFORMANCE.md)
links these protocol requirements to their tests.

The controller input fixtures exercise HID report parsing and the Program
Settings mapper, then send reports to a raw BBS peer through the connected
Wren, graphics and CTerm paths. Both CP437 and UTF-8 fixtures assert the
same ASCII report bytes. A session test counts provider polls through plain
text, capability queries, enable, disable, reset and local hook changes.
The connected fixtures check first-enable inventory ordering and local hook
delivery with remote reporting disabled. Synthetic HID reports cover hotplug, hats, button
identity and scaled axes. A wired XUSB fixture shares a connection with a HID
gamepad and checks the XUSB inventory, independent trigger values and release. Hardware and OS driver access require separate
verification.
