# RIPscrip 3.0 conformance

The target is RIPscrip 3.0 in SyncTERM's separate RIPv3 engine, using [reference revision
1e0bff4190bc2bc10faf357b060a4a4c2e6e535b](https://github.com/RealDeuce/remote-imaging-protocol/tree/1e0bff4190bc2bc10faf357b060a4a4c2e6e535b/version/3.0)
from `RealDeuce/remote-imaging-protocol:stable`.
The reference supplies the RIP command grammar, framing, required effects,
and inherited asset formats. RIPtel 3.1 is evidence for interpreting those
requirements. Rendering is judged by protocol behavior on the agreed
canvases. RIPlib extensions, future proposals, external application launching,
and exact RIPtel raster reproduction are outside the compatibility target. The
level-9 `G` descriptor at RVA `0x81bd0` invokes `ripWebBrowser` from
`0x252aa` in the catalogued 3.0.7 DLL and is excluded.

`$GOTOURL(name)$` resolves the named RIP user variable and passes its stored
URL to the connected hyperlink handler. A click or key activation follows the
link directly. Other requests, including a BBS command or a hover, display
the URL and require confirmation. Cancel is selected initially. In safe mode
or for an unsupported scheme, the dialog offers to copy the URL instead.

## Acceptance scope

An active requirement must identify a RIPscrip command, variable, framing
rule, or interoperability rule and the observable effect it requires.
For example, wire `2T` selects a RIP text window, `1U` defines a button and
its host response, and `ESC[!` queries RIP capability. The RIP session
owns routing and recognition of RIP messages, including the private `ESC 7`
and `ESC 8` controls for its text-window snapshot. Ordinary ANSI bytes use
SyncTERM's existing CTerm rules. RIP text-window commands can use CTerm
APIs to configure geometry, apply RIP erasure and cursor operations, and
retain or initialize supported window state.

Generic ANSI grammar, terminal modes, editing, character mapping, and
keyboard handling remain terminal work. Telnet negotiation remains
connection work. RIPtel's VT-102 mode, native UI, client defaults, and
private resources are outside the compatibility target. Host asset operations follow the
approved per-BBS cache and shared read-only RIP resource policy.
Earlier language versions supply requirements where RIPscrip 3.0 inherits
their commands or formats. The RIPv1.54 preservation suite covers its own
behavior, including historical quirks.

When a reference block mixes a RIP requirement with other behavior, the
ledger's `scope` field identifies the clauses used for acceptance.

**The pinned RIPscrip 3.0 requirements are implemented in connected RIPv3 sessions.**
The ledger records 6,173 implemented source blocks, 3,397 context blocks and
218 exclusions. All clarification issues have a disposition. The completion
check and the native and connected tests described below cover this scope.

The final connected run covered all 40 RIPv3 test groups in CP437 and UTF-8.
A separate TCP replay of the original `acc.rip` at 1024×768 reached its
authored buttons. Clicking “Home Phone Number” returned the host byte `D`.

## Connected behavior

The connected overlap test places two RIP pixels on opposite sides of a text-window
edge. Scrolling the window by one row moves the inside pixel by eleven device pixels
and leaves the outside pixel in place.

Ordinary and extended text windows use the same MicroANSI cell metrics.
At 792×592, mode 4 uses the 799×599 bank’s 18×21 cells. At 720×400,
the nominal 40×25 grid gives 18×16 cells. An extended window requesting
20 columns in 340 pixels therefore switches from mode 4 to mode 2, whose
9×16 cells fit. The fallback glyph face remains a client choice.
[PR #351](https://github.com/bbs-land/remote-imaging-protocol/pull/351)

Outline font measurement and drawing use the DPI projected from the connected
device and the current WORLD. A 1280×400 connection with a 1×400 WORLD draws
a ten-point MARIN F and reports a device advance of 7104 in both encodings.
The font-format review also verified all thirty MicroANSI subrecords against
the shipped data. Each stores codes 1 through 255, with code zero implicitly
blank. [PR #348](https://github.com/bbs-land/remote-imaging-protocol/pull/348)
aligns the font overviews with the detailed byte layout.

The command index has been checked against the detailed chapters. Connected
CP437 and UTF-8 sessions discard reserved level-1 N/O/S, level-zero ESC and
the legacy dollar opcode. A chained color and pixel still execute, and the
host receives only its requested reply. The index now agrees on erase color, soft reset and
cursor selection after [PR #328](https://github.com/bbs-land/remote-imaging-protocol/pull/328).
The authoring guide now agrees with the command chapters on port and cursor fields,
resource filenames, scene framing during article flow, command line endings and
encoded-stream handling. [PR #331](https://github.com/bbs-land/remote-imaging-protocol/pull/331) · [PR #332](https://github.com/bbs-land/remote-imaging-protocol/pull/332)

Connected template tests cover repeated chaining, a self-reference that remains
literal after the second pass, and assignments in discarded feeds. A button
captures an angle reference at click time and evaluates its ordinary variable
on later use. With July 18, 1993 as the test clock, the original template now matches
all 76 bytes in the corrected example, including the literal `$DOW$^m` and
the empty middle parentheses. [PR #335](https://github.com/bbs-land/remote-imaging-protocol/pull/335)

A connected entry handler plays one menu scene for two different fields.
Its graphics-text argument uses FIELDID to choose the message, and the rendered
ink matches the corresponding literal label. A separate photo-button click
checks that local JPEG playback uses the image style selected after button
creation. The host-response index now distinguishes immediate, stored and hover
queries and gives exact control bytes and capability-query examples.
[PR #337](https://github.com/bbs-land/remote-imaging-protocol/pull/337)

The corrected address example matches the four CR-terminated lines from
six prompts. A required, positioned prompt using the reserved PASSWORD name
returns empty. The editable example uses TESTCODE instead.
[PR #338](https://github.com/bbs-land/remote-imaging-protocol/pull/338)

Connected header tests split a malformed three-segment header across writes.
The final invalid digit prevents its HARD reset and button deletion. A query
chained after the error observes the original slots. The valid header prunes
only the unprotected button and selects environment zero. Continued polygon
tests check both four complete vertices and excess coordinate digits, with a
subsequent point confirming parser recovery. The corrected reference uses the same four
vertices as the connected test. Both copies of the introductory scene now
identify the Small stroke font at 3:1 scale with left/top alignment.

The connected reset fixture sends the guide's mixed `RESET(BUT, CUR, 30, BASE, S5)`
and `RESET(PAL, CUR, 30, BASE, S5)` examples. It checks both live entries and
all three saved areas, then restores the original table from protected slot S4.
BUT selects zero after its current-entry reset. PAL keeps its selected index
even though that entry becomes undefined.

Wire bitmap fitting uses exclusive far edges after WORLD projection. The
connected STRIP6 example repeats at 320×17 pixels on a 640×480 display. A
collapsed source draws no bitmap pixels, can allocate a clear clipboard, and
can delete an explicit duplicate. Missing resources use the original request
for marker placement. [Bitmap geometry](https://github.com/bbs-land/remote-imaging-protocol/pull/346)

The connected bitmap fixture sends the two commands in the four-pixel BMM
example over a TCP session. With the source colors in the drawing palette,
the AND stamp preserves RGB 123456 at pixels 0 and 2 and clears pixels 1 and
3. The OR stamp fills the cleared pixels with F0F00F and 0F0FF0. Both blink
phases and the adjacent row are checked after each command.

The first group, bitmap loading and capture, closed 22 of those blocks.
Wire `1I` and `1b` now apply Boolean image modes to the visible destination
in each blink phase. Connected tests check keyed BMM loads, an inverted mask
palette, palette adoption during XOR, and readback from a duplicated port.
The clipboard fixtures cover low-word capture extents.

The drawing geometry and composition review closed 29 blocks. Connected
captures exercise XOR on truecolor text beneath affine ellipses, pie and
chord closures, rounded rectangles, retraced strokes and polygons with holes.
They also distinguish solid COPY borders from patterned polygon borders.
PR #314 resolved the remaining viewport block. A wire viewport whose
exclusive far edge exceeds the signed 32-bit DEVICE range preserves the
previous rectangle and activation state. Connected queries check the
largest valid boundary on each axis and the first invalid one.
[Upstream PR #314](https://github.com/bbs-land/remote-imaging-protocol/pull/314)

The file-request group closed 11 blocks. Connected tests check FILEDEL
replies and cache contents, XFER's 37-filename and 20-byte argument limits,
and individual file outcomes after a cancelled or disconnected download.

The wire-field review closed six entries. Connected block-mode transfers
exercise one-byte zero fields and base-64 field terminators before the filename.
A malformed prefix leaves the following command usable. The historical
v2.A1 surplus rule is recorded as context for the 3.0 delimiter rules.

The font-effects and retained-text review closed 13 entries. Connected
tests check decorated MARIN text over truecolor pixels, and distinguish the
lifetimes of retained text and prepared metrics across table saves, viewport
erase, HEADER, and full drawing resets.

The host-expression review closed 17 entries. Connected tests distinguish
CP437 and UTF-8 byte ordering, run a three-image cycle through a stored
button action and nested local scenes, and check the field and clipboard
after label cancellation. PR #316 subsequently specified the exact response to a rejected host
argument. Connected button clicks and immediate queries now preserve the
literal `$RAND("bad")$` between two successful assignments. A clipped
opening dollar also survives without invoking the incomplete command.
For `$RAND(bad)$`, the callback rejects the argument on both passes.
The query or button sends its original spelling, even with a user variable
named RAND. An accepted XFER that subsequently fails in block mode issues
only one request.
[Upstream PR #316](https://github.com/bbs-land/remote-imaging-protocol/pull/316)

A backslash before FILEDEL's only closing parenthesis makes its argument
list incomplete. The second pass removes the backslash and sends the
literal expression. The file survives. A quote that explicitly rejects
an argument preserves every byte of the rejected span.
[Upstream PR #320](https://github.com/bbs-land/remote-imaging-protocol/pull/320)

A local RIP file invoked by a field inherits its numeric identity. The
connected mouse fixtures read field 7 in two nested files after deleting
the original field. The native session fixture dispatches field 8 while
field 7 is suspended in playback and checks both replies and the end of
the outer handler's scope.

The mouse and button review covers scaled face effects, descenders on
stroke and outline labels, and suspended labels on the clipboard port.
At 1024×768 and nominal size 22, a centered DEFAULT EX label moves up
three pixels when descender fitting is enabled and it contains Q or g.
U leaves the baseline unchanged. Triplex and Dixon lower the underline
for Q and g. Classic CHR button labels now use upright strokes measured in
the button’s creation WORLD. For the centered Triplex `UQ` example, the
baseline and Q underline are at Y=130 and 137. With flag 8192 they move
to 128 and 135. Connected captures exercise both vertical scales and
check the one-row underline on every side of the face. The 640×350
ALPHA 4 scan-line tables are historical.
[Upstream PR #325](https://github.com/bbs-land/remote-imaging-protocol/pull/325)

Custom-palette checkbox tests check dragging out, returning, committing once
and restoring the displayed selection. Before the first pointer sample, a coordinate query uses DEVICE (0,0).
Each ordinary pass keeps its position and button sample across a delay.
[Upstream PR #319](https://github.com/bbs-land/remote-imaging-protocol/pull/319)

A soft reset clears the protected old current port’s image style and keeps
its remembered copy rectangles. Other protected ports retain both. A hard
reset discards those definitions. Saving the port table with no assigned
clipboard still captures the selected screen port, offscreen pixels, resident
queries and copy rectangles. Restoring it leaves the visible screen intact.

`TW` is RIPscrip's table keyword for a **text window**. A text-window
definition records its position, size, font and activation/protection settings.

Connected sessions check a three-digit UltraNum WORLD of 32768 × 65535,
retention after an oversized axis or malformed field, and a switch back
to the two-digit MegaNum prologue. At 2:1 scale, adjacent XOR fills cover
their shared edge once and an outline includes its far corner. Changing
coordinate or drawing settings alone leaves the presentation revision
unchanged. The next draw still publishes the resulting pixels.

Chapter 1.2 distinguishes the range of a coordinate field from the
world-frame setter’s 0–65535 range on each axis. A three-digit UltraNum
can encode 65536. Sending that value for either axis preserves both
dimensions. [Upstream PR #322](https://github.com/bbs-land/remote-imaging-protocol/pull/322)

Palette resets publish the selected slot’s stored colors after resetting
the requested entries. This also applies when a table reset skips the
protected selected slot. A rejected master-palette block can leave a
stored prefix that becomes visible on that later upload. Connected captures
check both blink phases and all 64 master colors. With slot 5 selected,
`*` and HEADER bit 2 leave slot 5 selected and undefined. Reselecting
it restores its default colors. HARD and HEADER bit 8 select slot zero.
[Upstream PR #326](https://github.com/bbs-land/remote-imaging-protocol/pull/326)

A fresh drawing style has zero stored fill rows and a zero user line mask.
Its selected solid brush and pen cover every pixel. Wire `s` sets the eight
rows, and `S` loads the selected preset's rows. Wire `=` uses the supplied
line mask for custom lines. Connected tests draw with each selection and
verify both blink planes after live copy, reset and whole-table restore.

On a connected session, first use of wire `2T` copies the current window's
direct colors, cursor request and explicit tab stops. First use through
`$CUR(TW,n)$` creates a fresh window. HEADER maximization preserves the
font binding, ESC snapshot and whole-table backup. Restoring a text-window
backup during an article preserves the partially received word. ESC restore
also preserves an article defined after the save, including its next line.
A physical key reaches the host after a repeated extended definition or a
live reset of window zero clears the window's keyboard lock.

The directory offers RIPv3 for square-pixel screen modes. A 640×400 LCD
entry at 8:5 qualifies. A 640×400 entry at 4:3 opens at 640×480 (80×30).
Custom uses the configured columns, rows, font height and aspect ratio.
Current uses the active console raster and aspect.

SyncTERM uses the effective connection mode’s font height to choose its
RIPv3 text-window default. An 8-pixel font selects MicroANSI mode 0 and opens an 80×42
window. The 14- and 16-pixel fonts select mode 2 and open an 80×24 window.
At 1024×768, mode 0 uses 12×17 cells. The 42 rows occupy 714 scan lines,
leaving 54 pixels below the text available for graphics. Status-bar visibility
preserves that layout. An explicit mode 0 `w` can address all 43 nominal rows.
[PR #354](https://github.com/bbs-land/remote-imaging-protocol/pull/354)

Wrap starts enabled.
A host can select a different font for a window. Recreating the default window
restores the choice derived from the connection mode.

The connection owner supplies ordinary ANSI text rendering, automatic replies,
nonblocking input and continuation pumping, delays, bundled classic/outline
fonts, live ENV/STYLE/PAL/PORT/BUT/TW tables and backups, TW entry copying and live reset, bitmap/clipboard operations and remembered-pair PCB paste,
trusted per-BBS asset reads/exports, in-scene bitmap errors, basic prompts and pick lists,
session/persistent variables, local modifier/capacity queries and WAV playback
through the existing mixer when audio is available. The first playable WAV,
tone sequence, or IFS query whose answer depends on WAV support acquires the
shared audio engine. Silent connections, resets and stop commands leave it
unopened. Persistent variables use
`rip3-variables.bin` in the existing RIP cache, separately from 1.54 storage.
Device geometry comes from the entry's selected raster; WORLD remains independent.
The three 4:3 presets remain supported without overriding other entry modes.
Device sizes outside all six MAF records and their ranges use the 640×480 fallback glyphs; vector and
outline scaling use the actual device dimensions. CR, LF and form feed
terminate RIP commands. A command's CRLF is consumed even when split across
reads, while ordinary text keeps its own line endings. Processing
failures are diagnosed and discarded inside RIP3, never returned as connection
errors. Constructor/accessor and transport failures remain distinct.

## Reference and regression coverage

The [requirements inventory](../src/tests/rip3/requirements.json) maps individual
source blocks to implementations, tests and compatibility decisions. The
[reference review](../src/tests/rip3/reference-review.json) records the adopted
revisions and source digests. The [RIPterm 1.54 suite](RIP154_CONFORMANCE.md)
retains the historical captures for the separate 1.54 engine.

## Port query grammar and numeric correction

PORTW/PORTH and PORTX0/Y0/X1/Y1 consistently accept the shared decimal selector,
PORT/VIEW type and WORLD/DEVICE domain grammar. The macro parser discards
empty comma fields. The resulting argument list takes optional fields from
the end, so `(CUR,,DEVICE)` fails because DEVICE occupies the type position.
Leading zeroes and case-insensitive keywords work under Base Math 64, and
numeric selectors remain decimal. The RIP parser handles invalid references
locally and processes the next reference on the same connection.

These queries deliberately implement the documented intended numeric semantics,
correcting RIPtel 3.1's all-six inverted-success callbacks. The stable reference's
full-world query section explicitly permits identifying such a correction. Its
original expression-preserving failures remain recorded as historical behavior;
the new engine does not claim to reproduce them. Counts and exclusive ends stay
wide through signed world conversion: a stored INT32_MAX last pixel can report
2147483648 device pixels or a larger world count. Negative port-relative origins
retain floor rounding. Undefined/inactive targets retain the intended 0/-1
sentinels; protection does not block reads.

`rip3_port_query` independently checks 44,928 name/selector/case/optional-prefix
combinations against literal geometry tables, with base64, current slots 0/1/35,
every decimal slot, CUR/cur and leading-zero selectors. Existing all-canvas
captures verify unchanged pixels/state alongside replies, live ENV/frame
precedence and nonfatal malformed CP437/UTF-8 references. Additional literals
cover full 2^31 dimensions, large world results and negative fractional origins.
Live CP437 and UTF-8 tests send all six variables through RIP_QUERY with
leading, intervening, trailing and all-empty fields. They check exact port
and viewport replies in both coordinate domains, inactive port sentinels,
and a valid reply following a malformed reference in the same expansion.

## Connected scene header and input lock

The RIP3 session decodes level-0 `h` in base 64 and validates every segment
before applying any effect. It accepts the pinned revision and flag ranges,
wire continuations, and pipe, CR, LF, and form-feed terminators. A zero segment
count ignores additional decoded fields. The historical type-9 argument stride
is evaluated within bounds so the standalone invalid form and documented mixed
form retain their distinct outcomes. The enclosing session handles runtime
failures and continues with subsequent segments.

The connected path now applies SOFT and the represented HARD reset operations,
selects the six table zeros, and runs the typed segments in wire order. Those
segments can select and prune live tables, update environment settings and
viewport bounds or activation, clear selected backup areas, stop waveform
playback, and clear the physical screen to RGB black. Numbered backup deletion
skips protected saves and clears one existing slot per segment. The scene input
lock consumes keyboard and mouse events and selects the wait pointer. A valid
`#` or subsequent header releases it. Incoming commands and replies continue
during the lock.

An accepted hard header or `RESET(HARD)` clears the ANSI text-window save
before fallible setup. SOFT and headers without a hard reset retain the save.
Native tests inject a failed hard setup and verify that a later environment
segment still applies. Headless TCP tests exercise the real terminal input and
screen in CP437 and UTF-8 at 640x480, 800x600, 1024x768 and 720x400.

The type-3 window segment has connected coverage for active-state and
caret gates, current versus all targets, protected entries, fixed and
floating query cleanup, and base, numbered and stack backup cleanup.
The [completed type-3 profile](#connected-header-text-window-geometry-and-erase)
also covers retained-font geometry, target-local cursor home and the current
palette's index 0 erase.

The [completed type-2 bounds and fill profile](#connected-header-port-black-fill)
uses separate gates for bounds reset and literal black fill.

The [palette upload and HARD reset tests](#header-palette-uploads-and-hard-reset-coverage)
cover palette realization and the HARD state inventory.


## Connected refresh expressions

`2R` validates four reserved digits in the current base and stores the
expression on the connection. It produces no reply at definition time.
`$REFRESH$` and Alt+F5 expand the stored expression using values at the time
of the request and send it as a separate host reply. A delay or prompt in
that expansion suspends the caller and the reading of subsequent commands.
Membership in the ordinary host expansion classes still controls where
the variables can execute. The refresh evaluator uses ordinary control
notation and live lookups with template slots disabled.

`$NOREFRESH$`, an empty definition, `$OFF$`, SOFT, HARD and header flag 16
clear the binding. A malformed or failed replacement leaves the previous
binding available. Headers without a reset or flag 16 retain the binding.
The local shortcut respects the scene input lock.

Static inspection confirmed the original slot 117 handler at RVA
`0x46bd9`, assignment at `0x3e43c`, and the independent send path at
`0x3e4bb`. The ordinary `REFRESH` callback at `0x29031` calls that sender
and emits no inline replacement. These traces used the same verified
driver cited in the scene header review. They did not involve executing
any original binaries.

The native session tests cover ordering through delays and prompts,
cancellation, failed allocation, template and graphical exclusions, and
recursive invocation. TCP tests cover both wire encodings, control bytes,
late expansion and the connection's key-event handler on 640x480 and 720x400
rasters.
The same refresh path supports [modal pick lists](#connected-pick-lists).


## Connected HEADER text-window geometry and erase

Type-3 flags 1, 4, 1024 and 2048 now apply the retained-font maximization
through the live text-window owner. Each eligible window keeps its font,
ordinary/extended kind, ANSI definition and queries. Its nominal grid uses the
existing device cell metrics, with both rectangles at device origin and
full scrolling margins. The addressed window's live cursor homes. Its CSI-saved
position and requested caret state persist. The operation prepares a replacement
view through the existing definition-copy machinery without copying or
repainting scene pixels. Native resource failure preserves the target and
allows later targets in the header to proceed.

A header that explicitly maximizes an unredefined entry window uses the default
mode's nominal grid with the entry window's existing metrics and font binding.
The configured entry raster and its unassigned MicroANSI mode remain intact.

Flags 4096 and 8192 use the documented shared whole-window erase with current
graphics palette index 0. Connected captures distinguish that color from ANSI
and STYLE backgrounds and verify the centered margins, physical screen
placement, offscreen port selection, activation and protection behavior. Erase
homes the target's live cursor and retains its CSI-saved position. The existing
caret flags retain their independent active-state gate.

The header fixtures exercise CP437 and UTF-8 on 640x480, 800x600, 1024x768 and
720x400. They verify retained font and kind, stage-local activation, ordinary
corners, target-local homing, no geometry repaint, ANSI attributes and tabs,
and CSI cursor recovery. The native session fixture checks failure continuation
and fixed/floating query retention. Native CTerm definition and connected TW
COPY tests cover the reused definition transfer.


## Connected HEADER port black fill

Type-2 flags 8192 and 16384 clear the full physical extent of each addressed
active port to opaque RGB black. The all form visits defined ports, including
protected entries. The current form uses the logical port after any earlier
selection in the segment. Screen ports clear their region on the shared canvas.
Bitmap ports clear their own storage for later explicit copies. The existing
RGB pixel representation and damage tracking carry both operations. Subsequent
palette changes affect indexed pixels while the clear pixels stay black.

The fill retains the stored viewport, cursor positions, image style, queries,
remembered copy rectangles, selections and backups. Flags 2048 and 4096 set
full viewport bounds without painting when the target is already active and
unprotected. An earlier activation in the segment can make the bounds reset
eligible.

The CP437 and UTF-8 live fixtures exercise protected current screen and bitmap
targets, inactive targets, all-port clearing with overlapping screen rectangles,
physical edge clipping, retained drawing clip and palette changes. They copy
the cleared bitmap through its original remembered pair. Native checks cover
partial and repeated clears, retained screen and floating queries, and bitmap
and query restore from an independent PORT backup.

## Connected HEADER clipboard deletion and OFFSCREEN

Type-2 bit 4 addresses the assigned clipboard port. RIPtel's header consumer
reads port-system +0xa at RVA 0x16f1c, the same field read by OFFSCREEN(CLIP)
at RVA 0x2f607 and by the GET_IMAGE helper. The logical current port lives
independently at +8. SyncTERM uses its existing clipboard assignment for this
operation. The driver was inspected as bytes using the verified original
DLL fingerprint recorded in the reference review.

An eligible target loses its definition and clipboard assignment. Deleting the
logical current port falls back to screen port 0. Protected targets retain
their assignment. An absent assignment has no effect, and a stale one is
cleared. An assigned zero is cleared while the screen and other ports survive.
Ordinary port deletion and header pruning also clear the assignment when they
remove its port. Whole PORT backups retain their independent assignment and
bitmap snapshots. The header's earlier bit 2 uses the ordinary port selector,
including creation of an unused screen-port slot.

OFFSCREEN(CLIP) returns the assigned slot or -1. OFFSCREEN's default, FREE,
TOTAL and USED modes report decimal device pixel counts using the allocator's
existing budget. The accounting includes inactive and protected bitmaps.
Native and live tests cover malformed modes, radix independence, the
protection and deletion branches, bitmap creation and reclamation, selection
order, continued input, and backup restore. A native fixture supplies stale
and port-zero assignments to exercise those recovery paths.

PR #157 answers the remaining screen-port initializer questions in issue #156.
The [PORT 0 initializer tests](#connected-header-port-0-initializer)
record the field effects for type-2 bits 1 and 8.

## Connected MTW text-window maximization

The connected host interpreter validates the full selector list before applying
MTW. The default is CUR. Explicit decimal slots, CUR and ALL run in argument
order. An individual allocation failure preserves that target and allows later
targets and host output to proceed. Undefined, inactive and protected windows
are skipped.

MTW and the type-3 HEADER geometry flags use one maximization operation.
Read-only inspection of the fingerprinted RIPtel driver shows the host callback
at RVA 0x2e32b calling the HEADER helper at 0x83a5. The retained font's nominal
grid uses the target's current cell metrics. Both rectangles start at device
origin, and the operation resets vertical and horizontal scrolling margins in
SyncTERM. The addressed live cursor homes while its CSI-saved position and
caret request persist. The existing raster is preserved, including when a
noncurrent window is the target.

The native fixture checks late syntax rejection, continued execution after
allocation failure, repeated selector order and resident query retention.
Connected CP437 and UTF-8 cases check ordinary and extended geometry,
activation/protection, no repaint, ANSI attributes, tabs, designation,
split ANSI input, and restoration of the earlier ESC 7 snapshot after MTW.

## Connected HEADER PORT 0 initializer

Bit 1 prunes unprotected nonzero ports, selects port 0 and initializes its local
drawing state. Bit 8 retains the current definition and its protection while
pruning other unprotected nonzero ports. It initializes port 0 only if the
logical current port is nonzero after the earlier selection and deletion stages.

The initializer writes the viewport, graphics cursor, image style and copy pair
on the existing screen port. It restores full viewport bounds and homes the
graphics cursor. The image style returns to viewport fallback with flags zero,
and the pair becomes absent. Screen-port identity, activation, queries, screen
pixels, saved PORT backups and ANSI state persist. A surviving nonzero port
keeps its own cursor, image style and copy pair.

Headless TCP tests in CP437 and UTF-8 cover bits 1 and 8 with active and inactive
PORT 0. They verify early port selection, bit 8's zero-current skip, palette and
environment retention, the ANSI cursor and ESC 7 snapshot, coherent scene
pixels, and copy pair retention or removal. Restoring a PORT backup reinstates
the saved pair. Native session tests confirm fixed and floating query ownership.

## HEADER palette uploads and HARD reset coverage

Type-4 flags 64 and 128 leave RGB values, definitions and protection unchanged.
SyncTERM resolves the selected palette when presenting indexed pixels, so
uploading the same entries has no visible effect. That also covers both outcomes
of RIPtel's flag 128 guard, which reads outside the palette array. An explicit
palette selection earlier in the segment still changes the indexed pixels.
Direct-RGB pixels keep their colors. [Pinned HEADER palette contract](https://github.com/RealDeuce/remote-imaging-protocol/blob/266a26951d211a8f9069cefa16a95da7d33b4e41/version/3.0/ripscrip/1.1-protocol-and-command-hierarchy.md#button-graphics-style-palette-and-environment-flags)

The headless TCP fixtures in CP437 and UTF-8 verify both upload flags, combined
flags, palette selection and protected or undefined current palettes. They also
exercise HEADER bit 1 and `RESET(HARD)` with protected live entries, protected
numbered saves, base and stack saves, and an assigned clipboard. Both reset
paths clear those entries and saves, select slot zero in all six live tables,
restore the default palette and keep the connection usable.

The later [connected HARD reset milestone](#connected-hard-reset-lifetimes)
records the implementation of the field and lifetime profile.

## Pick-list contract review

The reference review established that RIPtel's list parser returns a selected
span to the ordinary scanner. The host-response executor sends its result after
both passes. The updated specification defines parsing, placement and expansion
for the [connected pick-list implementation](#connected-pick-lists). [PR #162](https://github.com/bbs-land/remote-imaging-protocol/pull/162)

## Connected drawing palette commands

`D` writes a block of packed RGB colors to the current drawing palette, and
`d` writes one entry. Every field uses base 64, including count, start,
entry and precision. Both accept only precision 8. The block carries its
declared number of colors, allows a shortened final value, and may be empty.
SyncTERM validates the entire block and its range within the palette before
changing any entries. A protected current slot rejects both writes.

`2A` reads a one-digit slot and one or two flag digits at the current
Base Math. Base 36 requires uppercase letters. Flags 4 and 8 protect and
unprotect the original palette, then
selection runs, then flags 1 and 2 protect and unprotect the selected palette.
Flag actions run in that order, including after an attempt to protect slot
zero. The published `2A04` example selects slot zero with source-protection
flag 4 in the original parser. [Wire grammar discrepancy #2](https://github.com/bbs-land/remote-imaging-protocol/issues/2)

Both writes store the high six bits of each component. The indexed renderer
publishes each stored component multiplied by four, with 63 displayed as
255. Thus RGB `(1,2,3)` displays as black and `(255,255,255)` displays as
white. Copying, selecting and restoring a palette retain these values.
`PALENTRY` returns the inclusive range as six-bit RGB triples prefixed by
`6;`. [PR #181](https://github.com/bbs-land/remote-imaging-protocol/pull/181)

Native tests compare palette values, source and destination protection,
full-block bounds, decode failures and recovery. Connected CP437 and UTF-8
fixtures check exact replies and publication on existing indexed graphics,
including palette copy and restore, out-of-range rejection and the empty block.

The default palette supplies 16 desktop colors, 16 grayscale levels and a
224-entry RGB cube with blue varying fastest. The native raster test compares
all 256 entries against the reference table. On live CP437 and UTF-8 sessions,
the reset fixture checks the full six-bit `PALENTRY(CUR,ALL)` reply and draws
one pixel in each entry. It verifies that palette edits recolor existing art
and `RESET(PAL)` restores its original colors. Table reset skips protected
slots and publishes defaults for an unprotected selected slot whose definition
was cleared. Reselecting that slot recreates its default table, and HARD
selects the default palette in slot zero.

## Connected tone variables

RIPv3 BEEP, BLIP, T, ALARM, MUSIC, PHASER and REVPHASER execute through the
ordinary host-variable evaluator in live sessions. Arguments and defaults
follow the original RIPtel 3.1 request traces. Valid actions expand to empty
text, including when audio is unavailable. Invalid arity or numeric values
retain the reference in ordinary expansion and report a parser diagnostic.
[Pinned tone contract](https://github.com/RealDeuce/remote-imaging-protocol/blob/2900e843f911b05183620c110e43f381d90abc38/version/3.0/ripscrip/4.4-tone-and-sound-generation.md)

The mixer pulls a finite sequence from a separate tone channel. It generates
sine PCM as needed and carries fractional frames between notes. The RIP input
pump resumes the query after the mixer consumes its final tone. Local input
and disconnect handling can continue while the sequence plays. A wrapped
sweep stops before repeating its starting frequency. Session cancellation
clears the queued tones.

Native tests compare independently specified frequency and duration requests
for all seven variables, including a full modular cycle and a maximum MUSIC
count. A pull-only session fixture checks sound samples, split pulls across
note boundaries, query ordering, and cancellation. Connected CP437 and UTF-8
fixtures exercise actions with audio disabled and check recovery after bad
arguments.

## Connected local JPEG and WAVE playback

Immediate and stored host programs execute `$(PHOTO.JPG$` and `$)SOUND.WAV$`
in their ordinary two-pass expansion. A directive consumes its source and
inserts no reply bytes. Computed filenames can use the earlier angle pass.
The filename decoder accepts a quoted dollar and budgets 20 decoded bytes.
SyncTERM appends `.jpg` or `.wav` when the corresponding extension is omitted.

JPEG uses the current port's image style, indexed palette and existing image
presenter. The session reads local assets through the trusted resource lookup.
The waveform form uses the same channel as wire `1w`. A missing or rejected
asset leaves the following host text and the connection usable. Live CP437
and UTF-8 tests verify source retention, selection of a computed name, a
quoted name from REFRESH, image placement, and recovery after malformed media.
The native waveform fixture verifies the reply and PCM output with the
decoder available and the reply with it unavailable.

The shared filename parser supplies captured input substitutions, decoded
bounds and recovery to the local media paths. [PR #163](https://github.com/bbs-land/remote-imaging-protocol/pull/163)

## Connected HARD reset lifetimes

Both entry points now clear ordinary template slots, group publications and
live scene state. The running host response keeps its prepared bytes and field
identity, and both user-variable stores survive. Immediate `RESET(HARD)`
sets scene revision zero and retains the keyboard and mouse lock. HEADER
records its revision and then applies its own unlock and optional relock.
Remote bytes continue through both operations. [Pinned HARD profile](https://github.com/RealDeuce/remote-imaging-protocol/blob/430f052d0e1d93af6a56aff343d379a5709cdcd5/version/3.0/ripscrip/1.3-world-view-virtual-canvas.md#hard-reset-state-and-lifetime)

Fresh TW 0 uses the configured font's nominal grid, the loaded MicroANSI
metrics for an exact device bank and nominal cell sizing on custom rasters.
The existing CTerm initializer clears explicit tabs and per-window state while
keeping partial ANSI syntax. PORT 0 becomes active with a full viewport, and
the clipboard assignment clears even when it names slot zero.

Native checks exercise font 4 at 1024×768, protected backup and query cleanup,
the metric and ANSI save lifetimes, a committed grouped action and the two lock
outcomes. TCP fixtures in CP437 and UTF-8 verify both entry points on four
rasters, including partly received CSI, fresh tabs, live default selections and
palette-independent black pixels. HARD also clears article layout and paging
state. The application still uses its established default MicroANSI font and
wrap choice.

## Connected pick lists

An eligible RIPv3 host response can pause for a list in either ordinary pass.
The evaluator retains the raw selected response and resumes after the
replacement. Pass one can supply a directive to pass two. Pass two inserts
the response verbatim. The client sends the completed response after both
passes. Empty or malformed closed lists insert empty, and an unmatched opener
leaves ordinary scanning active. [Pinned pick-list profile](https://github.com/RealDeuce/remote-imaging-protocol/blob/1d46feda7d82001ee6f8b7c614defaa439facb43/version/3.0/ripscrip/5.4-popup-lists.md)

The modal supports keyboard navigation, highlighted hotkeys, mouse selection
and scrolling through 64 choices. An optional list accepts Escape. A required
list keeps focus until the user makes a choice. A left-button press and release
must target the same choice. Other button transitions leave that press intact.
Modal keys and clicks can
answer a pick list during a scene input lock. Each axis uses the current
WORLD extent and selected device raster, with the final rectangle fitted to
the client surface. The portable layout uses an 8×16 font with up to 18 visible
choices. It uses the console's positioned raster view and existing damage
flags, restoring both planes and the cursor when the list closes.

The native query tests exercise delimiter quoting, raw and display bounds,
pass timing, playback timing, cancellation and malformed recovery. Connected
CP437 and UTF-8 fixtures exercise immediate queries, REFRESH, mouse fields and
button hotkeys. They check withholding of response prefixes, button identity
across suspension, codepage wire-byte limits and raster restoration on
640×480, 800×600, 1024×768 and 720×400.

## Font switching on the entry raster

The status-on TCP cases run all five MicroANSI font selections against the
separate RIP3 engine. An ordinary `w` definition changes window-local
geometry and cursor placement while the entry grid, raster and local status
row retain their settings. The graphics sample projects through the default
640×350 WORLD. The same capture checks the new ANSI cell, cursor, status-row
font and retained graphics. The test also covers a drawing command during an
unfinished ANSI CSI and a fresh draw after scene reset.

The RIP 1.54 wire suite retains its original byte-aligned RIP_COPY_REGION
cases and font-mode assertions. The separate [RIP_SCROLL profile](#connected-rip_scroll)
covers the 3.0 command.

## Connected RIP_SCROLL

Level-1 `G` reads all five coordinates at the current XY width and base,
normalizes the source endpoints and converts absolute WORLD positions to
device pixels. It copies the inclusive source vertically within the full
current drawing port and applies the requested fill to the exposed source.
Pattern fill uses the physical eight-pixel phase. Corner fill samples the
original normalized source corner and falls back to RGB black when that
corner is outside the port. [Reference PR #165](https://github.com/bbs-land/remote-imaging-protocol/pull/165)

The engine captures the source before writing. The screen path uses the
console raster to copy ANSI pixels in both blink phases, while the offscreen
path reads and writes the selected port bitmap. Scroll preserves logical
terminal cells and the remembered clipboard pair. Connected CP437 and UTF-8
tests cover overlap, port and surface edges, all seven fills, malformed
coordinates, offscreen presentation and blink phases at 640×480 and 800×600.
Native port tests cover source-read failure before writes.

## Connected RIP_COPY_BLIT

Level-1 `g` decodes its six coordinates at the current XY width and radix.
It normalizes the source corners, projects all coordinates to device space,
and copies the inclusive rectangle in either axis. The final reserved digit
is optional and its value is ignored. An identity translation leaves the pixels in
place. The descriptor at slot 96 and handler at RVA `0xb7a4` establish the
dynamic widths, inclusive copy spans and same-surface COPY operation.

SyncTERM clips paired source and destination pixels to the current port and
backing surface. It fills available old-source pixels outside the actual
copied destination. Modes 0–5 retain those pixels or fill them with drawing
color, background color, solid fill color, the current fill mask, or RGB
black, respectively. The viewport's active flag gates the command. The
viewport rectangle leaves the full port available for copying. Screen
copies read both blink phases from the rendered screen and leave the logical
terminal cells in place. Offscreen copies operate on their local bitmap.

The adopted specification resolves the earlier width and edge-fill discrepancies.
[PR #185](https://github.com/bbs-land/remote-imaging-protocol/pull/185)

The connected CP437 and UTF-8 fixtures check diagonal overlap, inclusive
single-pixel copies, all six fills, device pattern phase, malformed bodies,
three-digit UltraNums, screen and offscreen bounds, and separate blink
planes. The native port fixture checks source-read failure and preservation
of the remembered port-copy pair through the shared copy path.

## Playback filename substitutions

The ordinary HCL scanner recognizes all four playback prefixes and prepares
the name before media dispatch. It budgets 20 decoded wire bytes, folds
ASCII lowercase, applies each captured field, mouse and modifier substitution,
and supplies media-specific extensions and BMP aliases. A complete token owns
its brackets and quoted dollars. Overlong references retain their original
spelling, and an unclosed reference leaves later scans active. Graphical
consumers preserve playback references as literal text.

Connected JPEG cases in CP437 and UTF-8 check lookup through the real port
presenter, including a press dragged outside a field, identity after field deletion on release,
foreground Shift state, and decoded wire-byte bounds. Native filename vectors
check all four request kinds. The WAVE session PCM fixture checks that a missing
`$OFF$.wav` preserves the running sound and that a file by that name plays
through normal lookup. Wire `1w` recognizes its stop sentinel. The scene
request uses the [connected local scene reader](#connected-rip_read_scene).

## Connected HCL bitmap playback

`$<file.BMP$` decodes a local bitmap and uses the current drawing port's
stored device rectangle, with exclusive far edges. An unset rectangle uses
the viewport at playback time. All-zero wire style coordinates create a
one-pixel target. The renderer intersects the target with the port, viewport
and backing surface, and anchors sampling and dither to the unclipped target.
[Reference PR #167](https://github.com/bbs-land/remote-imaging-protocol/pull/167)

Bitmap playback uses opaque COPY and the current indexed drawing palette.
It leaves the file, palette and image flags intact. The CP437 and UTF-8 TCP
fixtures exercise source-palette translation, indexed and 24-bit BMPs,
aliases, each placement boundary, all flags set, clipped dither and separate
offscreen rendering. Missing and truncated files let the host program
continue with its suffix.

## Connected RIPv3 host directory selection

Each connection starts with its existing per-BBS `RIP` cache and no explicit
protocol name. `$HOSTDIR(name)$` and `2` followed by ESC select a `HOST-<NAME>`
child of that cache. Clearing the name selects the per-BBS `RIP` directory
again. The wire command normalizes the literal before expansion. A literal
`$OFF$` clears the selection. An expanded `$OFF$` selects that name. [Directory syntax](https://github.com/RealDeuce/remote-imaging-protocol/blob/9716850d93ba720097af2a3e100e633c6797ac38/version/3.0/ripscrip/6.2-asset-delivery-and-storage.md#rip_switch_directory)

The second lookup location is the `RIP` directory in SyncTERM's user data
directory. On XDG systems this defaults to `~/.local/share/syncterm/RIP`.
File Locations lists it as **Global RIP Directory (Read-Only)**. Host commands
can create directories and write assets inside the connected BBS's RIP cache.
Writes reject linked cache roots and linked named directories. The selected name
remains available if directory creation fails. `$FILEDEL(...)$` removes regular
files in the active directory inside the BBS's RIP cache. It uses caseless
filename matching with the supplied extension and leaves links, directories and
ambiguous matches alone. Each filename is attempted independently. Global RIP
files remain read-only, including when a requested name is absent from the cache.

Connected CP437 and UTF-8 cases cover the normal and graphical variable paths,
wire command expansion, file lookup and replacement, deletion and link handling,
and malformed input recovery. The 12-byte limit counts one byte per original
codepage character and the actual encoded byte count for UTF-8 sessions.
Connected tests accept 12-byte names and reject 13-byte names through the
variable and the expanded wire command, including names whose storage grows
when decoded from CP437.

## Connected RIP_FILE_QUERY

RIPv3 `1F` prepares the ASCII filename tail, then strips DOS path
components for cache lookup. Mode 04 echoes the prepared name and uses a
colon before the size. A failed open of the first matching file is silent.
Metadata failure on an opened file returns success with zero fields. The
launcher transmits the engine replies with one CR where specified. [Reference PR #169](https://github.com/bbs-land/remote-imaging-protocol/pull/169)

Explicit ICN, HIC and MSK aliases use the planar equivalent size for a
supported bitmap header. For example, a 70-byte 9×2 BMP reports 22 through
its ICN alias. Direct BMP queries use the file length. The ordinary length
uses `-1` when it cannot fit the signed 32-bit request. [Win32 file-position contract](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-setfilepointer)

Connected CP437 and UTF-8 tests compare complete replies for hits, misses,
aliases, global fallback and malformed-command recovery. Native fault tests
distinguish lookup, open, length, metadata and time-conversion outcomes.

## Connected user-variable formats

Inline variable prompts apply the `ANY`, `ALPHA`, `NUMBER` and `ALPHANUM`
input modes to typed and pasted input. `ALPHA` and `NUMBER` accept ASCII
letters and digits respectively. `ALPHANUM` accepts both. The user can
accept a prefilled value unchanged. The `#` directive echoes the field
with literal `#` characters and preserves the accepted value for storage
and replacement.

The `*` directive keeps the active editor and its input in place on Escape.
The prompt offers submission through Enter and OK. An accepted empty field
uses the normal empty-value storage and replacement rules. Transparent
retrieval of an existing value still completes immediately.

The variable processor applies `TONAME`, `TOUPPER` or `TOLOWER` to the
selected response, stored value or default before emitting or storing it.
Conversions change ASCII letters and preserve other bytes. `TONAME`
capitalizes the first letter of each contiguous ASCII letter run, including
after punctuation, digits, whitespace and high bytes. [PR #310](https://github.com/bbs-land/remote-imaging-protocol/pull/310)

Connected CP437 and UTF-8 fixtures cover restricted typing and paste,
masking, unchanged prefills, conversions, exact replies and recovery
after an invalid format.

## Connected user-variable storage lifetime

Connected fixtures use the same directory entry across successive calls.
They verify the session-first lookup, the persistent destination when both
flags occur, and copying a converted value between the two stores. A saved
empty field still returns `NULL` after reconnecting. The session-only value
disappears at hang-up. Invalid `%` prefixes and cancelled edits preserve
the stored values, and the connection continues processing queries.

Questions and defaults retain up to 100 characters, and a variable value
retains up to 255. The engine counts one character per source byte on a
codepage connection and counts Unicode scalar values on a UTF-8 connection.
The connected fixtures supply 101 line-drawing characters in a default,
check the 100th character of a question, and enter 256 characters in a
prompt. They compare the complete reply and retrieve the saved 255-character
value after reconnecting. The private cache format uses a wider length field
when a stored value exceeds 255 encoded bytes and reads both older versions.

## Connected variable prompt placement

The `x,y:` prefix places the prompt's top-left corner in the active ENV's
WORLD coordinates. Each supplied axis is decimal `0` through `65535`.
SyncTERM projects supplied axes into device pixels and aligns the frame to
the containing console cell. An omitted coordinate or a zero WORLD extent
centers that axis within the full drawing area. The frame moves inward at an
edge so its controls stay visible. The scene is presented before the modal
snapshot, so the dialog restores the preceding drawing when dismissed.
[PR #312](https://github.com/bbs-land/remote-imaging-protocol/pull/312)

Connected CP437 and UTF-8 fixtures check placement on all three agreed
canvases, with an active nondefault ENV, missing axes, edge placement at
`65535`, zero WORLD extent, and preservation of the preceding drawing.
They also check Enter, Escape, and recovery after an axis exceeds `65535`.

## Connected template byte limits

Template definitions, selected checkbox contributions, and each step of a
template chain use the same 4096-byte protocol budget. SyncTERM counts the
original codepage bytes before its internal UTF-8 expansion. On a UTF-8
connection the budget counts the actual UTF-8 wire bytes.

Connected CP437 and UTF-8 tests compare the entire response at the limit
for a stored slot, a two-step chain, and a pair of selected checkbox
contributions. The UTF-8 test includes a multibyte sequence that crosses the
wire boundary. Chain results enter the existing ordinary expansion passes.

## Connected conditional and named angle byte limits

Conditional left references, right literals, and returned comparison values
use the 255-byte protocol bound. The named angle fallback applies its own
255-byte bound before synthesizing a variable reference. For a normalized
codepage connection, each source byte occupies one unit in these bounds.
UTF-8 connections count the actual wire bytes.

Connected CP437 and UTF-8 tests compare an escaped literal at the limit,
reject an oversized literal, check the false result of an oversized provider
value, and evaluate a long reference in both host replies and graphics text.

Relational comparisons of non-ASCII codepage values still need to use their
original byte order. A connected CP437 probe compared `81` hex (`ü`) with
`82` hex (`é`) and took the greater branch because their UTF-8 byte order is
reversed.

## Connected RIP_DEFINE

Wire `1D` uses the current radix for its three flag digits and two reserved
digits. It accepts a 1–19 character ASCII identifier, an optional decimal
width, and a colon followed by a nonempty definition. A leading `?` starts
the question and the next `?` starts the default. Without a closing question
mark, the remainder is the question. The width uses the decimal prefix as a
WORD, with 60 as the fallback outside 1–60. The literal default is limited to
one byte fewer than the width, measured in original codepage bytes for CP437
input. A clipped UTF-8 value ends at a complete character.

Flag 1 saves the definition and updates its live record. Flag 2 requires a
nonempty response when the editor opens. Flag 4 requests a silent update,
which a new name allows. Lookup prefers a live record over a saved one. A
nonempty literal default takes precedence over an existing value, which is
copied up to the first 60 original bytes when used as the fallback.
Definitions use the same stores as inline variables and send no automatic
reply. An interactive command pauses further input until the editor completes.

The **Confirm future updates** checkbox starts with the effective record's
policy. An accepted check forces the editor on subsequent `1D` updates,
including flag 4. An accepted clear allows silent updates. A session-only
definition shadows the saved record for that connection. Canceling or an
editor failure preserves the value and policy in both stores. Accepting an
empty field with flag 2 clear saves an empty value. Version 2 of SyncTERM's
variable file stores the confirmation flag alongside the value. Version 1
records load with silent updates allowed. The connection flushes the saved
records to disk on orderly teardown. [PR #182](https://github.com/bbs-land/remote-imaging-protocol/pull/182)

The native fixtures cover both stores, literal payloads, byte limits,
recovery, cancellation and both file versions. Connected CP437 and UTF-8
fixtures verify keyboard acceptance, byte-limited input and queued queries.
They reconnect to verify persisted confirmation, cancellation and session
overrides through the live editor.

## Connected text-variable deletion

`$RESET(TV,name)$` removes one named definition. It checks the session store
first and the persistent store second. Removing a session definition exposes
any saved value with the same name. An absent name emits an empty result.
The built-in parser omits empty comma fields and validates the remaining
arity and 1–19 byte identifier before deletion.

For a protected record, ordinary and angle-expanded queries suspend at
the deletion. The confirmation defaults to **No**. The terminal resumes
the query after the choice and saves accepted persistent deletions through
the existing disconnect path. Cancelling the interpreter leaves the record
intact. [RIPtel reference](https://github.com/RealDeuce/remote-imaging-protocol/blob/c486b826e9a0c3d3e6cfa13902fcaf6abf51400a/version/3.0/ripscrip/5.1-text-variables.md#resettvname)

Connected CP437 and UTF-8 tests verify shadowing, both confirmation choices,
following ANSI input and deletion across reconnects. The native query test
covers invalid arity and identifiers, absent records and cancellation during
angle expansion.

## Connected FILEEXISTS

`$FILEEXISTS(filename)$` takes one parameter and expands to `1` for a present
file and `0` for a miss. A parsed call with the wrong parameter count or an
unusable filename tail stays literal and produces a local diagnostic. The
evaluator recovers from malformed syntax on the same connection.
The callback takes the eligible DOS filename tail, drops drive
and directory components, uppercases the basename, and applies the ICN, HIC
and MSK rules in order. Each rule replaces its first matching marker and
any following suffix. For example, `A.MSK.ICN` becomes `A.BMM`. Extensionless
names stay extensionless.

The RIPtel 3.1 DLL callback at RVA `0x28481` and its lookup at `0x3f80e`
were exercised with controlled filesystem calls. The original tried the BBS
directory before its ICONS directory and checked access mode zero. SyncTERM
uses the active BBS cache and the read-only Global RIP Directory. Its lookup
accepts regular files in those locations and skips directories, links and
ambiguous case matches. It does not open the matching file. The adopted
variable contract is in [PR #177](https://github.com/bbs-land/remote-imaging-protocol/pull/177).

Connected CP437 and UTF-8 fixtures verify exact reply bytes, the named cache
and global fallback, ordered alias rewriting, and literal recovery in both
replies and graphical filename expansion. A native fixture verifies that
the presence check opens no stream and reads no stream metadata.

## Connected RIP_READ_SCENE

Wire `1R` consumes eight reserved digits at the current base and expands the
filename through the graphical argument evaluator. Playback takes the longest
eligible trailing run and adds `.RIP` to an extensionless name. Lookup starts
in the active BBS RIP cache and falls back to the read-only Global RIP
Directory. A failed first match returns to the caller. Each file starts at a
fresh RIP line boundary and uses the live drawing and text state. Nested
returns preserve completed effects. The input pump bounds processing per poll
and closes scene files on return or cancellation.

The file reader converts CRLF to LF, skips NUL and treats Ctrl+Z as EOF.
Bare CR, LF and form feed delimit RIP commands and support normal backslash
continuation. EOF drops an unfinished RIP command. Ordinary text uses the
entry's encoding and receives a CR before each LF. Scene files use the same
RIP framing across extensions. When an article is active, RIP commands in
a `.TXT` scene run normally and its ordinary text flows into the article.
[PR #183](https://github.com/bbs-land/remote-imaging-protocol/pull/183)
Commands in a scene can send RIP, file-query and ANSI replies over the
connection. Each scene starts with fresh ANSI input syntax. At EOF, the
terminal discards the child's incomplete syntax and resumes the caller's
pending sequence. Completed rendition, cursor, drawing and text effects
carry across the return. [PR #176](https://github.com/bbs-land/remote-imaging-protocol/pull/176)

Connected CP437 and UTF-8 fixtures check exact child replies, nested resumption
on CR and pipe, pixel and cell results, filename expansion, and recovery from
missing files or a scene refused at the eight-file depth limit.
They also exercise nested incomplete CSI and OSC sequences and a RIP
identification query interrupted by playback. The native CTerm test
checks that input survives replacing the original window and discards an
unfinished child sixel. Scene callback fault tests cover failure to save
input and cleanup on cancellation.

`$>NAME$` uses the same reader from immediate queries, REFRESH and mouse
actions. It pauses the invoking evaluator while the child scene runs. The
parent resumes with its buffered reply and original field identity. Child
replies go to the connection before the parent sends its surviving response.
Connected tests also verify continued evaluation after a missing or refused
file. Native fault cases cover child allocation failures and cancellation
while a caller is suspended.

## Connected local playback rate

Wire `3e` reads two digits in the current base. `$BAUDEMUL$` reads the same
live rate and `$BAUDEMUL(rate)$` sets it from decimal in 0–2,147,483,647.
Zero runs at full speed. Rejected calls remain literal in the response.
ENV selection, COMPAT and ordinary scene reset preserve the rate.
SENV and RENV save and restore it alongside the ENV table and current index.
The setting applies to local playback. Live receive pacing has its own rate
and clock. [PR #178](https://github.com/bbs-land/remote-imaging-protocol/pull/178)

Each open file counts bytes independently and pauses before processing the
last byte of each group. The original table and two-stage millisecond
truncation give 99 ms per three bytes at 300 baud, 29 ms per seven at 2,400,
and 15 ms per fifteen at 9,600. Native fake-clock tests check these boundaries,
changing rate during playback, clock rollover, nested return, cancellation
and SOFT within a group. Connected CP437 and UTF-8 tests cover playback
pacing, rate queries across a scene reset, ENV selection and backup restore.

## Connected date and time queries

The connected RIPv3 terminal reads and converts the current local time when
a date or time reference executes. `DATETIME` uses the RIPtel 3.1 format
`MM/DD/YY HH:MM:SS` with 17 ASCII bytes. `TIMEZONE` uses the zone reported
for that local sample, with `NONE` when unavailable.
[PR #48](https://github.com/bbs-land/remote-imaging-protocol/pull/48)

Connected CP437 and UTF-8 tests check a full reply with two timestamps
separated by `D(120)` in the same query, the local timezone, and the next
reply after an invalid `DATETIME` argument.

## Connected engine identity and keyboard options

`RIPVER` expands to the same 14 ASCII bytes as connected autosense selectors
0 and default. Selector 3 appends one CR. Selectors 1 and 2 disable and
enable RIP framing immediately, preserving buffered RIP commands. While
disabled, the stream recognizes only the literal four bytes `ESC[2!`.
It passes all other bytes to the terminal, including version queries,
RIP introducers, and padded or multi-parameter forms of selector 2. While
enabled, the RIPv3 ANSI extension uses the first ANSI parameter with 16-bit
wrap, including on a split sequence. Private and unused selectors send no
reply. A pending RIP command keeps its ESC bytes, and a
pending ANSI sequence survives a SOH command or a local scene. The inactive
text-window discard rule applies to enabled autosense on the ordinary text path.
[PR #34](https://github.com/bbs-land/remote-imaging-protocol/pull/34)

`DWAYON`, `DWAYOFF` and `OPTION(DOORWAY)` share the active ANSI
interpreter's Doorway state with `ESC[=255h/l`. Connected tests switch
text windows with Doorway enabled and verify the arrow key's two-byte
scancode reply and its normal ANSI sequence. `OPTION(HOTKEY)` uses the
same button gate as `HKEYON` and `HKEYOFF`.

`OPTION(LIST)` returns `DOORWAY,HOTKEY,TAB,STATBAR` for the connected client.
The portable profile lists supported options in RIPtel's order, including
options currently disabled.

`OPTION(LIST, QUERY)` preserves the literal reference and reports a
syntax diagnostic. `IFS` reports Doorway under emulations and English
under languages. [PR #198](https://github.com/bbs-land/remote-imaging-protocol/pull/198)

## Connected Tab navigation

`TABON`, `TABOFF` and `OPTION(TAB)` share a single enabled flag, on at
connection start. Turning the option off clears any focus. Tab selects
the first field or advances in creation order. Shift+Tab also starts at
the first field. Once a field has focus, both directions wrap through
every field. Enter
activates the focused field through the keyboard action path, ahead of
CR hotkeys and independently of the hotkey option. Escape clears focus
and consumes the key. The RIPtel event and traversal routines are at
RVAs `0x04fb6` and `0x45056`.

The focus indicator is a clipped one-pixel inverted outline four device
pixels outside the field. It shares the pointer feedback mechanism and
preserves palette indices and both blink planes, including while a
pointer press is displayed. Successful field additions and removals,
applying MOUSE restores, keyboard focus loss and input lock clear focus.
An ordinary pointer activation, rejected mutation or no-op deletion
preserves it. Connected CP437 and UTF-8 cases check simple fields,
button activation, held-press cancellation, focus lifetime and drawing
through an active outline. [PR #198](https://github.com/bbs-land/remote-imaging-protocol/pull/198)

## Connected selective mouse-field removal

`MKILL` takes zero arguments to remove all fields, or four decimal WORLD
coordinates and an optional selector. `IN` is the default and removes
fully contained fields. `OUT` removes fields with no positive-area
intersection. Both apply the half-open predicate used by wire `1k` to
an absolute device rectangle projected through the current ENV. Both field
types participate. A crossing field survives either call. A converted
empty selection and a rejected call preserve focus. Actual removal clears
Tab focus and cancels a held gesture only if its field is removed. The
backing raster and survivor order are preserved. Connected CP437 and
UTF-8 cases check traversal, both selectors, invalid input, reversed
endpoints and a WORLD-to-device scale change.
[PR #204](https://github.com/bbs-land/remote-imaging-protocol/pull/204)

## Connected status-bar option

`SBARON`, `SBAROFF`, `STATBAR` and `OPTION(STATBAR)` share one
session setting, enabled at connection start. The queries return
`YES`/`NO` and `1`/`0` respectively. Sets take effect within the
same expression. SyncTERM composites its status row over the output.
The row occupies no ANSI or RIP canvas space and SCREEN backups use
the underlying pixels. The connection's NoStatus preference suppresses
the indicator while the protocol setting is still available. Native and
connected tests cover initial geometry, the active ANSI window, drawing
under the overlay and hiding the overlay after a SCREEN restore.
[PR #202](https://github.com/bbs-land/remote-imaging-protocol/pull/202)

## Connected classic graphics font alignment

`Y` accepts one bit per alignment group, the optional `0x80` shadow bit and
the higher bits that fit the two-digit field. It stores left/top defaults for
horizontal font zero and right/top defaults for vertical font zero when those
groups are omitted. CHR defaults resolve to left/top in both directions.
Conflicting or out-of-range operands preserve the current font selection and
the rest of the style. Shadow contributes the background drawing color one
device pixel down and right of the ordinary text. Button alignment and shadow
come from the button style. [PR #188](https://github.com/bbs-land/remote-imaging-protocol/pull/188)

Connected CP437 and UTF-8 tests exercise `09`, `1T`, `3T`, the signature's
projected anchor at (488,444), and retention after both kinds of conflict.
The native fixtures cover both radices, protection, rotated alignment and
the complete encoded flag range.

## Connected DEFAULT EX graphics text

Ordinary `T` and `@` select the expanded DEFAULT EX face when the active
drawing STYLE has classic font zero. They resolve the style at draw time,
including the initial style, SOFT and HARD resets, a new `2Y` slot and styles
loaded from backup. The nominal point size comes from the classic size
table. The device canvas picks the spacing row, and the current WORLD
determines X and Y DPI. Classic alignment uses the logical run length and
the perpendicular reference line. [PR #189](https://github.com/bbs-land/remote-imaging-protocol/pull/189)

The STYLE remains classic. The `T` and `@` cursor stores retain their
separate calculations, including `@`'s read of the prior cached outline
width. The portable TEXT_METRIC query and ANSI text windows use their cell
metrics. Native layout vectors check the signature's 126-pixel advance,
vertical placement at unequal DPI and the larger-size example with `1T`
for left/middle. [PR #196](https://github.com/bbs-land/remote-imaging-protocol/pull/196)

Connected CP437 and UTF-8 tests check the signature's placement and shadow,
default-style drawing across reset and restore, ordinary text cursor
replies and classic TEXT_METRIC.

## Connected DEFAULT EX button labels

`1U` measures and paints classic font-zero labels with the same DEFAULT EX
font and spacing selected from the captured STYLE and creation WORLD. The
label is upright. The original inner face and the button style supply its
placement, descender allowance and shadow. A full redraw expands the current
label under the captured metrics. [PR #194](https://github.com/bbs-land/remote-imaging-protocol/pull/194)

The first case-insensitive hotkey match uses its measured run position for
highlight and underline. The underline uses the glyph's unspaced width at
baseline plus three device pixels. Native and connected tests exercise the
centered `ACC.RIP` label, first-match decoration, WORLD side offsets,
descender fit and activation redraw after a STYLE and WORLD change. Live
underline spans verify label anchors across all five orientations at 2:1 X
and 1:1 Y scaling, including the chisel insets, LEFT precedence over RIGHT
and the side orientations' fixed margins.

## Connected prewrapped column text

`1T` projects its normalized corners to device coordinates and assigns the
selected global column slot to an article. `1t` draws one literal prewrapped
line horizontally with the live classic or outline font, drawing color and
write mode. An inactive viewport or protected port skips placement and
preserves the article cursor. The column supplies the absolute device anchor
and the viewport clips the ink. A line too tall for its current slot moves
once to the next slot of the selected article. Each painted line advances
using its current font and can leave the cursor at the next slot's first
line position. A blank at the start of a continuation column advances only
when the previous column overlaps it and begins above it. Pending raw prose
stays queued for the article's normal flush. Overflow capture receives only
ordinary article prose.

The numeric justification digit uses the active radix. Values above 1 skip
placement. The original routine at RVA `0x03c00a` trims trailing whitespace,
supplies a space for an empty result and then removes backslashes in a
forward pass that retains the second of two adjacent backslashes. Mode 1
keeps a single word or a space-indented line left-aligned. Otherwise it
distributes signed padding across the existing space-separated runs, so a
line wider than the column can compress its gaps. Search highlighting
compares the complete painted run, including any spaces.

Classic font zero uses upright DEFAULT EX, including with the implicit
drawing style. Both column paths measure each byte and space using the
live WORLD, point size and resolution-dependent spacing. At 1024×768 and
equal WORLD, size one uses a seven-pixel step, baseline offset eight and
descent two. The second line at Y=110 fits a column ending at Y=120.
[PR #195](https://github.com/bbs-land/remote-imaging-protocol/pull/195)

For prewrapped CHR text,
`H` is the cap-to-descender span scaled by the size ratio and truncated in
WORLD units. The baseline, first-line adjustment, bottom fit and line step
project `H`, `H − scaled cap`, `H − scaled descender` and `H + 1` separately.
Each newly selected column starts above its nominal top by the first-line adjustment
and a font change retains its recorded ordinate. The stroke reference uses
the native device-to-WORLD round trip. At unequal WORLD and device scales,
horizontal justification uses device widths throughout.

The upright outline path rounds the RFF cap, ascender and descender
alignments at the live Y DPI.
The cap alignment sets the baseline relative to the column top. Bottom fit is
the cap alignment plus descent and one. Line advance uses the separate
ascender alignment plus descent and the face's leading from style byte
`+0x05`. The original descriptor setup at `0x051490` and leading calculation
at `0x051ffa` feed the line advance routine at `0x03fc70`. The draw handoff
at `0x03ae10` supplies upright orientations even when the style is rotated.

With Dixon at 22 points and 72 DPI, the original alignment calculation gives
a 16-pixel baseline offset, a minimum fit of 22 pixels, and a 55-pixel line
advance. The connected fixture checks the baseline against an explicitly
positioned drawing command, then switches to DEFAULT EX and checks the next
line at the expected advance. These checks cover column placement. The
portable outline renderer supplies the glyph rasterization.

`1E` and `#` end the block for a nonzero article. The legacy article zero
still accepts prewrapped lines after either command. Drawing resets remove
the column definitions.

Connected CP437 and UTF-8 cases compare both pixel planes with original
MicroANSI glyph masks and stroke endpoints from LITT.CHR. They cover literal
variable syntax, adjacent and trailing backslashes, ignored modes, invalid
input recovery, an inactive viewport, both signs of padding, mixed raw and
prewrapped input, column transitions and clipping. The CHR checks cover exact
bottom fit, font changes at a continuation, identity and half-scale WORLD
geometry. The Dixon cases check placement and preservation of the graphics
cursor.
[PR #180](https://github.com/bbs-land/remote-imaging-protocol/pull/180)

## Connected raw article flow and search highlighting

With a nonzero article active, raw text is accumulated as words and wrapped
using the live font metrics. A single line ending acts as a word separator.
Blank lines end a paragraph and leave space before the next one. CRLF counts
as one line ending. The renderer visits the article's global slots in numeric
order. An overwide word stays on one line and clips to its column.

For classic font zero a pending glyph or separator wraps when the measured
width reaches the inclusive column width. A separator contributes two
spaces after `.`, `!`, `?` or `:` and one otherwise. Live tests distinguish
the exact-width wrap from a one-pixel-wider fit and check the first line is
painted before the next word ends. [PR #195](https://github.com/bbs-land/remote-imaging-protocol/pull/195)

`1e` defines a column at current Base Math and coordinate width. Its optional
search list uses graphical variable expansion and matches complete words
caselessly. Each match changes the word's foreground to the requested palette
index. `1T` retains the slot's search list. Changing articles flushes pending
prose. Redefining the active article drops
its pending prose and rewinds to the first column. `1E` and `#` flush pending
text and return subsequent ordinary bytes to ANSI.

With an article active, `.TXT` files opened by `1R` and `$>` retain normal
scene framing. Connected CP437 and UTF-8 tests check that embedded color
commands execute and only ordinary text renders as article glyphs. They also
exercise wrapping, original glyph masks and colors in both planes, paragraph
breaks, redefinition, malformed search input and cache lookup.

An extended column can keep eight search words of up to sixteen bytes each.
A ninth word produces the CTerm warning `Too many search words (8 max)` and
the column uses the first eight. The native session test checks the diagnostic
and a subsequent reply. Connected CP437 and UTF-8 captures check the sixteenth
byte, the eighth match and the ninth word's ordinary ink. They also verify that
invalid replacements and definitions on a protected port leave the current
column selected, and that highlight operands are ignored with highlighting off.

## Connected article selection

`1A` takes a two-digit article number and four reserved digits in the current
Base Math. It accepts article numbers 0 through 35 and activates the selected
article if at least one column belongs to it. Switching articles flushes the previous
article's pending prose and preserves both drawing positions and open overflow
streams. Selecting the same article discards pending prose and preserves the
drawing position. Defining a column rewinds its destination article and closes
that article's overflow streams.

The RIPtel 3.1 driver verified by the pinned column probe has the `2,4`
dispatch widths in slot 86. The original selector at RVA `0x00dc58` reads the
first decoded field and ignores the second. The state helper at `0x03c399`
scans column ownership and clears the pending buffers. A focused probe of
those routines and the radix predicate verified both radices, the article
range, cursor preservation, open-file ownership, and article-zero scene end.
The upstream wire-description gap is tracked in [issue #2](https://github.com/bbs-land/remote-imaging-protocol/issues/2).

Connected CP437 and UTF-8 tests switch between two articles while rendering,
check the original glyph masks at both resumed positions, and re-read the
complete source of each article after switching away and back. They also cover
a truncated command, malformed reserved digits, and selection of an article
without columns.

Further connected vectors reassign a live column and verify that the old
article uses its next owned column. They check both articles' page positions,
the old article's forward-page limit and the pixels already drawn. Redefining
an active column closes the complete source and remainder before accepting
new prose. Replay verifies each saved stream and the resumed text starts at
the redefined column's top.

## Connected article pagination

When the last `1e` definition for an article enables overflow, its first
page-zero feed saves the complete source. Once the last column fills, the
renderer saves the remainder starting at the first undisplayed word. Each
replay can produce one further page. Replaying an earlier page that overflows
can reduce the known forward limit.

`$OVERFLOW$` reports page numbers and opaque `.OVR` names. Both `1R` and `$>`
can replay saved pages through the active article. The session owns the
underlying files in the connected BBS's RIP cache. Saved text uses the
engine's encoding so replay does not decode extended characters twice.
SyncTERM releases the saved files on disconnect.

A NEXT or PREV at the boundary stops the current evaluation, including its
pending reply and any following scene. SETVERBOSE uses the connection's
notification policy. A per-article reset clears that article's paging state
and retains the layout. The drawing reset removes the layout and disables
overflow while keeping the page counters and source-capture flags. HARD and
`$RESET(OVERFLOW)$` clear both layout and paging state.

Connected CP437 and UTF-8 fixtures click a pager field, check the rendered
pages in both pixel planes, and exercise reflow, boundaries, reset scopes and
cache cleanup. The native session test checks both notification messages and
signed-word page numbers.

## Connected physical screen clear

`$CLS$` fills the physical canvas with literal RGB black and expands to
empty text. It uses the RIPtel callback at RVA `0x24737`, which delegates
to the same physical screen fill as HARD reset. The macro leaves palette
entries, port and viewport state, offscreen pixels, text cursor and
rendition, mouse fields and screen saves in place.
[PR #203](https://github.com/bbs-land/remote-imaging-protocol/pull/203)

Connected CP437 and UTF-8 fixtures distinguish black from a red
palette entry zero. They clear both blink planes with a protected
inactive offscreen port selected, verify the offscreen pixel and
resident button, and restore the saved screen. They also exercise
nonfatal recovery after an extra argument.

## Connected block-mode asset storage

Level 9 ESC and `$XFER$` use the connection's existing transfer worker.
The wire command must end at CR with a `<>` terminator. It reads the
numeric fields in the active ENV radix. A handoff transfers ownership of
the optional framing LF and pending binary bytes to the transfer worker,
then returns later input to the terminal. The macro decodes both directions
and all documented keywords. The common request gate requires a name for
receive codes 0–5, so the YMODEM macro's empty tail rejects even when
the macro was given a filename. Refused operations recover inside RIP3.

Receive types 1, 2, 4 and 6 store assets in the connected BBS's active RIP
directory. This uses the same case-insensitive regular-file lookup as
RIP3 asset writes. The shared RIP directory is read-only. Uploads use
the transfer confirmation and read files only from the active BBS cache.
The worker still supports its existing X/Y/ZMODEM protocols. Receive codes
7 and 8 select the same ZMODEM receiver, which uses the peer's filenames.
The receiver opens the final filename in the active BBS cache at the start
of the transfer. A failed receive removes the file it opened for writing.
ZMODEM can resume an existing file after verifying its prefix CRC. A CRC
mismatch restarts from byte zero. Cancellation during the CRC exchange
preserves the existing file because the receiver has only read it.
Code 8 upload and code 10 requests decline before taking the connection.

`9U` accepts types 0 and 1 and leaves ordinary input routing active.
The type can be shortened when the four-digit reserve is omitted.
If supplied, the reserve is checked in active Base Math and discarded.

The CP437 and UTF-8 fixtures exercise XMODEM and YMODEM files and both
ZMODEM receive handshakes. They check the cache after an interrupted download
and resume from a separately supplied prefix. They also check a mismatched
prefix, cancellation during prefix verification, split CRLF handoff, upload
approval and refusal, and recovery after malformed requests. The native macro
fixture checks both directions across the documented keyword matrix.
[PR #216](https://github.com/bbs-land/remote-imaging-protocol/pull/216)

## Connected block-mode scene and image playback

Receive type 0 plays the completed file as a local RIP3 scene. Types 3
and 5 recognize JPEGs by their JFIF header and display them with the
current port's image style. Type 5 plays a `.RIP` file when the header
check leaves it unclassified. The transfer worker reports file
completion, and the session presents the assets after binary transport
ownership returns. The original client's receive handler at RVA
`0x203e0` invokes transfer before traversing its received file list
at `0x2051b`.

Playback opens the file in the cache directory selected for the
transfer. A scene changing HOSTDIR affects later lookups but preserves
the source directory of the remaining received files. A suspended
`$XFER$` expression resumes after playback, and ordinary input follows
the queued files. Failed file transfers do not enter either renderer.

Received JPEG presentation uses the viewport when the style holds the
internal zero-area inhibit value. Image-style DELETE retains the file.
The worker writes to its existing cache destination. Failure closes and
removes that file before RIP command processing resumes. Completed files
from earlier in the batch remain eligible for their type-specific action.
[PR #216](https://github.com/bbs-land/remote-imaging-protocol/pull/216)

Connected CP437 and UTF-8 fixtures cover a scene before the caller's
`TEXTXY` reply, JPEG colors and file retention, mixed batch order,
directory changes within the batch, and a cancelled scene. The native
image fixture checks the received-image zero-area fallback and inactive
viewports.

## Connected wire JPEG filename expansion

Wire `1p` consumes four reserved digits in the active Base Math. The
original handler at RVA `0xc2c6` uses the following filename and calls
the expansion worker with preprocessing enabled, flags `0x83` and a
1,024-byte limit. SyncTERM applies that limit to the working filename,
runs angle preprocessing and one ordinary expansion pass, and resolves
the resulting name through the existing RIP resource lookup. The
presenter uses the active port and image style after expansion.

`INUSE(TV,name)` now checks the session and persistent variable stores
and the predefined-variable registry. The original callback at RVA
`0x13037` checks both stored and registered names and returns `1` for
an existing name or `0` for a missing one. The query checks presence without
expanding the value or opening a prompt.

Connected CP437 and UTF-8 cases exercise the slideshow initializer,
the already-defined branch, a quoted dollar in a real cache filename,
an invalid numeric field and an inactive viewport. They check the
independently authored JPEG colors and verify that eligible variable
effects occur before presentation. The native expansion fixture
checks the filename limit and proves that inserted text stays
unexpanded for the remainder of the ordinary pass.

## Connected transfer capability discovery

`$IFS(_PROTOCOLS)$` and `$IFS(LIST,_PROTOCOLS)$` use the block-transfer
worker's supported protocol numbers. An eligible connection with a BBS
cache advertises `XMODEM,XMODEM1K,XMODEM1KG,XMODEMCRC,YMODEM,YMODEMG,ZMODEM`
in sorted order. The category is absent in safe mode, for MQTT, and when the
transfer bridge fails to start. Queries for unavailable protocols return
zero. ZMODEM crash recovery is unavailable for RIP cache transfers.
[Issue #205](https://github.com/bbs-land/remote-imaging-protocol/issues/205)

The connected CP437 and UTF-8 fixtures query the list and individual
features, exercise X/YMODEM on the same worker, and check that a refused
transfer leaves the session available in safe mode and after a bridge startup
failure.

## Connected mouse coordinate and button queries

`$X$` and `$Y$` return one axis from the same captured pointer coordinates
as `$XY$`. `$XYM$` adds a colon and the three button digits returned by
`$M$` in left, middle, right order. The current WORLD dimensions scale the
captured DEVICE point with integer truncation. Coordinates are signed
decimal with a minimum width of four, independent of Base Math. In a
text-window query context, an omitted domain uses two-digit minimum cell
coordinates clamped to that window. Explicit WORLD or DEVICE overrides
that default. The original callbacks at RVAs `0x346d1`, `0x34b65`,
`0x34d2d` and `0x34eac` establish the widths, conversion and button order.

Button status starts at `000` and clears on focus loss. Position queries
use the most recent session capture, so an initial query before any pointer
event has no position to report. Connected CP437 and UTF-8 fixtures check
scaled and direct coordinates, independent button changes, field
activation with the middle button still held and recovery after invalid
arguments. The native formatter test checks the text-cell context.

## Connected ISPALETTE

`$ISPALETTE$` returns `1` on indexed and direct-RGB drawing modes. Connected
CP437 and UTF-8 queries cover both modes, empty parentheses and recovery
after an invalid argument. [PR #217](https://github.com/bbs-land/remote-imaging-protocol/pull/217)

## Connected aggregate backup and protection queries

`ISPROT(object,ALL)` requires all live entries 1 through 35 to be defined
and protected. `ANY` requires at least one defined, protected entry. Both
return digits `0` or `1`. A direct query of an undefined entry still
returns `-1`.

The portable `INUSE` and `ISPROT` slot aggregates scan S0 through S9.
An undefined slot makes either ALLSLOTS query false and contributes
nothing to ANYSLOTS. `INUSE(object,BACKUP)` returns `1` for a populated
base, nonempty stack, or populated numbered slot. The original query
branches at RVAs `0x13037` and `0x2db24` scan S0 through S7.
[PR #218](https://github.com/bbs-land/remote-imaging-protocol/pull/218)

Connected CP437 and UTF-8 cases check undefined and fully protected live
tables, independent base and stack presence, a populated S8 with no
other slots, and how S9 affects ALLSLOTS when empty or unprotected.

## Connected legacy extensions for wire bitmap loads

`1I` and `1b` translate `.ICN` to `.BMP`, `.HIC` to `.BMH`, and
`.MSK` to `.BMM` before resource lookup. The suffix match is
case-insensitive. The loader uses the usual cache and shared-directory
lookup for the translated name. A missing translated bitmap triggers
the command's missing-resource behavior.
[PR #49](https://github.com/bbs-land/remote-imaging-protocol/pull/49)

Connected cases in CP437 and UTF-8 give the legacy and translated
names different bitmap colors and check both wire commands. A second
case supplies only the legacy name and checks the missing-bitmap result
and subsequent query. [PR #219](https://github.com/bbs-land/remote-imaging-protocol/pull/219)

## Connected post-transfer legacy icon conversion

Completed RIPv3 block downloads of ICN, HIC and MSK use the existing
completed-file queue after transport releases the connection. The
converter writes a 4-bit BMP with the fixed sixteen-color EGA palette,
preserves the source indexes, and uses the `.BMP` extension for all three
source types. It works in the BBS cache directory captured at transfer
start. Receive type zero keeps its scene playback behavior. Image-capable
batches recognize a JFIF header even when the filename ends in a legacy
icon suffix. [PR #49](https://github.com/bbs-land/remote-imaging-protocol/pull/49)

An existing longer BMP keeps the bytes beyond the new embedded BMP length.
SyncTERM stages the replacement atomically and deletes the source after a
successful publish. Failed conversions retain both the source and any
previous destination. A completed icon can still convert during cleanup
when the peer drops the connection. Converted files use filesystem write
timestamps.

The CP437 and UTF-8 TCP fixtures exercise XMODEM and YMODEM, compare the
converted header, palette and pixels to independently packed bytes, and
load the icon through its wire alias immediately after transfer. They also
check host-directory changes within a batch, conversion failures, and
recovery of a completed icon after disconnect.

## Connected client character set and language queries

`$CDCS$` reports `USASCII`. `$LANG$` and `$LANG(THREECHAR)$` report
`eng`, `$LANG(TWOCHAR)$` reports `en`, and `$LANG(VERBOSE)$` reports
`English`. These are fixed RIPtel replies from DLL RVAs `0x2bb73`
and `0x2be34`. The CP437 and UTF-8 TCP fixtures exercise each result
and rejection recovery. The graphical tests exercise the same providers
in ordinary and angle expansion and conditional operands.

`$CHARSET$` resolves the selected ENV's legacy charset metadata using its
`$DCS$` override and the shared `$SDCS$` fallback. ENV copies and backups
carry the override. The fallback follows its own lifetime across ENV
restore and both RIP reset modes. Selective charset resets and the accepted
HEADER type-9 path update the same metadata. Protected records follow the
documented rules for setting and clearing the override.
[PR #221](https://github.com/bbs-land/remote-imaging-protocol/pull/221)

The connected CP437 and UTF-8 fixtures check reply bytes, rejection
recovery, a setter inside graphics text, copy and restore, protected
overrides, soft and hard resets, and the same ANSI glyphs before and after
changing the fallback to KANJI. The native session test checks the two
HEADER framing forms.

## Connected ANSI Backspace

CTerm handles received BS and encodes the ordinary Backspace key in RIP text
windows. RIPtel's `$BSMODE$` and `$BSXMIT$` client settings are outside
SyncTERM's RIP scope. Both references expand to empty text in graphics strings
and host replies. The connected CP437 and UTF-8 tests check that BS preserves
the previously drawn glyph and its colors, stops at the left edge, and that
DEC Backarrow Key Mode determines the wire byte. Old dialing entries may
still contain the three obsolete RIP keyboard settings.

## Connected mouse presence

`$MSTAT$` reads mouse presence when the query executes. Windows GDI uses
the same `GetSystemMetrics(SM_MOUSEPRESENT)` call as the original DLL at
RVA `0x34970`. Wayland uses its seat's current pointer capability after
the pointer listener is attached. The control backend supplies a virtual
mouse and the headless backend has no mouse. The result is independent
of focus, pointer visibility, position and held buttons.

SDL, X11, Quartz and libretro report `YES` based on their mouse-equivalent
event paths. The SDL fixture queries presence before sending input events.
The Wayland and bitmap-console fixtures cover reported absence and virtual input.
[PR #222](https://github.com/bbs-land/remote-imaging-protocol/pull/222)

## Connected PolyMarker

`|;` decodes the center and full extents at the current coordinate
width, and the marker number, rotation and flags as two-digit fields.
The 35 stored contours contain 462 points from the RIPtel 3.1 PC Micro DLL
table at RVA `0x7ca48`. Marker zero uses the shared ellipse sampler.
The renderer projects both axes before rotating the contour and clips to
the active viewport.

Flags 0 and 2 stroke the contour, 1 fills and strokes it, and 3 fills it.
Those flags select the pen independently of `N`. Both contributions use
current W. A transparent-gap pen draws over the filled result. With an
opaque-gap pen the covered stroke selects the source before W applies,
including Back Color in opaque line gaps.
[PR #223](https://github.com/bbs-land/remote-imaging-protocol/pull/223)

Native tests check all 36 contour counts and selected projected vertices.
The command fixtures exercise all three reference canvases. Connected CP437
and UTF-8 cases check all presentation flags, unequal WORLD scaling,
rotation, split input, recovery after invalid operands and XOR overlap.
Native composition samples check COPY and XOR with transparent and opaque
gaps under both N values.

## Connected affine ellipses

The five original level-zero affine commands use a center and two
conjugate-radius endpoints. Comma strokes an arc, period strokes a whole
ellipse, colon closes an arc through the center, backtick closes it
directly, and opening brace fills a whole ellipse. Colon and backtick
select fill with a nonzero final digit. Coordinates use the active XY
width and are projected through WORLD first. Comma, period and brace
allow leading zeroes to be omitted from the final Y. PolyMarker (`;`)
allows the same shortening for its final flags.

The projected affine contour is already in shared-screen coordinates on
screen ports and bitmap coordinates on offscreen ports. The selected
viewport clips the contour at that position, including on positioned
screen ports with their own origins.

The contour reproduces RIPtel's five-degree sampling, axis order, integer
ray intersections and closure or missed-ray rules. Filled contours use
the current fill, with the patterned COPY border selected by `N`.
[PR #224](https://github.com/bbs-land/remote-imaging-protocol/pull/224)

Native tests compare point counts, closure and ordered coordinate hashes
against 52 RIPtel vectors captured by RIPlib's x86 geometry probe.
Connected CP437 and UTF-8 tests exercise each opcode, nondefault WORLD and
coordinate width, shortened fields, fill selectors, clipping on a positioned
port, and malformed-command recovery.

## Connected BOUNDED_TEXT outline fitting

Level 0 `"` decodes both corners and the reserved field before running the
ordinary graphics-text expansion. An exact raw `$TEXTDATA$` reads the
retained metric bytes. Empty input and inactive viewports skip the draw.
The command rejects a nonempty classic-font run inside the RIP parser.

The outline renderer projects both corners through WORLD, normalizes the
box and fits one upright run. The metric search uses the actual face,
spacing rule and raw shadow-distance allowance. The temporary fit is
anchored at the box's left and bottom, with the normal viewport translation
and clipping. It uses the current drawing colors, effects and write mode.
The fit leaves the graphics cursor, selected port and style in place.

Only the final fit publishes the shared outline metric snapshot, including
when the entire run clips. Native vectors cover the size and spacing
search, bbox spacing and the shadow fit allowance. A separate native
rendering case checks XOR and shadow ink below the box. Live CP437 and
UTF-8 fixtures cover reversed WORLD corners, viewport translation,
retained text, malformed input, clipped publication and cursor preservation.
[PR #225](https://github.com/bbs-land/remote-imaging-protocol/pull/225)

## Connected WRITE_ICON export modes

`1W` writes inside the active BBS cache. A basename without an extension
gets `.BMP`. The suffix aliases are `.ICN` to `.BMP`, `.HIC` to `.BMH`,
and `.MSK` to `.BMM`. SyncTERM preserves basename spelling and matches
the final suffix case-insensitively.

For an offscreen clipboard, flag bit 1 selects the full backing bitmap at
device size. With that bit clear, SyncTERM scales the stored viewport by
`640 / device_width` and `350 / device_height`, independently of WORLD.
It uses centered nearest-neighbor sampling after truncating the output
dimensions. An extent that truncates to zero produces no file. An onscreen
clipboard exports the stored viewport at device size with either setting.
Absent or undefined clipboard assignments produce no file.

Connected CP437 and UTF-8 cases compare a 7×7 capture with its 7×5 export,
check all three suffix translations and the default suffix, and reject a
path outside the BBS cache. Native tests check write failures and both
clipboard source types. [PR #226](https://github.com/bbs-land/remote-imaging-protocol/pull/226)

## Connected temporary resource lifetime

The low bit of `1W` registers a successful export for session cleanup.
The low bit of the first reserved word of level 9 ESC registers each
successfully received file, including files that complete before a batch
is interrupted. A converted legacy icon registers the received name.
The separately named BMP follows the ordinary conversion rules.

Registrations hold the resolved writable cache directory and name. They
survive drawing resets, local playback, directory selection and later
writes to the same cache location. Failed exports and incomplete downloads
leave the registry alone. Transfers use the ordinary cache destination,
including ZMODEM resume from an existing partial file.

Disconnect and interpreter destruction consume the list through the same
confined cache removal used by FILEDEL. Connected CP437 and UTF-8 tests
check both flags, local playback, reset and directory changes, a later
replacement, cancellation, and cleanup after a peer closes mid-batch.
Same-named files in the shared directory and another HOSTDIR survive.
[PR #226](https://github.com/bbs-land/remote-imaging-protocol/pull/226)

## Screen-backed bitmap exports

`2W` and screen-backed `1W` read the requested rectangle through the
console's region capture. One snapshot combines live ANSI pixels and
RIPv3 graphics, including a pixel drawn earlier on the export command's
line. The indexed BMP keeps RIPv3 palette indices and matches native RGB
pixels against the current RIP palette. A crop extending outside physical
storage still declines and leaves an existing file in place.

Connected CP437 and UTF-8 tests check live ANSI and RIP pixels in the same
BMP and validate the stored viewport, zero-ending remainder and independent
right and bottom clipping at a changed WORLD scale. They also read the
entire backing bitmap of a protected, inactive offscreen port and verify
output preservation after invalid requests.

## Connected outline font name expansion

Wire `y` validates its UltraNum fields and current STYLE protection
before evaluating the typeface name. The baseline conversion uses WORLD at
that point. The existing graphical evaluator runs angle preprocessing and
one ordinary pass with a 4,095-byte working limit. RIPtel's handler passes
that limit and flags `0x83` at RVA `0x1af2b`. SyncTERM stores up to 39
bytes of the result in the selected STYLE. An empty result still selects
outline mode and defers face lookup until drawing.

Live CP437 and UTF-8 tests draw Dixon selected from a variable, a template
and a resumed prompt after selecting a different face. They check the
glyph mask and the cached advance, a WORLD change during name expansion,
the working limit and protection against evaluating rejected commands.
[PR #29](https://github.com/bbs-land/remote-imaging-protocol/pull/29)

## Shortened cursor, scroll and mouse fields

At XY width two, connected `g` accepts a one-digit Y after its two-digit X.
Both fields use current Base Math and the active XY width. `1G` accepts a destination
line shortened to one digit and retains the mode and reserved digits before
it. `1k` accepts one through four flag digits after the full-width selector.
Each of the three commands requires at least one digit in its final field.

CP437 and UTF-8 sessions check cursor movement with ANSI origin mode and
both margin axes set, the pixels of a scroll using three-digit XY and base
64, and field deletion with one digit of flags. Malformed requests preserve
the live session. The native parser tests cover lowercase base-64 digits,
an all-zero Y, and a shortened field split across input calls.

## Mouse-field clear and zoom

An inside release or focused Enter on a `1M` field runs its host action in
the existing window. Any nonzero clear digit in the current Base Math
requests the same drawing reset as `*`. A successful action runs that
reset after leaving FIELDID scope, including a purely local action.
The reset clears the display, restores full-screen text and removes the old
mouse fields. A malformed action or cancelled gesture leaves the scene in
place. The committed action owns the request across delays, local playback
and replacement of its source field.

RIPtel's simple-field constructor stores the flag at RVA `0x0d1c1`. The
inside-release handler calls `0x2c297`, which runs the host program before
invoking the drawing reset at `0x2c3ee`. The `1U` button reset continues to
follow its documented reset-before-host rule. CP437 and UTF-8 live tests
check the old window and FIELDID in a delayed reply, the cleared pixels
and text cursor afterward, and recovery after a malformed action. They also
cover nonzero digits in both radices, a same-ID replacement installed by
local playback, and a successful local-only action triggered with Enter.
[PR #228](https://github.com/bbs-land/remote-imaging-protocol/pull/228)

## Clipboard paste source and invert mode

`1P` reads the stored clipboard viewport even when that viewport is
deactivated. An undefined source or an inactive destination leaves the
pixels, selection and remembered copy pair intact. The optional reserved
digit is decoded in the current Base Math and has no effect. RIPtel's wire
handler at RVA `0x0d32f` checks the destination's activation, and its
clipboard helper at `0x02a00` reads the defined source's stored rectangle.
The portable receiver ignores the reserved digit after validating it.
[PR #230](https://github.com/bbs-land/remote-imaging-protocol/pull/230)

Mode `04` complements the source pixel's eight index bits or all 24 RGB
bits. Connected CP437 and UTF-8 tests capture an ANSI pixel of `#112233`
and paste it as `#eeddcc`. They also paste the four interior samples from
the reference's inactive viewport example, then use `PCB` to read back the
pair after a skipped paste. Native tests check the undefined clipboard
slot, source inversion in both surface copy paths and the indexed mode
vectors.

Modes `01`, `02` and `03` compose all 24 bits when both pixels are direct
RGB. For a screen destination, `1P` reads the live console region so a
more recent ANSI write supplies the destination color. It applies the
operation separately to each blink phase and updates the region through
the existing console hooks. Native tests verify the full-width results.
Connected CP437 and UTF-8 tests check all three modes against a direct RGB
ANSI background and XOR against both colors of a blinking ANSI glyph.

For mixed operands, `1P` resolves the index through the drawing palette
published at paste time and stores a direct RGB result. When both operands
are indexed, SyncTERM combines the indices in its 256-color logical domain
and stores the resulting index. The ENV color mode controls later wire
decoding and leaves captured pixel types intact. Raster views identify
their RGB pixels in the shared console raster, so capture can distinguish
an ANSI write even when it matches the previous drawing palette color.
Palette publication recolors indexed drawing pixels still visible in that
raster. The new connected cases check both mixed operand orders, offscreen
paste, palette changes, and indexed composition with RGB decoding active.
[PR #232](https://github.com/bbs-land/remote-imaging-protocol/pull/232)

## Mixed-color drawing on screen and bitmap ports

`W00` preserves drawing indices and direct RGB values. `W01` through `W03`
combine two drawing indices in the eight-bit index domain. When either
operand is RGB, they resolve any index through the published palette and
store the literal RGB result. `W04` complements the destination in its
current domain. Bitmap and port transfers use their explicit transfer modes.
[PR #308](https://github.com/bbs-land/remote-imaging-protocol/pull/308)

On a screen port, a drawing operation reads the current scene, including
terminal glyphs and backgrounds in both blink phases. The presentation
raster records graphics provenance even when a subsequent text paint has
the same RGB color. Queued drawing writes already supersede older native
pixels. The renderer edits the existing console raster for each geometry
operation or text mask and publishes the affected bounds using console
damage. The edit uses the console's logical row order after scrolling.

Connected CP437 and UTF-8 tests check both mixed operand orders in bitmap
ports, palette changes, direct COPY, repeated inversion, and all four
destination-dependent modes over terminal paint. They cover same-color
text overwrites, the circular console raster, both blink phases, queued
paint order, and outline text. Native tests check direct color decoding
at all eight precisions, patterned pen visits, and repeated XOR.

## RGB port-copy composition

`2C` modes `1`–`3` read the visible screen destination before applying
XOR, OR, or AND to direct RGB pixels. The renderer snapshots source and
destination before writing, including an overlapping copy within one
screen. It keeps the existing center sampling for stretched transfers.
Physical clipping skips unavailable samples and leaves the remembered
logical rectangles intact, even when the copy covers no physical pixels.

Live CP437 and UTF-8 sessions check a four-to-two RGB fit in all four
non-COPY modes and an overlapping RGB XOR. The native PCB test checks
a clipped four-to-three transfer, a successful zero-coverage fit, and
pair retention after a failed destination read.

In modes 1–3, a direct RGB operand selects RGB composition. Any indexed
operand resolves through the palette published when `2C` starts. Copies
between two indexes use SyncTERM's 256-index destination domain. Mode 4
complements the sampled source, using eight bits for an index and 24 bits
for direct RGB. The live tests cover mixed colors in both directions,
equal-size copies, constant-color fits, and stored offscreen destinations.
An indexed inversion over ANSI RGB recolors on a subsequent palette edit.
[PR #234](https://github.com/bbs-land/remote-imaging-protocol/pull/234)

## Composited wallpaper seed

`1b` flag 16 reads the rendered seed from the then-current port. Screen
reads include live ANSI pixels retained by the bitmap's transparency key.
The wallpaper repeats drawing indices and literal RGB, including the
separate states of blinking text. It publishes one clipped screen region
through the existing console hooks. Offscreen tiling stages one row.

Connected CP437 and UTF-8 tests load a two-pixel keyed bitmap over a
blinking ANSI glyph, then verify the exact alternating colors in each
phase throughout the viewport and check the outside edge.

After viewport trim, a seed extending beyond physical storage retains its
logical width, height, and stagger. Wallpaper reads backed samples from a
snapshot and skips writes for missing samples. A wholly unbacked seed has
no wallpaper writes. The screen update preserves both blink planes in the
gaps and marks only console cells touched by the copy. The connected cases
check this with staggered columns across the backing boundary. Native
cases check aligned and staggered horizontal clipping, vertical clipping,
an entirely unbacked seed, remembered copy pairs, and allocation failure.
[Pinned wallpaper contract](https://github.com/RealDeuce/remote-imaging-protocol/blob/1504b9597a766acde14b463864cecf8e21e84293/version/3.0/ripscrip/4.0-icons-and-bitmaps.md#wallpaper-physical-backing), [PR #236](https://github.com/bbs-land/remote-imaging-protocol/pull/236)

## Port selection and deletion on a connection

Live CP437 and UTF-8 cases verify same-port protection ordering in `2s`,
full-screen geometry when it creates an undefined screen port, selection
of a protected bitmap, and recovery from invalid selectors. The `2p` cases
check protected deletion rejection, delete-all with a protected inactive
destination, and fallback to port zero when the requested destination is
deleted. The tests verify clipboard release, offscreen memory usage, and
pixel preservation on the screen and in a protected bitmap.
[Pinned port contract](https://github.com/RealDeuce/remote-imaging-protocol/blob/fecb3bdb5481f3a84b9d229d6201ff68e4ce4840/version/3.0/ripscrip/7.0-drawing-ports.md#rip_switch_port)

## RIPv3 command line endings

Bare LF and form feed finish commands during a connection and during local
scene playback. Bytes after the delimiter return to the ordinary text or
article path. A trailing continuation backslash removes itself and the
following run of CR, LF and form-feed bytes before buffering resumes. An
even run of trailing backslashes still allows the command to end.

The split-input tests distinguish command delimiters from ordinary text
and verify recovery after a buffer allocation failure. Connected CP437 and
UTF-8 tests verify the exact replies and ANSI text following bare delimiters
and the reply from a command continued across mixed line endings.
[Pinned framing contract](https://github.com/RealDeuce/remote-imaging-protocol/blob/1504b9597a766acde14b463864cecf8e21e84293/version/3.0/ripscrip/1.1-protocol-and-command-hierarchy.md#chaining-continuation-and-line-endings)

## RIPv3 text quoting

Quoted SOH, STX and pipe bytes reach the command consumer without their
framing backslash. In a live host response, a quoted pipe therefore occupies
one byte of the 4096-byte working prefix. Dollar quotes still reach the host
evaluator. Quoting both delimiters of `$SHIFT$` transmits literal text.
Quoting only the opening dollar allows expansion in pass one.
Native split-input cases check exact command bytes, slash parity and command
chaining. Connected CP437 and UTF-8 cases check the literal bytes, variable
expansion and the end of a full-size host response.
[Pinned quoting contract](https://github.com/RealDeuce/remote-imaging-protocol/blob/1504b9597a766acde14b463864cecf8e21e84293/version/3.0/ripscrip/1.1-protocol-and-command-hierarchy.md#escaping-in-text-parameters)

## Trailing text after fixed-width geometry

WORLD, lines, rectangles, points, pixels, basic curves and erase now ignore
surplus bytes after their full argument width. An already complete command
can therefore be followed by text or more digits. A shortened final field
still ends at a command delimiter. Bytes inside a required numeric field
must decode successfully before the command takes effect.

The original RIPtel dispatch probe recorded the same LINE arguments with
spaced text, attached text or surplus digits. It recorded no dispatch
before the following pipe or CR. Native fixtures check field widths,
short radius fields and recovery from malformed input. Live CP437 and UTF-8
fixtures verify the WORLD reply and the pixels drawn by a chain of commands
with surplus text. [PR #238](https://github.com/bbs-land/remote-imaging-protocol/pull/238)

## Drawing state field widths and zero arguments

Drawing and background colors and both fill styles use a two-digit palette
index in the active base or a four-digit UltraNum in active RGB modes 1–8.
The numeric command reader ignores surplus after complete fields for these
commands, classic font and pen selection, borders, write mode, desktop
palette updates, color mode, coordinate size, base selection and playback
delay. Existing WORLD and basic geometry commands use the same reader.

A period at the start of a field supplies zero and advances to the next
field. A period inside an unfinished field discards the command. A period
after a complete command is surplus. The connected CP437 and UTF-8 tests
verify both palette and RGB drawing, short zero coordinates, write modes
and continued parsing after malformed fields. Native tests check the
four-digit color fields across every RGB precision and verify that a
complete command waits for the delimiter across split input.

[PR #241](https://github.com/bbs-land/remote-imaging-protocol/pull/241),
[PR #242](https://github.com/bbs-land/remote-imaging-protocol/pull/242)

## Curve and counted path fields

Skewed ovals, markers, affine ellipses and standalone Bézier `Z` ignore
surplus after their full fields. A field-start period supplies zero,
including for an affine fill selector. The short final `Z` sample count is
accepted at a delimiter, as verified on the original driver.

Polygons, polylines, multicontour polygons and typed Bézier records accept
a period as a complete numeric field and validate the full declared list.
Typed Bézier selectors use literal digits 0 through 6. The original
driver's argument captures in both radices confirm the difference.
Connected CP437 and UTF-8 cases check visible geometry, rejected surplus
and continued parsing. The native command tests exercise declared counts,
clipping, and malformed fields before allocation. The matching Bézier rules are
pinned from [PR #246](https://github.com/bbs-land/remote-imaging-protocol/pull/246).

## Port and viewport numeric collection

`v`, `2P`, `2s`, `2p`, `2C`, and `1P` accept a field-start
period as one zero-valued field. `2s` uses the active radix for its
port and flags, and its final flags can be short. A complete fixed
command ignores trailing bytes. A delimiter finalizes a short field
or an omitted trailing reserved field. A space in an unfinished
field discards the command.

When the reserved field of `2P`, `2p`, `2C`, or `1P` is present,
the receiver validates its encoding and ignores its numeric value.
The recommended sender value stays zero. Native tests and connected
CP437 and UTF-8 sessions verify port state, viewport clipping, copy
and paste pixels, and recovery after invalid input. SWITCH_PORT
rejects lowercase in base 36 and accepts it as UltraNum in base 64.
[PR #247](https://github.com/bbs-land/remote-imaging-protocol/pull/247)

## Image and bitmap movement numeric fields

GET_IMAGE needs its final reserved digit. RIPtel forwards any valid
value, including a period for zero, and the capture handler only reads
the four coordinates. COPY_BLIT permits omission of its own reserved
digit at a delimiter. SCROLL still requires that field before the
destination line and retains its portable zero-only rule. Complete
fixed bodies ignore surplus. A malformed field leaves the scene and
clipboard intact.

IMAGE_STYLE accepts an omitted or shortened twelve-digit reserved
field at the delimiter and ignores any transmitted numeric value.
A period can complete that field before surplus. For IMAGE, a period
can replace the four-digit prefix, and filename expansion begins at
the next byte. Native and CP437 and UTF-8 connected cases check
capture, scroll/blit pixels, JPEG placement and filename expansion.
The descriptor-specific rules are in the pinned reference.
[PR #248](https://github.com/bbs-land/remote-imaging-protocol/pull/248)

## Bitmap filenames and PORT_WRITE lifetime

Bitmap load and export filenames begin after the consumed numeric
fields. A period completes one numeric field. In `1I`, the two bytes
of the inherited mode spelling are separate fields, and the second
selects the bitmap operation. `1I` and `1b` consume the trailing
reserved field before the filename and ignore its numeric value.
The first `1I` operation byte's missing-resource box semantics remain
a documentation question.

`2W` reads two digits of flags and a separate two-digit reserved field.
Flag value 1 marks a successful write for cleanup on disconnect.
The export uses the existing screen crop or full offscreen backing
bitmap. Both connected encodings check the contents of the flagged
and permanent exports before disconnect and verify their respective
cache lifetimes. Native tests verify that a failed flagged write
preserves the original file without registering it.
[Issue #249](https://github.com/bbs-land/remote-imaging-protocol/issues/249)

## Wire digit alphabets

RIPv3 MegaNum fields accept `0`–`9` and `A`–`Z`. UltraNum treats
lowercase letters as distinct digits. The ordinary wire collector
discards commands with a dash inside an unfinished numeric field.
A period at the start of a field still supplies zero. Filename text
and surplus after a complete fixed numeric command bypass the digit
check.

Original-driver captures distinguish discarded dash separators from
dispatched commands. Connected CP437 and UTF-8 tests verify color and
geometry across both radices, switch and base-math state after malformed
fields, and subsequent commands on the same connection.
[Issue #250](https://github.com/bbs-land/remote-imaging-protocol/issues/250)


## Missing wire icon marker

A failed `1I` places the local marker at the projected icon anchor. The
marker uses its own device dimensions and COPY, with regular viewport
and backing clipping. The pad digit and selected bitmap raster operation
leave the marker unchanged. Lookup and raster failure keep the current
port and clipboard selection. Both connected encodings check a nonzero
viewport origin, a scaled WORLD and the next reply on the same connection.
[PR #251](https://github.com/bbs-land/remote-imaging-protocol/pull/251)


## Text and cursor wire fields

RIPtel slots 30 and 69 collect active-width coordinates for `g` and
two-digit corner coordinates for `w`. Those widths govern encoding.
Both commands still use text cells. `g` accepts a shortened final
Y. `H` ignores surplus after its opcode. `b` retains active XY for
its rectangle and accepts an omitted reserved field, with short flags
at the delimiter. A transmitted reserved field is validated and ignored.

`m`, `@` and bounded text now collect leading periods as one complete
zero field. `m` skips surplus after both coordinates. `@` and bounded
text determine the string boundary before expansion can change the
numeric settings. Malformed fields are consumed within RIP3.

The original-driver captures measured dispatch after a separate CR
in both radices with XY widths two and three. Native drawing tests
cover widths two through five. Connected CP437 and UTF-8 cases check
cursor replies, text-window geometry, fitting and recovery.
[PR #254](https://github.com/bbs-land/remote-imaging-protocol/pull/254)


## Outline font and metric wire fields

The original RIPtel collector applies the zero-field shorthand to each
UltraNum slot of `y`, including both ignored slots. The typeface name
starts immediately after the last slot. The same field layout accepts
both full-width and abbreviated numeric inputs. Connected CP437 and
UTF-8 cases compare Dixon glyphs selected through both spellings and
check that a shortened prefix survives a prompt.

The `r` metric query requires four valid current-base digits or a single
period for its ignored field. Extra periods beyond the completed field
belong to the text. Invalid prefixes leave retained text and the live
session intact. The `q` attribute command accepts a shortened final
value and ignores surplus after its complete field.
[PR #256](https://github.com/bbs-land/remote-imaging-protocol/pull/256)


## Mouse field and button wire formats

`1M` reads a two-digit hotkey and a required three-digit reserve before
the host text. Simple fields join buttons in ordinary hotkey lookup.
Their `clk` bits select temporary inversion and defaults for Enter and
Escape. A committed simple action retains its FIELDID and applies
`clr` after success. `1K` and `1k` skip surplus after their complete
fields. `1c` validates and ignores an optional reserve.

`2B` reads a one-digit slot and required two-digit flags. Source
protection changes precede selection and destination changes follow
it. Within each pair unprotect wins. `1B` requires its ignored
other-port digit and accepts an optional reserve. `1U` starts its
payload after the required digit or a period supplying zero.

Connected CP437 and UTF-8 tests check click payloads, keyboard
priority and reset, pointer shape, style protection and label
rendering. Native fixtures also cover both radices and XY widths.
[PR #259](https://github.com/bbs-land/remote-imaging-protocol/pull/259),
[PR #260](https://github.com/bbs-land/remote-imaging-protocol/pull/260)


## Column and article wire fields

`1T` collects four fields at the active XY width and two required
one-digit selectors. `1t` accepts one justification digit or a period
for zero before literal text. `1E` skips surplus before ending the
selected article. `1e` starts its search string after eight reserve
digits or a single period. `1A` accepts a shortened article at the
delimiter, and its reserve may be omitted, shortened, full-width or
a period. A period within a partial numeric field discards the command.

Connected CP437 and UTF-8 tests check glyph placement, search colors,
article switching and recovery with the existing column intact. The
native session test checks short article selection and command errors.
[PR #262](https://github.com/bbs-land/remote-imaging-protocol/pull/262)


## Scene, resource and query text boundaries

The original `1R` collector expects a two-digit field and a six-digit
field before the filename. The handler ignores both values. Each field
can use one period for zero, so `1R..CHILD.RIP` opens the same scene as
`1R00000000CHILD.RIP`. A period inside an unfinished field discards the
command before filename expansion.

`1F`, `2<ESC>`, `1D` and `1<ESC>` also begin text after the final full-width
field or its period spelling. All five use active Base Math. The immediate
query accepts valid nonzero reserve digits, which the collector ignores.
Connected CP437 and UTF-8 fixtures exercise nested playback, metadata
replies, directory selection, variable definitions and recovery after
malformed fields. The pinned reference includes the corrected `1R` descriptor.
[PR #265](https://github.com/bbs-land/remote-imaging-protocol/pull/265)


## Table switch protection and numeric fields

`2A`, `2E`, `2T`, and `2Y` collect one digit for the slot and up to two
digits for flags in active Base Math. Either field can use a period for
zero. The flags are required. Surplus after complete fields is ignored.
The protection sequence is source protect (4), source unprotect (8),
select, destination protect (1), then destination unprotect (2).
Protecting slot zero reports a local diagnostic and the sequence continues.
The wire `2T` first-use clone still copies its logical ANSI state and starts
unprotected before applying destination flags.

Connected CP437 and UTF-8 tests check the table selections, protection
changes, first-use cloning and palette publication to existing pixels.
`2R` also accepts a period in its four-digit reserve before the refresh
expression, and `3e` accepts a period to clear local playback pacing.
The pinned reference includes the corrected palette, environment and
text-window wire diagrams. [PR #267](https://github.com/bbs-land/remote-imaging-protocol/pull/267)


## Drawing palette field collection

`D` and `d` use UltraNum for every field and require eight-bit input
components. A period supplies one full field, and the final color can
be shortened at the delimiter. `D` requires exactly the declared number
of decoded colors. `d` ignores surplus after its one color completes.
The decoder validates each bulk update before publishing any entry.

Connected CP437 and UTF-8 tests check exact `PALENTRY` replies and the
effect of publication on existing indexed pixels. Native cases include a
256-entry packet using one period per color. The pinned reference includes
the corrected radix, precision and decoded count rules.
[PR #268](https://github.com/bbs-land/remote-imaging-protocol/pull/268)


## Wire waveform flags and filename expansion

`1w` collects a one-digit flags field and a three-digit reserve using active
Base Math. Either can use a period for zero. Bit 0 repeats the selected WAV
until it is stopped or replaced. The literal case-insensitive `$OFF$` stops
playback before expansion. Other names pass through the graphical expansion
used for scene filenames, then resolve through the existing media cache with
`.wav` as the default extension. A derived `$OFF$` resolves as `$OFF$.wav`.

Connected CP437 and UTF-8 sessions verify that wire filename expansion can
open the editor, accept its value, and resume the following command. The
device-free PCM test verifies repeat across successive pulls, one-shot
replacement, stopping and recovery after missing or malformed requests.
The pinned command entry now specifies these fields and playback rules.
[PR #271](https://github.com/bbs-land/remote-imaging-protocol/pull/271)


## Coordinate width and zero-argument commands

Wire `n` accepts widths 2 through 5. A zero width restores two digits.
Other numeric widths retain the current value. A protected current ENV
rejects the operation. The optional three-digit reserve is parsed in
active Base Math and discarded. `9U` uses the same optional-reserve rules
with its two-digit type and four-digit reserve.

The zero-argument commands `#`, `(`, `)`, `*`, `e` and `>` ignore surplus
bytes and run at the delimiter. Split-input tests verify that SOFT reset
and scene-end input release wait for the delimiter. Connected CP437 and
UTF-8 tests verify coordinate state, input release, reset and text erase.
The pinned reference now specifies the coordinate fallback and
encoded-stream command syntax.
[PR #272](https://github.com/bbs-land/remote-imaging-protocol/pull/272)


## Full-port black erase

Wire `E`, `$EGW$` and HEADER type 2 share the same fill. Each defined
target with an active viewport clears its full physical bounds to opaque
RGB black, including protected screen and bitmap ports. WORLD can be
zero. Erase preserves the stored viewport for subsequent drawing and
keeps cursor, query, image and copy-pair state. `$EGW$` validates the
entire selector list before clearing any target.

Connected CP437 and UTF-8 tests cover the narrow viewport and full-port
erase, palette independence, retained clipping, and invalid selector
recovery. Native tests check bitmap storage and inactive ports.
[PR #274](https://github.com/bbs-land/remote-imaging-protocol/pull/274)

## Master-color palette writes

`a` updates any of the 256 drawing-palette entries. `Q` collects all 16
wire fields before processing their decoded values. A range error leaves
the valid prefix in the table for `PALENTRY`, copy and backups. The scene
keeps its previous colors until the entries are published. Successful
writes publish only the addressed entries with the RGB channel levels
0, 84, 168 and 255. Selection and full uploads publish the stored palette.

Native and connected CP437 and UTF-8 tests cover malformed fields, late
range errors, high entries, protection, and full and partial publication.
The connected tests also verify that processing continues after a rejected
command. [PR #276](https://github.com/bbs-land/remote-imaging-protocol/pull/276)

## Connected identity and value queries

CP437 and UTF-8 connections exercise `TERMINFO`, the empty `NULL`
placeholder, and `RAND` in host expressions. The same fixture sends the
excluded application, URL and VT-102 requests and verifies that ordinary
ANSI cursor reports still follow.

The adopted bookmark profile reserves `USERNAME` and `PASSWORD` in all RIP
expansion contexts. SyncTERM uses the permitted always-unavailable profile.
These references expand to zero bytes, `INUSE(TV,...)` returns `0`, and wire
definition, deletion and inline directives cannot mutate either name. Old
same-name records are hidden from RIP lookups and do not trigger prompts.
Tests cover queries, drawing, expanded font names and resident mouse actions.
[PR #278](https://github.com/bbs-land/remote-imaging-protocol/pull/278)

## Level-0 fill framing

The original RIPtel 3.1 collector dispatches `F` with zero arguments and
an empty text tail. Its handler returns immediately. The RIPv3 stream
discards the unused suffix, including any legacy coordinates, and accepts
the next command at a pipe even when the pipe follows a backslash. Either
of the two preceding wire bytes can be a backslash that suppresses a CR,
LF or FF. The native split
tests and connected CP437 and UTF-8 fixtures check framing, absence of
fill ink and continued drawing after `F`.

The pinned fill chapter now specifies this no-op. The live session leaves
the graphics and text state untouched when the descriptor dispatches.
[PR #280](https://github.com/bbs-land/remote-imaging-protocol/pull/280)

## Delimiters for commands without arguments

The original parser enters the same delimiter state for all eleven
descriptors with zero numeric fields and no text argument. SyncTERM now
discards their suffixes in the stream parser. `#`, `(`, `)`, `*`, `>`,
`E`, `e`, `F`, `H`, `1E` and `1K` run at the delimiter. A backslash
immediately before a pipe leaves that pipe active. The same two-byte
continuation rule applies as for `F`.

The original collector produced the same delimiter behavior in 66 wire
cases. Native split-input tests cover all eleven descriptors, and the
connected CP437 and UTF-8 tests verify that `E` and `H` run before the
commands that follow them on the same line. Grouping markers bypass the
session's display boundary. The connected UTF-8 case places nested markers
between a base letter and its combining mark and verifies that they use one
cell.

## Delimiters after fixed numeric fields

After the last declared field, the stream parser discards surplus bytes
without buffering them. A pipe dispatches the completed command even
after a backslash in that suffix. The framer uses the active ENV coordinate
width and color mode and the descriptor's radix rule. A leading period
completes one field and the command decoder still handles permitted short
fields at the delimiter.

The 72 positive-count layouts match the fingerprinted driver table. Executing
the original collector confirmed the delimiter behavior in 288 cases across
Base Math 36/64, coordinate widths 2/5 and both color modes. Native split-input
tests and connected CP437 and UTF-8 tests cover field changes, binary surplus,
continuation, and the drawing command after the delimiter.

## Recovery from malformed numeric fields

The stream parser validates ordinary numeric fields, including prefixes
before text and repeated fields in commands such as `P`. A malformed
field discards the command. The next pipe starts a new command even if
the byte before it is a backslash. A backslash within numeric collection
is removed, permitting a field to continue across a physical line break.
Once a prefix reaches its text argument, a backslash can quote a pipe
under the existing string framing rules.

The opcode collector accepts up to nine level digits and looks up commands
at the levels present in the driver. An unsupported command discards its
body and clears its level key at the delimiter. This corrects RIPtel's
stale-prefix defect. The descriptor layouts were checked against all 118
opcode rows in the RIPtel driver table. Native tests split the inputs at
every byte boundary. The connected CP437 and UTF-8 tests send malformed
commands, then verify drawing and a query reply on the same connection.

## Scene header and typed Bézier continuation

`h`, `t`, `x` and `z` collect numeric fields until they reach a typed
record boundary. The next byte selects the record layout. A period
completes one numeric field with zero, including within a header, and
the final numeric field can be shortened. At a selector boundary the
collector requires a literal type digit. A malformed selector discards
the command, and a following pipe starts a new one. Numeric continuation
works inside fields and at record boundaries.

The original driver collector and header validator confirmed the header
shorthands. The connected CP437 and UTF-8 fixtures check a header state
change and Bézier drawing, including recovery on the same connection.
[PR #282](https://github.com/bbs-land/remote-imaging-protocol/pull/282)

The original numeric collector also accepts `<` to finish its current
field early. An empty field becomes zero. The stream parser pads the
digits to the descriptor width before handing the command to its consumer.
In a text argument the character stays literal, and at a typed selector
boundary it discards the command. Tests cover a live coordinate-width
change, a compact header that selects a drawing style, receive splits,
and recovery when padding cannot allocate space.

## Bare RESET and the STYLE and ENV reset families

Bare `$RESET$` uses the RIP3 SOFT reset and returns no text. The connected
fixture verifies the full-screen clear, palette selection and clipboard
deletion through this entry point.

`RESET(STYLE)` and `RESET(STYLE,CUR)` restore and define the selected
style. Numeric and table resets default the same record but clear its
nonzero definition without moving the selection. A selected record with
its definition cleared still supplies ink and accepts drawing-state
commands. A protected entry retains its record and reports the failed
reset while the remaining valid selectors continue.

STYLE backup selectors use the same family backup routines as SGS and
RGS. A live reset leaves backups alone. `ALL` also clears the base, stack
and unprotected numbered saves. The native test checks status, protection
and backups. Connected CP437 and UTF-8 tests verify the resulting ink and
the independence of STYLE from PORT, ENV, PAL and text-window selection.

Both families validate the full selector list before applying it in order.
When an ENV reset reaches the selected entry, the new WORLD, Base Math,
coordinate width, color mode, mouse pointer and charset override take effect
immediately. The active index, input lock, pixels and ANSI text state are
retained. Connected CP437 and UTF-8 tests exercise the first drawing command
after reset and compare bare and numbered queries for an undefined entry.
[PR #284](https://github.com/bbs-land/remote-imaging-protocol/pull/284)

`RESET(SOUND)` stops the active digitized waveform. Native tests cover an
idle session, stopping playback and recovery after an extra operand.

## Portable PORT and resident QUERY reset

`RESET(PORT)` deletes an eligible current nonzero port and falls back to
zero. Resetting zero clears its fixed query and fills its newly restored
full viewport with the active graphics background. `CUR` resolves again
after each deletion. Native and connected tests check this order, protected
entries, physical coverage, and independent backups.

`RESET(QUERY)` clears floating and eligible fixed expressions in both TW
and VIEW. Family lists can target their floating expression, their fixed
table, or decimal slots through 35. Stored queries never execute during the
reset. Native state checks and connected CP437 and UTF-8 tests cover late
syntax errors, protected entries and retention of mouse-field expressions.
[PR #287](https://github.com/bbs-land/remote-imaging-protocol/pull/287)

## Independent mouse and keyboard scene gates

HEADER flag 4 gates both devices and stores the wait pointer in the current
ENV. `RESET(MCURSOR)` selects the arrow and releases the mouse gate.
`RESET(KEYBOARD)` releases the keyboard gate. The scene-end command and the
unlock stage of a validated HEADER release both gates. The pointer returns
to arrow when its scene return is still pending at full release.

A successful MCURSOR variable cancels that pending return. Wire `1c` only
changes the pointer shape. Native tests cover held gestures, ENV selection,
protected ENV and SOFT/HARD. Connected CP437 and UTF-8 tests exercise mouse
fields, hotkeys, normal key forwarding and recovery after invalid operands.
[PR #288](https://github.com/bbs-land/remote-imaging-protocol/pull/288)

## ANSI Keyboard Action Mode

SyncTERM reports ANSI mode 2 as permanently reset in every ANSI session.
In the portable RIPscrip profile, HEADER flag 4 locks both keyboard and mouse
during scene receipt. `$RESET(KEYBOARD)$` releases the keyboard alone, and
`|#` releases both. RIPtel 3.1 kept one shared lock until scene end.
The connected keyboard tests exercise both controls on the same connection.
PR #293 describes RIPtel's terminal emulation for reference.
[PR #293](https://github.com/bbs-land/remote-imaging-protocol/pull/293)

## Live wire delay

The RIP3 input gate queues drawing commands and raw terminal bytes behind
`3D` and resumes them in order. Native mock-clock tests cover sixtieths,
both active radices, and malformed fields. The connected CP437 and UTF-8
tests verify a nonzero Base Math 64 delay followed by a plot, ANSI text,
and replies on the same connection. The updated reference records both
the live wire command and the separate macro delay.
[PR #294](https://github.com/bbs-land/remote-imaging-protocol/pull/294)

## Current table protection

`ISPROT(CUR)` reads the selected protection flag even after a numbered
STYLE or ENV reset clears the slot's definition. A numbered query for the
same entry returns `-1`. `PROT` and `UNPROT` skip slot zero and process
later selectors. Native and connected CP437 and UTF-8 tests cover the
undefined-current distinction and a TW request that targets zero, a live
nonzero window, and a saved slot together.

## Resource retrieval

`9D` consumes a required four-digit reserve or a leading period, then looks
up the literal resource name. SyncTERM follows the standalone client's
profile, where both hits and misses continue without sending a reply,
loading the resource, or starting a transfer. Native tests check framing
at every input split and observe the original name at the lookup boundary.
Live CP437 and UTF-8 tests send a hit, miss and malformed prefixes followed
by drawing and a query on the same connection.
[PR #295](https://github.com/bbs-land/remote-imaging-protocol/pull/295)

## Live mouse field occupancy

`INUSE(MOUSE,ANY)` and `INUSE(MOUSE,ALL)` read the shared live pool for
simple fields and mouse-active buttons. The connected fixtures cover an
empty pool with a saved snapshot, a lone mouse-active button, nonmouse
decorations, 127 and 128 residents, scene gates and removal from a full pool.
Backup selectors continue to address saved definitions.
[PR #296](https://github.com/bbs-land/remote-imaging-protocol/pull/296)

## Earlier registration and ANSI insert-mode reports

The command index formerly lacked level-9 `R` and a rule for clients without
TeleGrafix registration. The later registration milestone records its wire
framing and portable behavior.
[Issue #297](https://github.com/bbs-land/remote-imaging-protocol/issues/297)

Ordinary ANSI insert mode was investigated during text-window work. It is
outside the RIP acceptance criteria. RIP window commands operate on the
supported state of the native text window.
[Issue #298](https://github.com/bbs-land/remote-imaging-protocol/issues/298)

## COMPAT on a live RIPv3 connection

COMPAT applies a 640×350 world, base 36, two-digit coordinates and palette
colors. A numbered inactive target receives the settings without changing
the active drawing format. Connected tests check exact replies, retained
pixels, and a palette-colored point sent in the restored syntax. They also
check that the local playback rate, target pointer and charset survive.

COMPAT writes these fields even on protected entries. Its empty and CUR
forms can edit a selected entry made undefined by numbered ENV reset.
An explicit number still requires a defined record. The adopted reference
confirms these rules, and connected tests cover the protected current and
inactive cases, slot zero, and the undefined current case.
[PR #304](https://github.com/bbs-land/remote-imaging-protocol/pull/304)

## Viewport activation and maximization

AVP and DVP preserve the stored clipping rectangle. MVP sets an eligible
viewport to the full screen canvas, including on a nonzero screen port or a
smaller bitmap. The port keeps its backing storage, cursor and selection.
Protected or undefined ports are skipped, and MVP also skips inactive
viewports. Native tests and live CP437 and UTF-8 sessions check default and
explicit selectors, atomic rejection, unchanged pixels, expressed geometry,
and drawing past the previous screen-port boundary after MVP.

HEADER flags 2048 and 4096 call the same maximize operation as MVP for all
eligible ports or the current eligible port. Connected tests check a screen
sub-port and a bitmap, including offscreen allocation, retained copy-pair
offsets, the effect of activation earlier in the same segment, and drawing
outside the old screen sub-port bounds. Live RESET(VIEW) uses the target
port's own bounds and activates its viewport.
[PR #305](https://github.com/bbs-land/remote-imaging-protocol/pull/305)

## Earlier ANSI duplex control report

The original ordinary CSI 12 h/l handlers change client duplex state. The
keyboard path can echo ordinary characters and locally echoes CR/LF for
Enter in half duplex. The standalone client also updates the live setting
during Telnet ECHO negotiation. These are terminal and connection behaviors
outside the RIP acceptance criteria.
[Issue #302](https://github.com/bbs-land/remote-imaging-protocol/issues/302)

## Level 9 registration framing

9R consumes the documented 4/2/8 numeric prefix in the active Base Math
and a literal text tail. The tail may be empty and uses the normal RIP
delimiter, quoting and continuation rules. With no registration service,
SyncTERM continues silently with the next RIP command or ordinary text.
Incomplete prefixes are reported within the parser.

Split-input tests cover full fields, leading periods, literal macro markup,
escapes and recovery. The session tests check Base Math 64 and scene state.
Live CP437 and UTF-8 fixtures check the reply, on-screen state and a chained
draw after both valid and incomplete registration messages.
[PR #300](https://github.com/bbs-land/remote-imaging-protocol/pull/300)
