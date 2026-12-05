# BIG 1.03 conformance

SyncTERM implements the 36 top-level BIG 1.03 commands and all nine X
selectors. The reference executable is 248,206 bytes with SHA-256
`edc9e2280d822d41361a11f622d8a70e16ada4e792a4944a77cc26af532f4a1c`.
Its bundled manual is labelled 1.02. The compatibility target is the terminal
protocol and excludes BF, CONDOR and the original DOS client UI.

- The [BIG manual](BIG.adoc) describes the commands, replies and compatibility decisions.
- The [command inventory](../src/tests/big/conformance.json) gives the reference chapters, implemented operations, deviations and CTest names for each command.
- The [fixture notes](../src/terminal/big/tests/README.md) identify the independent numeric, raster, font and audio expectations, including the ROM hashes.

## Native and connected coverage

| Area | What the tests observe |
| --- | --- |
| Numeric input and stored loops | Split and bytewise fields, all 65,536 word values, the original g3 Y rounding, signed random bounds, loop expressions, input ownership and timeout recovery. |
| Video modes and pages | Geometry and BIOS console fonts at 640×200, 640×350 and 640×480. Indexed page operations distinguish the displayed page from the drawing page and preserve both blink planes. |
| Graphics and text | Pixel and mask expectations for drawing, fills, flood boundaries, curves, text metrics and bitmap or stroke glyphs. The graphical fonts use the shared RIP font data. |
| Pointer, keys and queries | Keyboard and mouse selection, accepted press/release ordering, clipped coordinates, queued input and exact reply bytes. |
| Flow and recovery | Parser backpressure suspends acquisition until input or a local deadline. Connected BIG sends no automatic XON/XOFF. After a command error, checks cover the retained drawing state, the unread suffix and the next command. |

The [connected bitmap fixture](../src/tests/st_big_input_test.py) exercises
the resolutions, CP437 and UTF-8, and status-line and startup choices. Related
cells, indexed planes, palette, cursor and replies are observed in one scene.
The native acceptance run covered 4,228 scenes. Physical audio and MIDI are
disabled in these tests.

## Native n notes and channel1 source

The `n` notes and sweeps and all twenty `b` effects share the channel 1
speaker source. Independent mixer tests check the waveform, fixed gain,
volume ramps, fade-out flush and waits. Pull partitions and concurrent
clear, replacement and shutdown exercise the source lifetime. OPL2 music
has independent channel 0 controls.

## Native N0..5 playback

The `N` commands own a 65,534-byte buffer. The `?2` reply reports whether
allocation succeeded, independently of physical audio and MIDI. I/R/reset retain it. Both
cold register prefixes and normal warm data initialize the software OPL2.
Conditional class 0 arity, opaque per-byte loading/timeouts, load-only live
replacement, enable/slice/start/late-feature gates, warm reset and current
versus cached divider state use the original BIG operators. b/n/X8 entry/tail
rate requests now rescale the same local sample schedule.

The existing mixer consumes signed 32-bit OPL2 PCM on channel 0 through st_music's
owning interface. Shared buffer/progress/chip access is serialized; X7 reads
actual callback progress. Muted work advances cooperatively in local samples.
There is no new worker, MIDI path, foreign clock or bus-delay model. Capacity
errors preserve reached stores/records, stop the failed native producer and
resume unread input nonfatally. EOF/reset/destruction quiesce callbacks before
free; later ANSI/music producers retain their own slot.

The fixed source gain of 3.25718 matches the steady ANSI/beep reference within
0.0001 dB through the real default mixer. Single-carrier and nine-carrier peaks of 3,330 and
23,753 demonstrate headroom before final limiting; encoded TL32
gives a peak of 1,881. No dynamic calibration is performed. Held keys/releases/CSM
remain active after record completion; fully silent completed music idles.

Independent native tests cover framing/splits, raw edges/deadlines, live
replacement, selector/pair/slice gates, warm suspension, current/cache rate,
b/n/X8, real X7, PCM/channel controls, ANSI takeover and concurrent teardown.
Nine coherent application scenes per profile preserve all retained graphics/
cell/font/palette/image/RNG expectations while checking N state and replies.

## Manual audio checklist

Use a terminal session with physical audio enabled for these listening checks.

- Set equal master and channel levels for BEL, ANSI music, BIG `b`/`n` and `N`. Compare a steady 440 Hz note, a typical effect and a polyphonic score.
- Play an `N` score alongside a `b` or `n` effect. Adjust and flush channels 0 and 1 independently.
- Play melodic, rhythm and waveform-enabled scores. Check dynamics, release tails and explicit key-offs. A held key can continue sounding after the record stream ends.
- Load `N0` during playback, apply `N4` and `N5`, then try `b`, `n` and `X8`. Check live replacement, warm reset, tempo override and restoration of the cached rate.
- Mute and re-enable audio during a score. Check that playback advances while muted and that volume ramps, fades and waits finish as expected.
- Switch between ANSI and BIG music. Reset or disconnect during loading and playback. Listen for stuck notes and verify a fresh music buffer after reconnect.
