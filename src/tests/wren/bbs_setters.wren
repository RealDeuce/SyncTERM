// BBS collection contracts, exercised in the normal application.
// Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
if (true) {
  import "syncterm_menu" for Menu
  if (Menu.load(null) != null) Fiber.abort("fixture load failed")
  var entry = Menu.entries[0]
  var bad = Fiber.new { entry.profile.palette = [99, "bad"] }
  bad.try()
  if (bad.error == null) Fiber.abort("invalid palette accepted")
  if (entry.profile.palette.count != 2 || entry.profile.palette[0] != 1 || entry.profile.palette[1] != 2 || entry.dirty) Fiber.abort("rejected palette changed entry")
}
if (true) {
  import "syncterm_menu" for Menu
  var entry = Menu.entries[0]
  var bad = Fiber.new { entry.profile.wrenScripts = ["x", false] }
  bad.try()
  if (bad.error == null) Fiber.abort("invalid scripts accepted")
  if (entry.profile.wrenScripts.count != 1 || entry.profile.wrenScripts[0] != "original" || entry.dirty) Fiber.abort("rejected scripts changed entry")
}
if (true) {
  import "syncterm_menu" for Menu
  var entry = Menu.entries[0]
  var bad = Fiber.new { entry.profile.palette = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16] }
  bad.try()
  if (bad.error == null || entry.profile.palette.count != 2 || entry.profile.palette[0] != 1 || entry.profile.palette[1] != 2 || entry.dirty) Fiber.abort("oversized palette changed entry")
}
if (true) {
  import "syncterm_menu" for Menu
  var entry = Menu.entries[0]
  var huge = "a"
  while (huge.bytes.count <= Menu.wrenScriptsMaxLength) huge = huge + "a"
  var bad = Fiber.new { entry.profile.wrenScripts = [huge] }
  bad.try()
  if (bad.error == null || entry.profile.wrenScripts.count != 1 || entry.profile.wrenScripts[0] != "original" || entry.dirty) Fiber.abort("oversized scripts changed entry")
}
if (true) {
  import "syncterm_menu" for Menu
  var entry = Menu.entries[0]
  for (name in ["syncterm_menu", "syncterm_picker", "picker_bootstrap"]) {
    var bad = Fiber.new { entry.profile.wrenScripts = ["ok", name] }
    bad.try()
    if (bad.error == null || entry.profile.wrenScripts[0] != "original" || entry.dirty) Fiber.abort("reserved name changed entry")
  }
}
if (true) {
  import "syncterm_menu" for Menu
  var entry = Menu.entries[0]
  entry.profile.encoding = 255
  if (entry.save() != null || Menu.load(null) != null || Menu.entries[0].profile.encoding != 255) Fiber.abort("entry encoding persistence")
  var defaults = Menu.defaults
  defaults.encoding = 12
  if (Menu.saveDefaults() != null || Menu.load(null) != null || Menu.defaults.encoding != 12) Fiber.abort("default encoding persistence")
}
if (true) {
  import "syncterm_menu" for Menu
  var entry = Menu.entries[0]
  if (entry.id < 0) Fiber.abort("identities")
  var id = entry.id
  entry.profile.connType = 11
  entry.profile.ghostProgram = "program"
  if (entry.profile.password != "program") Fiber.abort("ghost storage")
  entry.profile.password = "edited"
  entry.profile.wrenScripts = ["one", "two", "one"]
  entry.profile.bpsRate = 4294967295
  if (entry.profile.ghostProgram != "edited" || entry.profile.wrenScripts.count != 2 || entry.save() != null || entry.id != id) Fiber.abort("save model")
  if (Menu.load(null) != null || Menu.entries[0].profile.ghostProgram != "edited" || Menu.entries[0].profile.bpsRate != 4294967295) Fiber.abort("reload model")
}
if (true) {
  import "syncterm_menu" for Menu
  var quick = Menu.quickConnect("ghost://example.invalid/program")
  if (quick.readOnly || quick.ghostProgram != "program") Fiber.abort("quick GHost")
  var copy = Menu.copy(quick, "ZZGhost")
  if (copy == null || copy.id != -1 || copy.profile.password != "program" || copy.save() != null || copy.id < 0) Fiber.abort("copy GHost")
  if (Menu.load(null) != null) Fiber.abort("reload GHost")
  copy = Menu.entries.where {|entry| entry.name == "ZZGhost" }.toList[0]
  if (copy.profile.ghostProgram != "program" || copy.delete() != null) Fiber.abort("persist GHost")
}
if (true) {
  import "syncterm_menu" for Menu
  var encoding = Menu.sortFields.where {|row| row[0] == 32 }.toList
  if (encoding.count != 1 || encoding[0][1] != "Encoding" || encoding[0][2]) Fiber.abort("encoding sort catalog")
  var index = Menu.sortProfiles.count
  if (Menu.addSortProfile(index, "Encoding", [32, 1]) != null) Fiber.abort("encoding sort add")
  if (Menu.setActiveSortProfile(index) != null) Fiber.abort("encoding sort select")
  if (Menu.updateSortProfile(index, "Encoding", [-32, 1]) != null || Menu.sortProfiles[index][1][0] != -32) Fiber.abort("encoding sort reverse")
  var all = Menu.sortFields.where {|row| row[0] != 30 }.map {|row| row[0] }.toList
  if (all.count != 31 || Menu.updateSortProfile(index, "Encoding", all) != null) Fiber.abort("all sort fields")
  if (Menu.deleteSortProfile(index) != null) Fiber.abort("encoding sort cleanup")
}

