# IGS 2.21 conformance

The target is IGS221/IG221.ACC serial behavior with US TOS 1.04 software
graphics in the three Atari ST resolutions. SyncTERM implements 47 top-level
commands and 16 X selectors. The [IGS manual](IGS.adoc) describes their wire
behavior. The [command inventory](../src/tests/igs/conformance.json) maps
each command to reference chapters, compatibility decisions and native and
connected CTests.

## Native and connected coverage

| Area | What the tests observe |
| --- | --- |
| Parsing and session routing | Split and bytewise feeds, typed numeric fields, raw payload ownership, stored operands, cancellation, EOF and recovery into VT52. IGS enters the connected parser before ordinary terminal decoding. |
| Raster and graphical text | Independent line, polygon, ellipse, fill and text vectors check physical palette indices, both blink planes, clipping and retained graphical state. |
| Images and palettes | Indexed off-screen storage preserves padding and row stride. Tests cover native-byte imports and exports, plane-layout changes and Boolean transfers between the screen and image banks. |
| Console and input | VT52 cursor and cell state, status-row exclusion, keyboard and pointer collection, scripted input, exact replies and reconnects across ST modes and wire encodings. |
| Timing and sound | Local deadlines and PCM sample positions drive waits and playback. Native tests exercise GIST/PSG patches, notes, MIDI records, cancellation and teardown. Physical listening checks are listed below. |

Connected sessions delegate flow control to the transport. Tests send X5
settings and fence drawing and playback with a version query to check the
exact bytes received by the peer. The reference accessory's serial XON/XOFF
is distinct from the connected behavior.

The [fixture directory](../src/tests/igs/) contains independent vectors and
their provenance. For example, the [ellipse vectors](../src/tests/igs/ellipse-vectors.json)
identify the native reference inputs and expected raster cases, and the
[note vectors](../src/tests/igs/note-vectors.json) identify the patch and
timing expectations. Ordinary tests use the checked-in data.

## Deliberate corrections

The reusable byte grammar reports a bounded failure and cancels its pending command on
invalid grammar/resource use. Bytes already delivered to text or completed
command callbacks remain delivered, and `consumed` identifies the unread
suffix. The next feed begins attention scanning unless a successfully
accepted command is suspended. Explicit cancellation drops partial fields;
explicit EOF rejects them rather than synthesizing delimiters. A held ordinary
attention prefix is emitted only at explicit source EOF, never a read boundary.

The parser applies the following bounds and recovery rules.

- More than the dialect's digit limit is rejected at the numeric delimiter,
  rather than allowing a wrapping digit counter or an accidental zero value.
- `+`, `-` and `!` are accepted only as an initial loop-expression prefix.
  Embedded/repeated prefixes are rejected; the original weighted digit-slot
  behavior of `12+3` is not reproduced.
- Continuation skips exactly two bytes and resumes ordinary decimal
  accumulation. It does not repeatedly weight old digit slots.
- A loop/random symbol consumes one trailing byte, without the original
  sequential reinterpretation of another symbol in that trailing position.
- Partial timed-out strings and invalid EOF never expose stale buffer tails.

## Numeric evaluation

The numeric reader applies chapter 11’s two ordered tests after lookup,
relative encoding or loop evaluation: r (-32765), then R (-32764). r can
produce the R encoding and trigger its helper; no earlier test is revisited.
Stored-operand loading retains both encodings without draws. Values supplied
by a source are already evaluated, and neither they nor lookup/random results
receive a second coordinate transform. One IGS helper serves wire and loop
evaluation; Atari numeric policy remains outside the shared parser.

Literal seeds cover all cascade/non-revisit outcomes, lexical/array/stored/evaluated-coordinate paths,
all relative encodings, suppression, supplied values and failures before/after
a draw. Every split and bytewise input checks dynamic array-selected X10 and
stored-loop execution in all modes, with exact endpoint/RNG/cell assertions.
Existing exhaustive command tests preserve every signed-word result by pinning
the two encoded inputs to valid helper results; no cases are removed. X2's
exhaustive input matrix expects actual substitution instead. The independent sources for the numeric reader are pinned below.

