# SyncTERM Unicode font data

`generated/st_unifont_data.c` uses every codepoint in GNU Unifont’s combined
`unifont_all-18.0.02.hex.gz` distribution, including its supplementary-plane
and private-use glyphs. UNSCII 8x16 glyphs take precedence on duplicates
except for Braille Patterns (U+2800–U+28FF). SyncTERM generates these
glyphs with Unifont's raised dot positions and leaves inactive dots blank.
The 2x2 dots are 3 pixels apart centre to centre in both directions within
a cell. The nearest dot columns of adjacent cells are 5 pixels apart.
This approximates the [embossed paper proportions documented by the Braille
Authority of North America](https://www.brailleauthority.org/size-and-spacing-braille-characters)
at an 8-pixel character width, with a fourth row for eight-dot Braille.

Before the overlay, SyncTERM applies the CP437-compatible box drawing
overrides described in `../builtin/UPSTREAM.md`. These retain their
BSD-2-Clause copyright notice; the original CP437 font remains unchanged.
The modified font's primary name is **SyncTERM Unicode**.

GNU Unifont 18.0.02 offers the GNU GPL version 2 or later with the GNU font
embedding exception, or the SIL Open Font License 1.1. SyncTERM selects the
**SIL OFL 1.1** option for this modified font. The UNSCII overlay uses its
upstream public-domain option; see `../builtin/LICENSE.UNSCII`.

`LICENSE.OFL-1.1` contains the font name, modification description, upstream
copyright notice, and full OFL text. The copyright notice comes from the
COPYRIGHT property of `font/precompiled/unifont-18.0.02.bdf.gz` in the
upstream 18.0.02 source archive. The OFL text comes from that archive's
`OFL-1.1.txt` (line endings and trailing whitespace normalized). Source archive:
<https://unifoundry.com/pub/unifont/unifont-18.0.02/unifont-18.0.02.tar.gz>.
See also <https://unifoundry.com/unifont/index.html> for upstream terms.

The font notice and full license are embedded in executables built with
`SYNCTERM_ENABLE_UNIFONT=ON` and can be read under **SyncTERM Settings >
Licenses**, including offline and in safe mode. A build with the option
disabled does not include this font or its catalog entry. The OFL applies
to the font; original SyncTERM code remains under its existing BSD terms.

Exact font input URLs, versions, and SHA-256 digests are in
`src/fonts/builtin/update_fonts.py`. Regeneration retains the OFL identifier and notice
reference in the generated data header.