if (true) {
  import "syncterm" for GraphicsMode
  import "syncterm_menu" for Menu
  for (mode in [GraphicsMode.skypix13, GraphicsMode.skypix31, GraphicsMode.igs221, GraphicsMode.big103, GraphicsMode.ddofx20, GraphicsMode.turbo56k, GraphicsMode.none, GraphicsMode.v1, GraphicsMode.v3]) {
    var entry = Menu.entries[0]
    entry.profile.graphics = mode
    if (entry.save() != null || Menu.load(null) != null || Menu.entries[0].profile.graphics != mode) Fiber.abort("entry graphics persistence")
    Menu.defaults.graphics = mode
    if (Menu.saveDefaults() != null || Menu.load(null) != null || Menu.defaults.graphics != mode) Fiber.abort("default graphics persistence")
  }
}

if (true) {
  import "menu_bbs_editor" for BbsEditor
  var draft = {"graphics": 0, "encoding": 0, "screenMode": 1,
               "font": "Codepage 437 English", "noStatus": false}
  BbsEditor.changeGraphics_(draft, 5)
  if (draft["screenMode"] != 28 || draft["encoding"] != 28 || draft["font"] != "Atari ST") Fiber.abort("IGS preset")
  if (!draft["noStatus"]) Fiber.abort("IGS should use the full canvas")
  draft["noStatus"] = false
  BbsEditor.changeScreen_(draft, 27)
  if (draft["graphics"] != 5 || draft["screenMode"] != 27) Fiber.abort("IGS low resolution override")
  BbsEditor.changeScreen_(draft, 29)
  BbsEditor.changeEncoding_(draft, 255)
  if (draft["noStatus"]) Fiber.abort("IGS status override lost")
  if (draft["graphics"] != 5 || draft["screenMode"] != 29 || draft["font"] != "Atari ST") Fiber.abort("IGS choices")
  BbsEditor.changeEncoding_(draft, 0)
  if (draft["graphics"] != 0 || draft["screenMode"] != 1) Fiber.abort("IGS incompatible encoding")
  BbsEditor.changeGraphics_(draft, 5)
  BbsEditor.changeScreen_(draft, 1)
  if (draft["graphics"] != 0 || draft["screenMode"] != 1) Fiber.abort("IGS incompatible mode")

  import "syncterm_menu" for Menu
  import "syncterm" for GraphicsMode, ScreenMode
  var saved = Menu.defaults.noStatus
  for (hide in [false, true]) {
    Menu.defaults.noStatus = hide
    for (leave in [Fn.new { BbsEditor.changeGraphics_(draft, GraphicsMode.none) },
        Fn.new { BbsEditor.changeGraphics_(draft, GraphicsMode.big103) },
        Fn.new { BbsEditor.changeScreen_(draft, ScreenMode.c80x25) },
        Fn.new { BbsEditor.changeEncoding_(draft, 0) },
        Fn.new { BbsEditor.changeFont_(draft, "Codepage 437 English") }]) {
      BbsEditor.changeGraphics_(draft, GraphicsMode.igs221)
      draft["noStatus"] = !hide
      leave.call()
      if (draft["graphics"] == GraphicsMode.igs221 || draft["noStatus"] != hide) Fiber.abort("IGS status default")
    }
  }
  Menu.defaults.noStatus = saved
}