- `11-reader-state.adoc` — `787f73c09bd21e327c4cb357d781fd57223715ed48a38d2e0e895a547f6be7e0`
- `19-extended-math-sweeps.adoc` — `9590c70fb049ab3b6bfd869dcc42e7a6db3487bb92ca3db1d8cc681c1446a147`
- `124-native-random-source.adoc` — `97f1aa591888cd77e8336996bfef343c19d2abae26260d5233492482bd170d1c`

The X2 application fixture checks 180 coherent captures across 18 profiles,
including 54 array-selector, operand and loop frames. X13 arithmetic creates
the encodings over the wire; literal Random states detect extra evaluations
and index/random rescaling. Both indexed phases, cells, palette, RGB and the
expected transport reply bytes are checked with physical audio/MIDI disabled.

## Reference identities

The acceptance review used these revisions of the target, initialization,
timing, failure-handling and source-traceability chapters.

- `159-target-profile-acceptance.adoc` — `712f94d6a5267136cfb1dd474aff179e01bd33766e335cb323622ac80a339d16`
- `201-initial-and-workstation-state-acceptance.adoc` — `d0202bb93a2ede8299d97bd6de9294a10df3681722dd15ee65623e28f2273c3a`
- `202-observable-clock-acceptance.adoc` — `00d414e0a997f51649edbdbb4f51f2f4c5b49c4b2d29815eea80f9af7cc1bf48`
- `206-malformed-input-and-failure-contract.adoc` — `a6b760e41aaaf45387c88eb0347dc92416351d67d82383ac064383a704f428c3`
- `208-source-traceability.adoc` — `b50d681adc8c1863cd730d96863a055006b4c49922588216056f9cd38966c6a7`
- `210-final-completeness-audit.adoc` — `67ad66436a6fc9291994bf0edba0e5b577f036c25399dd9fa02808fc6a9a4084`

## Manual audio checklist

The automated bitmap and PCM fixtures run with physical outputs disabled. Enable the desired audio/MIDI output and record the operating
system, output backend/device and MIDI soundfont with the results.

- [ ] In a fresh IGS session, check console BEL and the configured Atari
  keyboard click, including quiet/disabled settings. Check that cancellation
  or switching settings leaves no stuck tone.
- [ ] Audition `G#b 0:` through `G#b 19:` individually. Confirm effect
  playback and envelope/noise variation, then check `G#b 21:` immediate stop.
  Exercise patch edit/restore with `b20`/`b22` using a known patch fixture;
  restored playback should recover that fixture's sound.
- [ ] Check pitched notes with `G#n 0,0,10,60,100,2:` and
  `G#n 0,0,10,72,100,2:`. The pitched component should rise for the second
  note; each requested wait is about half a second. Repeat with different
  volumes and voices0,1,2.
- [ ] Start overlapping voices with zero delay/stop0. Compare selected-voice
  release/stop1/2 and all-voice release/stop3/4, using a patch with a release
  envelope. A release may decay; an immediate stop should end the selected
  activity. Use `G#n 125,0,0,0,0,4:` to stop all three voices.
- [ ] Exercise N4's six-byte note records, then N5 replay and an N6 subrange.
  Check record ordering, retained data and overlap. Check local key timing:
  a key consumed by an inner note ends its wait and applies its stop action;
  it does not also abort the outer N loop. Ctrl-C/X at an outer playback poll
  aborts that loop; `+` shifts by one byte there.
- [ ] In a fresh MIDI-enabled session, send `G#N 1,12:` followed by the raw
  bytes `90 00 3c 00 64 64 80 00 3c 00 00 00` (hex). This is a channel1
  note-on at middle C, about half a second of delay, then note-off. Check N2
  replay, the configured soundfont and separate MIDI/PCM enable settings.
  A sender must transmit actual bytes, not the printed hex characters.
- [ ] Repeat note and MIDI playback alongside graphics and console output,
  then reset/disconnect during an active wait and reconnect. Confirm no stuck
  voices, leaked MIDI notes, stale playback or loss of subsequent input.
- [ ] Repeat representative effects/notes in all three ST modes and in an
  X9 script. File-path playback keeps the same sound/timing policy while
  omitting serial-only flow-control bytes. Record any audible difference;
  bit-identical PCM or waveform/perceptual matching is not required.
