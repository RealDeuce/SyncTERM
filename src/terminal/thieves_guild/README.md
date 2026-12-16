# Atari Thieves' Guild resources

The source is Mythyn Software's Thieves' Guild Emulator V2.0 for the Atari ST.
The distribution credits Herb Flower for graphics and programming, Robert
Fletcher for modem routines, and Paul Witte for the game. The original release
notice is in [READ_ME.DOC](READ_ME.DOC).

The SHA-256 of `TG_EMUL.ZIP` is
`f620cf92343811149a13d09009edfd2940cf3c389fe4ed479f5a413af5d771b9`.
The SHA-256 of its `EMULATOR.PRG` is
`b60439fcecef0e3f71d35b5beee114924e8e9bca09014ddea45aeeeb40ff251a`.

* `scenes.dat` concatenates the unmodified 8,000-byte `TG_1.DAT` through
  `TG_31.DAT` in numeric order. Each scene uses four interleaved ST bitplanes.
* `TG_TITLE.DAT`, `TG_ENEMY.DAT`, `FRAMES.NEO` and `TG_SOUND.SND` are the original files.
* `ym-volumes.bin` contains the three PSG volume writes for each unsigned
  sample byte. Byte `b` uses offsets 1, 3 and 5 from executable file offset
  `0xf236 + 8 * (b ^ 128)`.
* `tg_tables.inc` holds the palettes, crops, captions, encounter translation,
  local menu strings and sample spans from the release. The first six fields
  of each town row and its frame class come from `EM_TOWN.DAT`.

In enhanced color text mode, the online loop at `EMULATOR.PRG` file offsets
`0x90fe–0x9198` pulses registers 1 and 2. Commands 1051 and 1052 select
the white/black and black/white settings for registers 0 and 3. The pulse
continues through both settings. Its timing in SyncTERM follows an idle
8 MHz ST in Hatari 2.6.1 with US TOS 1.04. In sea scenes, the routine at
`0x1d4a` rotates registers 1–6 after eleven ticks of the 200 Hz ST clock.

The native renderer uses the original art and menu text. Randomized motion,
weather, combat choreography and sound timing can differ from a physical ST.
The [connected fixture](../../tests/st_thieves_guild_test.py) checks the screen and replies for individual scenes.