if (true) {
  import "syncterm_menu" for Menu
  var entry = Menu.entries[0]
  entry.profile.graphics = 3
  entry.profile.screenMode = 3
  entry.profile.encoding = 255
  entry.profile.amigaFont = "Ruby.font"
  entry.profile.amigaFontSize = 12
  if (entry.save() != null || Menu.load(null) != null) Fiber.abort("SkyPix preferences save")
  var profile = Menu.entries[0].profile
  if (profile.screenMode != 3 || profile.encoding != 255 || profile.amigaFont != "Ruby.font" || profile.amigaFontSize != 12) Fiber.abort("SkyPix preferences reload")
}

if (true) {
  import "menu_bbs_editor" for BbsEditor
  var draft = {"graphics": 0, "encoding": 28, "screenMode": 27,
               "font": "Atari ST", "noStatus": false}
  BbsEditor.changeGraphics_(draft, 6)
  if (draft["screenMode"] != 23 || draft["encoding"] != 0 || draft["font"] != "Codepage 437 English") Fiber.abort("BIG preset")
  BbsEditor.changeScreen_(draft, 32)
  BbsEditor.changeEncoding_(draft, 255)
  if (draft["graphics"] != 6 || draft["screenMode"] != 32 || draft["font"] != "Codepage 437 English") Fiber.abort("BIG choices")

  import "syncterm" for Screen
  import "syncterm_menu" for Menu
  var modes = BbsEditor.profileChoices_(draft, "screenMode", Menu.screenModeChoices,
      Fn.new {|d, value| BbsEditor.changeScreen_(d, value) })
  if (modes[0].count != Menu.screenModeChoices.count || modes[1] != 36 ||
      modes[0][0][0] != 4 || modes[0][1][0] != 32 || modes[0][2][0] != 23 ||
      modes[0][3][1] != "Current (turns off BIG)") Fiber.abort("BIG screen choice groups")
  var encodings = BbsEditor.profileChoices_(draft, "encoding", Menu.encodings,
      Fn.new {|d, value| BbsEditor.changeEncoding_(d, value) })[0]
  if (encodings.count != Menu.encodings.count || encodings[0][0] != 0 ||
      encodings[1][0] != 255 || !encodings[2][1].contains("(turns off BIG)")) Fiber.abort("BIG encoding choice groups")
  var fontCatalog = Menu.fontsCatalog.map {|row| [row[1], row[1]] }.toList
  var fonts = BbsEditor.profileChoices_(draft, "font", fontCatalog,
      Fn.new {|d, value| BbsEditor.changeFont_(d, value) })[0]
  if (fonts.count != fontCatalog.count || fonts[0][1] != "Codepage 437 English" ||
      !fonts[1][1].contains("off BIG)") || fonts[1][0] != fontCatalog[1][0]) Fiber.abort("BIG font choice groups")
  var font = BbsEditor.graphicsOffLabel_("A long font name using 日本語 and more", "DDO F/X")
  if (Screen.textWidth(font, 0) > 31 || !font.contains("…") || !font.endsWith(" (off DDO F/X)")) Fiber.abort("Narrow graphics warning")
  var latin = BbsEditor.graphicsOffLabel_("Codepage 850 Multilingual Latin I", "BIG")
  var thin = BbsEditor.graphicsOffLabel_("Codepage 850 Multilingual Latin I, (thin)", "BIG")
  if (latin == thin || !thin.contains("(thin)")) Fiber.abort("Narrow font variant label")
  if (draft["graphics"] != 6 || draft["encoding"] != 255 || draft["screenMode"] != 32) Fiber.abort("Choice list changed profile")

  draft["amigaFont"] = "Ruby.font"
  draft["amigaFontSize"] = 12
  var graphics = BbsEditor.graphicsChoices_(draft, Menu.graphicsModes)
  if (graphics[0][0][1] != "None" || graphics[0][1][1] != "DDO F/X 2.0" ||
      !graphics[0].any {|row| row[0] == 6 && row[1] == "BIG (1.03) (EGA 80x25, CP437)" }) Fiber.abort("Graphics preset choice groups")
  if (!graphics[2].contains("Font to Ruby.font 12") ||
      !graphics[2].contains("Screen Mode to Atari ST 80x25") ||
      !graphics[2].contains("Hide Status Line to Yes") ||
      !graphics[2].contains("Encoding to CP437")) Fiber.abort("Graphics preset details")
  if (graphics[0].any {|row| Screen.textWidth(row[1], 0) > 31 }) Fiber.abort("Narrow graphics preset labels")
  if (draft["graphics"] != 6 || draft["encoding"] != 255 || draft["screenMode"] != 32) Fiber.abort("Graphics preview changed profile")
  BbsEditor.changeGraphics_(draft, 3)
  var skyPix = BbsEditor.graphicsChoices_(draft, Menu.graphicsModes)
  if (!skyPix[0].any {|row| row[0] == 4 && row[1] == "SkyPix (Kick 3.1)" } ||
      !skyPix[2].contains("None sets Font to Codepage 437 English")) Fiber.abort("SkyPix font switch preview")
}
if (true) {
  import "menu_bbs_editor" for BbsEditor
  import "syncterm_menu" for Menu
  var choices = Menu.rip3ScreenModeChoices.map {|row| row[0] }.toList
  if (choices.contains(6) || !choices.contains(2) || !choices.contains(4)) Fiber.abort("RIPv3 square pixel choices")
  var settings = Menu.settings
  settings.customColumns = 80
  settings.customRows = 50
  settings.customFontHeight = 14
  settings.customAspectWidth = 32
  settings.customAspectHeight = 35
  settings.apply()
  if (!Menu.rip3ScreenModeChoices.any {|row| row[0] == 22 }) Fiber.abort("Square Custom missing")
  settings = Menu.settings
  settings.customFontHeight = 8
  settings.apply()
  if (Menu.rip3ScreenModeChoices.any {|row| row[0] == 22 }) Fiber.abort("Non-square Custom offered")
  var custom = [80, 50, 14, 32, 35]
  if (!Menu.rip3ScreenModeChoices(custom).any {|row| row[0] == 22 }) Fiber.abort("Square profile mode missing")
  var draft = {"graphics": 0, "encoding": 255, "screenMode": 6, "font": "Codepage 437 English"}
  BbsEditor.changeGraphics_(draft, 2)
  if (draft["screenMode"] != 4 || draft["encoding"] != 255) Fiber.abort("RIPv3 fallback")
  draft["customScreenMode"] = custom
  BbsEditor.changeScreen_(draft, 22)
  if (draft["screenMode"] != 22) Fiber.abort("RIP3 profile mode")
  BbsEditor.changeScreen_(draft, 2)
  BbsEditor.changeGraphics_(draft, 2)
  if (draft["screenMode"] != 2 || draft["graphics"] != 2) Fiber.abort("RIPv3 LCD mode")
  BbsEditor.changeScreen_(draft, 6)
  if (draft["screenMode"] != 6 || draft["graphics"] != 0) Fiber.abort("RIPv3 incompatible screen choice")
}

if (true) {
  import "syncterm_menu" for Menu
  var entry = Menu.entries[0]
  if (entry.profile.customScreenMode != null) Fiber.abort("legacy custom mode")
  var geometry = [92, 37, 14, 7, 4]
  entry.profile.customScreenMode = geometry
  geometry[1] = 41
  entry.profile.customScreenMode[0] = 87
  if (entry.save() != null || Menu.load(null) != null) Fiber.abort("save custom mode")
  entry = Menu.entries[0]
  var copy = entry.profile.copy()
  for (invalid in [[92, 37], [256, 37, 14, 4, 3], [92, 37, 65, 4, 3], [92, 37, 14, 0, 4], [92, 37, 14, 7, 4.5], "Custom"]) {
    var bad = Fiber.new { entry.profile.customScreenMode = invalid }
    bad.try()
    if (bad.error == null || entry.dirty) Fiber.abort("invalid custom mode")
  }
  if (copy.customScreenMode.toString != "[92, 37, 14, 7, 4]" ||
      entry.profile.customScreenMode.toString != copy.customScreenMode.toString) Fiber.abort("copy custom mode")
  var s = Menu.settings
  s.customRows = 39
  if (s.apply() != null) Fiber.abort("change inherited geometry")
  if (entry.profile.customScreenMode[1] != 37) Fiber.abort("pinned mode followed program changes")
  entry.profile.customScreenMode = null
  if (entry.save() != null || Menu.load(null) != null ||
      Menu.entries[0].profile.customScreenMode != null) Fiber.abort("reset custom mode")
  import "menu_bbs_editor" for BbsEditor
  if (BbsEditor.customGeometry_(Menu.entries[0].profile.customScreenMode)[1] != 39) Fiber.abort("reset should follow program changes")
  Menu.defaults.customScreenMode = copy.customScreenMode
  if (Menu.saveDefaults() != null || Menu.load(null) != null ||
      Menu.quickConnect("telnet://example.invalid").customScreenMode.toString != copy.customScreenMode.toString ||
      Menu.entries[0].profile.customScreenMode != null) Fiber.abort("custom mode defaults")
}

if (true) {
  import "syncterm" for ScreenMode, Codepage
  import "syncterm_menu" for Menu
  import "menu_bbs_editor" for BbsEditor
  var draft = {"screenMode": 1, "graphics": 0, "encoding": 255,
               "font": "Codepage 437 English", "noStatus": false}
  BbsEditor.changeScreen_(draft, ScreenMode.vic20)
  if (draft["encoding"] != Codepage.petsciiUpper || draft["font"] != "VIC-20 (UPPER)" || !draft["noStatus"]) Fiber.abort("VIC-20 preset")
  BbsEditor.changeEncoding_(draft, Codepage.petsciiLower)
  if (draft["screenMode"] != ScreenMode.vic20 || draft["font"] != "VIC-20 (Lower)") Fiber.abort("VIC-20 lowercase bank")
  BbsEditor.changeScreen_(draft, ScreenMode.protermIIc)
  if (draft["encoding"] != Codepage.appleIIc || draft["font"] != "Apple IIc" || !draft["noStatus"]) Fiber.abort("IIc preset")
  draft["noStatus"] = false
  BbsEditor.changeFont_(draft, "Apple IIgs")
  if (draft["screenMode"] != ScreenMode.protermIIgs || draft["encoding"] != Codepage.appleIIgs || draft["noStatus"]) Fiber.abort("IIgs preset")
  BbsEditor.changeFont_(draft, "Codepage 437 English")
  if (draft["screenMode"] != 1 || draft["font"] != "Codepage 437 English") Fiber.abort("Leave ProTERM")
  var names = Menu.fontsCatalog.map {|row| row[1] }.toList
  names.add("Configured custom font")
  var apple = ["Apple IIc", "Apple IIgs"]
  var otherFonts = names.where {|name| !apple.contains(name) }.toList
  for (pair in [[Codepage.appleIIc, ScreenMode.protermIIc], [Codepage.appleIIgs, ScreenMode.protermIIgs]]) {
    BbsEditor.changeEncoding_(draft, pair[0])
    if (draft["screenMode"] != pair[1] || Menu.fontEncoding(draft["font"]) != pair[0]) Fiber.abort("Apple encoding preset")
    if (!Menu.fontsForEncoding(pair[0]).any {|row| row[1] == draft["font"] }) Fiber.abort("Apple font choices")
    var picker = BbsEditor.profileChoices_(draft, "font", names.map {|name| [name, name] }.toList,
        Fn.new {|d, font| BbsEditor.changeFont_(d, font) })
    var expected = (pair[0] == Codepage.appleIIc ? apple : ["Apple IIgs", "Apple IIc"]) + otherFonts
    if (picker[0].map {|row| row[0] }.join("|") != expected.join("|")) Fiber.abort("ProTERM font order")
    if (!picker[0].all {|row| row[1] == row[0] }) Fiber.abort("ProTERM font labels")
    if (draft["screenMode"] != pair[1] || draft["encoding"] != pair[0] || !draft["noStatus"]) Fiber.abort("ProTERM preview changed profile")
  }
  BbsEditor.changeEncoding_(draft, Codepage.cp437)
  if (draft["screenMode"] != 1 || draft["font"] != "Codepage 437 English") Fiber.abort("CP437 after Apple preset")
  var entry = Menu.entries[0]
  entry.profile.graphics = 0
  entry.profile.screenMode = ScreenMode.protermIIgs
  entry.profile.noStatus = false
  entry.profile.protermDestructiveBackspace = true
  if (entry.save() != null || Menu.load(null) != null) Fiber.abort("Save ProTERM profile")
  var profile = Menu.entries[0].profile
  if (profile.screenMode != ScreenMode.protermIIgs || profile.encoding != Codepage.appleIIgs || profile.noStatus || !profile.protermDestructiveBackspace) Fiber.abort("Load ProTERM profile")
  entry = Menu.entries[0]
  entry.profile.protermDestructiveBackspace = false
  if (entry.save() != null || Menu.load(null) != null || Menu.entries[0].profile.protermDestructiveBackspace) Fiber.abort("Reset ProTERM backspace")
}

if (true) {
  import "syncterm" for ScreenMode, Codepage
  import "menu_bbs_editor" for BbsEditor
  var c64 = ["Commodore 64 (UPPER)", "Commodore 64 (Lower)"]
  var c128 = ["Commodore 128 (UPPER)", "Commodore 128 (Lower)"]
  var cp437 = "Codepage 437 English"
  var custom = "Configured custom font"
  var names = [cp437, c128[1], c64[0], custom, c128[0], c64[1]]
  var catalog = names.map {|name| [name, name] }.toList
  for (mode in [ScreenMode.c64, ScreenMode.c128_40, ScreenMode.c128_80]) {
    var machine = mode == ScreenMode.c64 ? c64 : c128
    var other = mode == ScreenMode.c64 ? c128 : c64
    for (bank in 0..1) {
      var encoding = bank == 0 ? Codepage.petsciiUpper : Codepage.petsciiLower
      var draft = {"screenMode": mode, "graphics": 0, "encoding": encoding, "font": machine[bank]}
      var choices = BbsEditor.profileChoices_(draft, "font", catalog,
          Fn.new {|d, font| BbsEditor.changeFont_(d, font) })
      var expected = [machine[bank], machine[1 - bank]]
      expected.addAll(names.where {|name| name == other[bank] || name == custom })
      expected.addAll(names.where {|name| name == cp437 || name == other[1 - bank] })
      if (choices[0].map {|row| row[1] }.toList.toString != expected.toString) Fiber.abort("Font order for %(mode) %(machine[bank]): %(choices[0])")
    }
  }
  var utf8 = {"screenMode": ScreenMode.c80x25, "graphics": 0, "encoding": 255, "font": c128[1]}
  var choices = BbsEditor.profileChoices_(utf8, "font", catalog,
      Fn.new {|d, font| BbsEditor.changeFont_(d, font) })
  var expected = [c128[1], c128[0], cp437, c64[0], custom, c64[1]]
  if (choices[0].map {|row| row[0] }.toList.toString != expected.toString) Fiber.abort("UTF-8 Commodore font order")
}
