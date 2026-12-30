// Drive shipped settings actions without a physical display or keyboard.
import "syncterm" for Key, KeyEvent, AddressFamily, ScreenMode, IOErr, ConnType, Screen
import "syncterm_menu" for Menu, MenuError
import "menu_settings_ui" for SettingsMenu
import "menu_theme_editor" for ThemeEditor, ThemeEditorModel
import "menu_bbs_editor" for BbsEditor
import "menu_dos_forms" for DosForms
import "menu_sort_profiles" for SortProfiles
import "menu_ui" for MenuUi
import "ui_app" for App
import "ui_list" for ListView
import "ui_popup" for Alert, Popup
import "ui_help" for Help

class SettingsTestApp is App {
  construct new(actions) {
    super()
    _actions = actions
    _alerts = 0
  }
  alerts { _alerts }
  remaining { _actions.count }
  modal(pane) {
    pushModal(pane)
    if (pane is Alert) {
      _alerts = _alerts + 1
      pane.dismissWith_(null)
      return
    }
    if (_actions.count == 0) Fiber.abort("Unexpected dialog: %(pane.title)")
    _actions.removeAt(0).call(pane)
    if (modalStack.indexOf(pane) >= 0) popModal()
  }
}

class SettingsMenuTest {
  static check_(ok, message) {
    if (!ok) Fiber.abort(message)
  }
  static list_(pane) {
    for (child in pane.children) if (child is ListView) return child
    Fiber.abort("No choice list in %(pane.title)")
  }
  static select_(pane, label) {
    var list = list_(pane)
    for (i in 0...list.items.count) {
      if (list.items[i].startsWith(label)) {
        list.selected = i
        list.handle(KeyEvent.new(Key.enter))
        return
      }
    }
    Fiber.abort("Missing row: %(label) in %(pane.title)")
  }
  static row_(label) { Fn.new {|pane| select_(pane, label) } }
  // Repeating menus replace the pane after each action.
  static stableRows_() {
    var bounds = null
    return Fn.new {|label|
      return Fn.new {|pane|
        if (bounds == null) bounds = pane.bounds
        check_(pane.bounds == bounds, "%(pane.title) moved from %(bounds) to %(pane.bounds)")
        var list = list_(pane)
        for (item in list.items) {
          check_(Screen.checked_(Screen.textWidth(item, 0)) <= list.innerWidth,
              "%(pane.title) clipped %(item)")
        }
        if (label != null) select_(pane, label)
      }
    }
  }
  static answer_(value) { Fn.new {|pane| pane.dismissWith_(value) } }
  static cancel_ { Fn.new {|pane| null } }
  static run() {
    testMenuPositions_()
    testMenuWidths_()
    testProgram_()
    testCustomProfile_()
    testConnectedMenu_()
    testAddressFamily_()
    testAutodetect_()
    testLinkedPassword_()
    testDefaults_()
    testCTermLog_()
    testTlsPairs_()
    testFileLocations_()
    testLicenses_()
    testInputLimits_()
    testLongFontName_()
    testInvalidNames_()
    testEncryption_()
    testThemeFilenames_()
  }
  static testMenuPositions_() {
    var size = Screen.checked_(Screen.size)
    var left = size[0] < 80 ? 1 : 5
    var right = size[0] - 4
    var bottom = size[1] - 3
    // These single-item menus are 24 by 5. Continue past the first cycle
    // and open a value picker without advancing the navigation depth.
    var center = [((size[0] - 24) / 2).floor + 1, ((size[1] - 5) / 2).floor]
    var steps = [center, [left, 3], [right - 23, bottom - 4],
        [right - 23, 3], [left, bottom - 4], center, [left, 3]]
    var actions = []
    for (point in steps) {
      actions.add(Fn.new {|pane|
        check_(pane.bounds.x == point[0] && pane.bounds.y == point[1], "menu position %(point)")
        select_(pane, "Open")
      })
      actions.add(Fn.new {|pane|
        check_(pane.bounds.x == center[0] && pane.bounds.y == center[1], "center the value picker")
        pane.handle(KeyEvent.new(Key.escape))
      })
    }
    var app = SettingsTestApp.new(actions)
    var open = null
    open = Fn.new {
      MenuUi.commandChoice(app, "Menu", ["Open"], 0, null, {}, Fn.new {|result|
        MenuUi.choice(app, "Pick", ["Value"], 0)
        if (app.remaining > 0) open.call()
      })
    }
    open.call()
    check_(app.remaining == 0 && app.modalStack.isEmpty, "close all nested menus")
  }

  static testMenuWidths_() {
    check_(MenuUi.choiceWidth(["abc", [1, "一二"]]) == 4, "measure choice labels in cells")
    var doors = stableRows_()
    var app = SettingsTestApp.new([doors.call("The PIT!"), doors.call("The PIT!"), doors.call(null)])
    var draft = {"disabledDoorDetection": 0}
    BbsEditor.doorDetectionRow_(app, draft)[1].call()
    check_(app.remaining == 0 && draft["disabledDoorDetection"] == 0, "toggle door detection twice")

    var sort = stableRows_()
    var field = Menu.sortFields.reduce {|a, b| a[1].count > b[1].count ? a : b }
    app = SettingsTestApp.new([sort.call(field[1]), sort.call(null)])
    var result = SortProfiles.editFields_(app, "A", [field[0]])
    check_(app.remaining == 0 && result[0][0] == -field[0], "reverse the longest sort field")

    var model = ThemeEditorModel.new(Menu.newThemeDocument())
    var refresh = Fn.new {|error|
      check_(error == null, "edit theme value")
      model.refresh()
    }
    model.colorMode = "legacy"
    model.selectStyle("default")
    refresh.call(model.document.setStyle("default", 1, 2, 7))
    var style = stableRows_()
    app = SettingsTestApp.new([style.call("Legacy Attribute"), row_("Default"), style.call(null)])
    ThemeEditor.editStyle_(app, model, refresh)
    check_(app.remaining == 0, "reset legacy attribute")

    model.mode = "glyphs"
    var glyph = stableRows_()
    app = SettingsTestApp.new([glyph.call("Codepoint"), row_("Explicit"), answer_("U+1F600"), glyph.call(null)])
    ThemeEditor.editGlyph_(app, model, refresh)
    check_(app.remaining == 0 && model.selectedRow[5] == 0x1f600, "select a supplementary glyph")
  }

  static testScalerParameters_() {
    var s = Menu.settings
    s.scalingMode = 3
    s.openGLPreset = "Pointy"
    check_(s.openGLParameters.count == 0 && !SettingsMenu.hasSlangPreset(s), "built-in scaler")
    var chooser = SettingsTestApp.new([row_("Green phosphor")])
    s.openGLBezel = true
    SettingsMenu.pickScaler(chooser, s)
    check_(s.openGLBezel && s.openGLPreset == "Green phosphor" &&
        SettingsMenu.hasSlangPreset(s), "independent monitor and phosphor choices")
    var compiled = Menu.buildOptions.any {|row| row[1] == "Slang presets (librashader)" && row[2] }
    if (!compiled) {
      for (failure in [s.openGLParameters, s.apply()]) {
        check_(failure is MenuError && failure.code == IOErr.notSupported &&
            failure.message.contains("built without Slang"), "missing Slang build diagnostic")
      }
      check_(Menu.settings.openGLPreset != s.openGLPreset, "failed preview leaves settings intact")
    }
    s.openGLPreset = "crt/test.slangp"
    var params = s.openGLParameters
    if (params is MenuError) {
      check_(params.code == IOErr.notSupported, "Slang parameter discovery")
      return
    }
    for (preset in SettingsMenu.retroScalers) {
      s.openGLPreset = preset
      var controls = s.openGLParameters
      check_(controls is List && controls.count > 0, "bundled preset %(preset)")
      if (preset.endsWith("phosphor")) {
        var tint = preset == "Amber phosphor" ? 1 : 0
        check_(controls.any {|p| p[0] == "AMBER" && p[3] == tint } &&
            controls.any {|p| p[0] == "GLOW" && p[3] > 0 } &&
            controls.any {|p| p[0] == "SCAN" && p[3] > 0 }, "monochrome CRT preset")
      }
    }
    s.openGLPreset = "crt/test.slangp"
    check_(params.count == 1 && params[0].join(",") == "GAIN,Channel gain,1,1,0,1,0.25",
        "preset value overrides the shader default")
    var app = SettingsTestApp.new([
      Fn.new {|pane| pane.handle(KeyEvent.new(Key.left)) },
      Fn.new {|pane|
        check_(s.openGLParameters[0][2] == 0.75, "left uses the declared step")
        pane.handle(KeyEvent.new(Key.right))
      },
      row_("Channel gain"), answer_("1.5"), answer_("0.25"), cancel_
    ])
    var fields = DosForms.programFields_(app, s, false, 1)
    var control = fields.where {|f| f[0] == "Scaler parameters" }.toList[0]
    control[6].call()
    check_(app.remaining == 0 && app.alerts == 1 && s.openGLParameters[0][2] == 0.25 &&
        Menu.settings.openGLPreset != s.openGLPreset, "validate input and keep Retro edits in draft")
    s.openGLPreset = "base.slangp"
    check_(s.openGLParameters[0][2] == 0.5, "other presets keep their defaults")
    app = SettingsTestApp.new([Fn.new {|pane| pane.handle(KeyEvent.new(Key.right)) }, cancel_])
    SettingsMenu.scalerParameters(app, s, false)
    check_(s.openGLParameters[0][2] == 0.75, "second preset adjustment")
    s.openGLPreset = "crt/test.slangp"
    check_(s.openGLParameters[0][2] == 0.25, "first preset adjustment retained")
    app = SettingsTestApp.new([Fn.new {|pane| pane.handle(KeyEvent.new(Key.delete)) }, cancel_])
    SettingsMenu.scalerParameters(app, s, false)
    check_(app.remaining == 0 && s.openGLParameters[0][2] == 1, "reset to preset value")
    s.openGLPreset = "base.slangp"
    app = SettingsTestApp.new([Fn.new {|pane| pane.handle(KeyEvent.new(Key.f5)) }, cancel_])
    SettingsMenu.scalerParameters(app, s, false)
    check_(s.openGLOverrides_ == "", "reset all overrides")
    s.openGLPreset = "frame.slangp"
    app = SettingsTestApp.new([])
    SettingsMenu.scalerParameters(app, s, false)
    check_(app.alerts == 1, "preset without controls")
    s.openGLPreset = "../outside.slangp"
    check_(s.openGLParameters is MenuError, "invalid preset path")
  }
  static testProgram_() {
    var before = Menu.settings
    var atariStKeyClicks = before.atariStKeyClicks
    var colorEmoji = before.colorEmoji
    var confirm = before.confirmClose
    var promptSave = before.promptSave
    before.tlsClientCert = "client.pem"
    before.tlsClientKey = "client.key"
    check_((before.apply() == null), "prepare TLS file fields")
    var program = stableRows_()
    var display = stableRows_()
    var audio = stableRows_()
    var actions = [
      program.call("Main Interface"), row_("Retro"),
      program.call("Main Interface"), row_("Classic"),
      program.call("Confirm Program Exit"), row_("Prompt to Save"),
      row_("Display"),
      display.call("Startup Screen Mode"), row_(Menu.screenModes[3]),
      display.call("Video Output Mode"), row_(Menu.outputModes[0][1]),
      display.call("Default Cursor Style"), row_(Menu.cursorStyles[4]), display.call(null),
      row_("Audio"), audio.call("Atari ST Key Clicks")
    ]
    var audioBefore = Menu.settings.audioModes
    var audioBit = 0
    if (Menu.audioModes.count > 0) {
      audioBit = Menu.audioModes[0][0]
      actions.add(audio.call("Audio Output Mode"))
      var mark = (audioBefore & audioBit) != 0 ? "[X] " : "[ ] "
      actions.add(row_(mark + Menu.audioModes[0][1]))
      actions.add(cancel_)
    }
    var midiBefore = Menu.settings.midiModes
    var midiBit = 0
    if (Menu.midiModes.count > 0) {
      midiBit = Menu.midiModes[0][0]
      actions.add(audio.call("MIDI"))
      var mark = (midiBefore & midiBit) != 0 ? "[X] " : "[ ] "
      actions.add(row_(mark + Menu.midiModes[0][1]))
      actions.add(cancel_)
    }
    actions.add(audio.call(null))
    actions.add(row_("Terminal & Input"))
    actions.add(row_("Scrollback Buffer Lines"))
    actions.add(answer_("123"))
    actions.add(row_("TERM For Shell"))
    actions.add(answer_("ansi"))
    actions.add(row_("Invert Mouse Wheel"))
    actions.add(cancel_)
    actions.add(row_("Directory & Passwords"))
    actions.add(row_("List Path"))
    actions.add(answer_(before.listPath))
    actions.add(row_("Key Derivation Shift"))
    actions.add(answer_("8"))
    actions.add(cancel_)
    actions.add(row_("Modem"))
    actions.add(row_("Modem/Comm Device"))
    actions.add(answer_("/dev/audit"))
    actions.add(row_("Modem/Comm Rate"))
    actions.add(row_("9600"))
    actions.add(row_("Modem Init String"))
    actions.add(answer_("ATZ"))
    actions.add(row_("Modem Dial String"))
    actions.add(answer_("ATDP"))
    if (Menu.connectionTypes.any {|row| row[0] == ConnType.dModem }) {
      actions.add(row_("SIP / D-Modem"))
      for (edit in [["SIP domain", "sip.example.org"], ["SIP username", "test"],
          ["Local SIP port", "5062"], ["D-Modem init", "ATX3E0"]]) {
        actions.add(row_(edit[0]))
        actions.add(answer_(edit[1]))
      }
      actions.add(row_("Modem sound"))
      actions.add(Fn.new {|pane|
        check_(list_(pane).items.any {|row| row.startsWith("Modem sound") && row.endsWith("No") },
            "sound toggle stays in SIP settings")
        check_(!list_(pane).items.any {|row| row.startsWith("API ") }, "API hidden for other providers")
        select_(pane, "SIP domain")
      })
      actions.add(answer_("toronto1.voip.ms"))
      actions.add(row_("API email"))
      actions.add(answer_("test@example.org"))
      actions.add(row_("API password"))
      actions.add(row_("Prompt when dialing"))
      actions.add(row_("Rate route"))
      actions.add(row_("Value"))
      actions.add(row_("SIP password"))
      actions.add(row_("Prompt when dialing"))
      actions.add(cancel_)
    }
    actions.add(row_("Modem/Comm Rate"))
    actions.add(Fn.new {|pane|
      var list = list_(pane)
      check_(list.items[list.selected] == "9600", "highlight configured modem rate")
      select_(pane, "Current")
    })
    actions.add(row_("Modem/Comm Rate"))
    actions.add(Fn.new {|pane|
      var list = list_(pane)
      check_(list.items[list.selected] == "Current", "Current uses rate zero")
      select_(pane, "9600")
    })
    actions.add(row_("Modem/Comm Rate"))
    actions.add(Fn.new {|pane|
      var list = list_(pane)
      check_(list.items[list.selected] == "9600", "highlight accepted modem rate")
      list.selected = list.items.indexOf("Current")
      pane.handle(KeyEvent.new(Key.escape))
    })
    actions.add(cancel_)
    actions.add(row_("Display"))
    actions.add(Fn.new {|pane|
      check_(list_(pane).selectedItem.startsWith("Default Cursor Style"), "remember the last display setting")
      select_(pane, "Scaling")
    })
    actions.add(row_("Custom Screen Mode"))
    var custom = stableRows_()
    for (edit in [["Rows", 30], ["Columns", 100]]) {
      actions.add(custom.call(edit[0]))
      actions.add(answer_(edit[1].toString))
    }
    actions.add(custom.call("Font Size"))
    actions.add(row_("8x8"))
    for (edit in [["Aspect Ratio Width", 16], ["Aspect Ratio Height", 9]]) {
      actions.add(custom.call(edit[0]))
      actions.add(answer_(edit[1].toString))
    }
    actions.add(custom.call(null))
    actions.add(cancel_)
    actions.add(row_("TLS Security"))
    for (label in ["TLS Client Certificate", "TLS Client Key"]) {
      actions.add(Fn.new {|pane|
        var list = list_(pane)
        for (i in 0...list.items.count) {
          if (list.items[i].startsWith(label)) list.selected = i
        }
        pane.handle(KeyEvent.new(Key.delete))
      })
    }
    actions.add(cancel_)
    actions.add(cancel_)
    var app = SettingsTestApp.new(actions)
    check_(SettingsMenu.program_(app, false), "program editor reports changes")
    check_(app.remaining == 0 && app.alerts == 0, "all program controls accepted")
    var appearance = stableRows_()
    var colours = stableRows_()
    actions = [row_("Appearance")]
    actions.add(appearance.call("Colour Emoji"))
    actions.add(appearance.call("Classic Theme Colours"))
    for (edit in [["Frame Colour", "Blue"], ["Text Colour", "Green"],
        ["Background Colour", "Cyan"], ["Inverse Colour", "Red"],
        ["Lightbar Colour", "Yellow"], ["Lightbar Background", "Magenta"]]) {
      actions.add(colours.call(edit[0]))
      actions.add(row_(edit[1]))
    }
    actions.add(colours.call(null))
    actions.add(row_("Themes"))
    actions.add(row_("Classic Theme"))
    actions.add(Fn.new {|pane|
      check_(pane.title == "Appearance" && pane.helpText.contains("Colour Emoji"), "return from theme selection")
      pane.handle(KeyEvent.new(Key.escape))
    })
    actions.add(cancel_)
    app = SettingsTestApp.new(actions)
    SettingsMenu.run(app, false)
    check_(app.remaining == 0 && app.alerts == 0, "appearance settings accepted")
    var s = Menu.settings
    check_(s.atariStKeyClicks == !atariStKeyClicks, "Atari ST key clicks toggle applied")
    check_(s.colorEmoji == !colorEmoji, "colour emoji setting applied")
    check_(s.confirmClose == !confirm && s.promptSave == !promptSave &&
        s.startupMode == 3 && s.outputMode == 0 && s.cursorStyle == 4,
        "program toggles and display choices")
    check_(s.midiModes == (midiBefore ^ midiBit), "MIDI library mask edit")
    check_(s.audioModes == (audioBefore ^ audioBit) &&
        s.scrollbackLines == 123 && s.modemDevice == "/dev/audit" &&
        s.modemRate == 9600 && s.modemInit == "ATZ" &&
        s.modemDial == "ATDP" && s.shellTerm == "ansi",
        "audio, scrollback, modem and shell edits")
    if (Menu.connectionTypes.any {|row| row[0] == ConnType.dModem }) {
      check_(s.voipMsEmail == "test@example.org" && s.voipMsValue && s.voipMsPasswordRef_ == "",
          "VoIP.ms API settings stay separate")
      check_(s.sipDomain == "toronto1.voip.ms" && s.sipUser == "test" &&
          s.sipPort == 5062 && s.dModemInit == "ATX3E0" && !s.dModemSound && s.sipPasswordRef_ == "",
          "SIP settings independent of serial modem")
      var d = {"connType": ConnType.telnet, "port": 23}
      BbsEditor.changeConnection_(d, ConnType.dModem)
      check_(d["port"] == 0 && Menu.defaultPort(ConnType.dModem) == 0 &&
          !BbsEditor.serial_(d["connType"]) && !BbsEditor.network_(d["connType"]),
          "D-Modem uses neither serial nor TCP settings")
      testDModemEntry_(s)
      var retro = SettingsTestApp.new([row_("SIP username"), answer_("draft"), row_("Modem sound"), cancel_])
      var fields = DosForms.programFields_(retro, s, false, 4)
      fields.where {|f| f[0] == "SIP / D-Modem" }.toList[0][6].call()
      check_(retro.remaining == 0 && s.sipUser == "draft" && Menu.settings.sipUser == "test" &&
          s.dModemSound && !Menu.settings.dModemSound,
          "Retro SIP changes stay in the draft until accepted")
    }
    check_(s.scalingMode == 1 && s.invertWheel && s.kdfShift == 8,
        "scaling, wheel direction and KDF edits")
    check_(s.frameColor == 1 && s.textColor == 2 &&
        s.backgroundColor == 3 && s.inverseColor == 4 &&
        s.lightbarColor == 14 && s.lightbarBackgroundColor == 5,
        "all Classic Theme colours")
    check_(s.customRows == 30 && s.customColumns == 100 &&
        s.customFontHeight == 8 && s.customAspectWidth == 16 &&
        s.customAspectHeight == 9 && s.tlsClientCert == "" &&
        s.tlsClientKey == "", "custom geometry and clearing TLS files")
  }
  static testDModemEntry_(s) {
    var p = Menu.defaults.copy()
    p.addr = "14165550123"
    p.connType = ConnType.dModem
    var draft = BbsEditor.draft_(p)
    var editor = SettingsTestApp.new([row_("Premium")])
    var fields = DosForms.entryFields_(editor, p, draft, false, 0)
    var init = fields.where {|f| f[0] == "D-Modem init" }.toList[0]
    var route = fields.where {|f| f[0] == "VoIP.ms route" }.toList[0]
    check_(init[2].call() == "" && init[4] == 63 && route[2].call() == "Default",
        "D-Modem entries inherit settings")
    init[3].call("ATX3+MS=CLEAR")
    route[6].call()
    check_(BbsEditor.update_(editor, p, draft, false) && p.dModemInit == "ATX3+MS=CLEAR" &&
        p.voipMsRoute == 1 && s.voipMsValue && s.dModemInit == "ATX3E0", "D-Modem overrides")
    var rows = BbsEditor.rows_(editor, p, draft, false)
    rows.where {|r| r[3][2] == "dModemInit" }.toList[0][2].call()
    rows.where {|r| r[3][0] == "VoIP.ms route" }.toList[0][2].call()
    check_(BbsEditor.update_(editor, p, draft, false) && p.dModemInit == "" && p.voipMsRoute == 0,
        "clear D-Modem overrides")
    var invalid = Fiber.new { p.dModemInit = "ATZ\rATD123" }
    check_(invalid.try() != null && p.dModemInit == "", "reject multiline init")
    draft["dModemInit"] = "ATZ\rATD123"
    check_(!BbsEditor.update_(editor, p, draft, false) && draft["dModemInit"] == "" && editor.alerts == 1,
        "invalid init returns to the editor")
    var tooLong = Fiber.new { p.dModemInit = "A" * 64 }
    check_(tooLong.try() != null && p.dModemInit == "", "reject overlong init")
    var invalidRoute = Fiber.new { p.voipMsRoute = 3 }
    check_(invalidRoute.try() != null && p.voipMsRoute == 0, "reject invalid route")
    var defaults = Fiber.new { Menu.defaults.voipMsRoute = 2 }
    check_(defaults.try() != null && Menu.defaults.voipMsRoute == 0, "reject default route override")
    BbsEditor.changeConnection_(draft, ConnType.telnet)
    rows = BbsEditor.rows_(editor, p, draft, false)
    check_(!rows.any {|r| ["D-Modem init", "VoIP.ms route"].contains(r[3][0]) },
        "hide D-Modem overrides for other connection types")
  }
  static testCustomProfile_() {
    var entry = Menu.create("Custom Geometry")
    entry.profile.screenMode = ScreenMode.custom
    check_(entry.save() == null, "create custom entry")
    var draft = BbsEditor.draft_(entry)
    draft["customScreenMode"] = [80, 50, 14, 32, 35]
    BbsEditor.changeGraphics_(draft, 2)
    var app = SettingsTestApp.new([])
    for (mode in [ScreenMode.lcd80x25, ScreenMode.custom, ScreenMode.c80x30]) {
      BbsEditor.changeScreen_(draft, mode)
      var visible = mode == ScreenMode.custom
      var rows = BbsEditor.rows_(app, entry, draft, false)
      var fields = DosForms.entryFields_(app, entry.profile, draft, false, 1)
      check_(rows.any {|r| r[3][0] == "Custom Screen Mode" } == visible, "entry custom geometry row")
      check_(fields.any {|f| f[0] == "Custom Screen Mode" } == visible, "DOS custom geometry field")
      var display = BbsEditor.menuRows_(rows, "Display")
      var help = BbsEditor.editorHelp_("Display", display, false, false)
      check_(help.contains("Custom Screen Mode") == visible, "entry custom geometry help")
      check_(draft["graphics"] == 2, "compatible screen modes preserve RIPv3")
    }
    for (dos in [false, true]) {
      for (op in ["cancel", "save", "reopen", "reset"]) {
        var actions = []
        if (op == "cancel" || op == "save") {
          actions.add(row_("Columns"))
          actions.add(answer_("96"))
        }
        if (op == "save") {
          actions.add(row_("Save Mode"))
        } else if (op == "reset") {
          actions.add(row_("Use Program Settings"))
        } else {
          actions.add(cancel_)
        }
        var app = SettingsTestApp.new(actions)
        var d = BbsEditor.draft_(entry)
        var before = BbsEditor.draft_(entry)
        var action = null
        if (dos) {
          var fields = DosForms.entryFields_(app, entry.profile, d, false, 1)
          action = fields.where {|f| f[0] == "Custom Screen Mode" }.toList[0][6]
        } else {
          var rows = BbsEditor.rows_(app, entry, d, false)
          action = rows.where {|r| r[3][0] == "Custom Screen Mode" }.toList[0][1]
        }
        action.call()
        check_(app.remaining == 0, "custom mode editor actions")
        check_(BbsEditor.sameDraft_(before, d) == (op == "cancel" || op == "reopen"), "draft equality")
        check_(BbsEditor.update_(app, entry, d, false) && entry.save() == null, "save custom entry")
        check_(Menu.load(null) == null, "reload custom entry")
        entry = Menu.entries.where {|e| e.name == "Custom Geometry" }.toList[0]
        var expected = op == "save" || op == "reopen" ? "[96, 30, 8, 16, 9]" : "null"
        check_(entry.profile.customScreenMode.toString == expected, "persist complete override or inherit")
        check_(Menu.settings.customColumns == 100, "entry edits preserve Program Settings")
      }
    }
    check_(entry.delete() == null, "remove custom entry")
  }
  static testLinkedPassword_() {
    var p = Menu.defaults.copy()
    p.connType = ConnType.ssh
    p.addr = "test.invalid"
    p.port = 22
    p.user = "test"
    p.passwordRef = "ssh:22:0:12:test.invalid:4:test:login"
    var d = BbsEditor.draft_(p)
    var cancel = Fn.new {|pane|
      var list = list_(pane)
      check_(list.items.count == 2 && list.items[list.selected] == "Cancel",
          "incompatible links only offer unlink or cancel and default to cancel")
      list.handle(KeyEvent.new(Key.enter))
    }
    var app = SettingsTestApp.new([cancel, cancel, row_("Unlink")])
    d["user"] = "another"
    check_(!BbsEditor.update_(app, p, d, false) && BbsEditor.sameDraft_(d, BbsEditor.draft_(p)),
        "cancel restores the account and link")
    p.passwordRef = "stale"
    d = BbsEditor.draft_(p)
    BbsEditor.changeConnection_(d, ConnType.telnet)
    check_(!BbsEditor.update_(app, p, d, false) && BbsEditor.sameDraft_(d, BbsEditor.draft_(p)),
        "a stale link cannot be kept")
    d["password"] = "replacement"
    check_(BbsEditor.update_(app, p, d, false) && app.remaining == 0 &&
        p.passwordRef == "" && p.password == "replacement", "unlink for a direct local edit")
  }
  static testDefaults_() {
    var b = Menu.defaults
    var d = BbsEditor.draft_(b)
    check_(d["localEcho"] == 2, "local echo defaults to Off")
    b.localEcho = 1
    b.localEcho = 0
    check_(b.localEcho == 2, "legacy default selects Off")
    d["connType"] = 3
    var picker = SettingsTestApp.new([Fn.new {|pane|
      var list = list_(pane)
      check_(list.items.join("/") == "Off/On" && list.selected == 0, "local echo offers Off and On")
      select_(pane, "On")
    }])
    var row = BbsEditor.rows_(picker, b, d, true).where {|r| r[3][0] == "Initial local echo" }.toList[0]
    row[1].call()
    check_(d["localEcho"] == 1, "local echo picker enables echo")
    check_(d["telnetForceBinary"] == false, "binary mode defaults to negotiated")
    var force = BbsEditor.rows_(picker, b, d, true).where {|r| r[3][0] == "Force Binary Mode" }.toList[0]
    force[1].call()
    check_(d["telnetForceBinary"] && !d["telnetNoBinary"], "force binary independently of startup negotiation")
    var changes = {
      "connType": 12, "port": 992, "user": "guest", "password": "pass",
      "syspass": "system", "addressFamily": 3, "screenMode": 3,
      "encoding": 255, "termName": "ansi", "music": 0, "bpsRate": 9600,
      "autoDetectMultiPunter": false, "noStatus": true, "hidePopups": true, "yellowIsYellow": true,
      "noAspectCorrection": true, "forceLcf": true, "lfExpand": true, "dlDir": "/downloads",
      "ulDir": "/uploads", "logFile": "audit.log", "appendLogFile": false,
      "xferLogLevel": 6, "protocolLogLevel": 7, "ctermLogLevel": 5, "dataBits": 7,
      "stopBits": 2, "parity": 2, "flowControl": 2,
      "localEcho": 1, "telnetNoBinary": true, "telnetForceBinary": true, "deferTelnetNegotiation": true,
      "tlsTrustWebPki": false, "tlsTrustedCert": "server.pem",
      "tlsClientCert": "client.pem", "tlsClientKey": "client.key",
      "tlsPskIdentity": "identity", "tlsPsk": "secret", "tlsPskVersion": 1,
      "sftpPublicKey": true, "sshAllowAes128Cbc": true,
      "sshAcceptEarlyData": true
    }
    for (key in changes.keys) d[key] = changes[key]
    var app = SettingsTestApp.new([])
    check_(BbsEditor.update_(app, b, d, true) && (Menu.saveDefaults() == null),
        "save every editable connection default")
    check_(Menu.load(null) == null, "reload defaults")
    var actual = BbsEditor.draft_(Menu.defaults)
    for (key in changes.keys) check_(actual[key] == changes[key],
        "default did not persist: %(key)")
    var entry = Menu.create("Inherited")
    actual = BbsEditor.draft_(entry)
    for (key in changes.keys) check_(actual[key] == changes[key],
        "new entry did not inherit: %(key)")
    check_((entry.delete() == null), "discard inherited test entry")
  }
  static testAutodetect_() {
    var p = Menu.defaults.copy()
    p.addr = "localhost"
    p.port = 2323
    p.user = "Regular"
    p.password = "saved"
    p.sshAcceptEarlyData = true
    var d = BbsEditor.draft_(p)
    var app = SettingsTestApp.new([row_("Autodetect"), cancel_])
    var row = BbsEditor.rows_(app, p, d, false).where {|r| r[3][0] == "Connection Type" }.toList[0]
    row[1].call()
    check_(app.remaining == 0 && BbsEditor.sameDraft_(d, BbsEditor.draft_(p)),
        "cancelling port selection leaves the entry alone")
    check_(!BbsEditor.connectionChoices_(true).any {|r| r[1] == "Autodetect" },
        "autodetect cannot be saved as a default")
    d["sshAllowAes128Cbc"] = true
    BbsEditor.applyDetection_(d, 9923, ConnType.telnet, true, null)
    check_(d["connType"] == ConnType.telnet && d["port"] == 9923 &&
        d["telnetForceBinary"], "nonstandard Telnet port and forced binary")
    BbsEditor.applyDetection_(d, 9923, ConnType.telnet, false, null)
    check_(!d["telnetForceBinary"], "successful negotiation clears force")
    for (kind in [ConnType.telnets, ConnType.wsTelnet, ConnType.wssTelnet]) {
      BbsEditor.applyDetection_(d, 10001, kind, true, null)
      check_(d["connType"] == kind && d["port"] == 10001 && d["telnetForceBinary"],
          "wrapped Telnet keeps the selected port and binary result")
      BbsEditor.applyDetection_(d, 10001, kind, false, null)
      check_(!d["telnetForceBinary"], "wrapped Telnet clears forced binary on both acknowledgements")
    }
    check_(d["sshAllowAes128Cbc"], "Telnet leaves SSH settings alone")
    BbsEditor.applyDetection_(d, 2222, ConnType.ssh, null, null)
    check_(d["sshAllowAes128Cbc"], "inconclusive handshake keeps cipher setting")
    BbsEditor.applyDetection_(d, 2222, ConnType.ssh, null, false)
    check_(!d["sshAllowAes128Cbc"], "modern cipher clears legacy support without login")
    check_(d["sshAcceptEarlyData"] && d["port"] == 2222 &&
        d["user"] == "Regular" && d["password"] == "saved", "skipped SSH test")
    BbsEditor.applyDetection_(d, 2222, ConnType.ssh, false, true)
    check_(d["sshAllowAes128Cbc"], "legacy cipher required")
    check_(!d["sshAcceptEarlyData"], "compliant SSH server")
    BbsEditor.applyDetection_(d, 2222, ConnType.ssh, true, false)
    check_(d["sshAcceptEarlyData"], "early SSH data")

    var entry = Menu.create("SSH Login Test")
    var saved = entry.profile
    saved.addr = "localhost"
    saved.port = 2202
    saved.connType = ConnType.ssh
    saved.user = "Regular"
    saved.password = "local"
    saved.syspass = "other"
    var endpoint = saved.copy()
    var snapshot = BbsEditor.savedSsh_(entry)
    var draft = BbsEditor.draft_(entry)
    check_(BbsEditor.canUseSshLogin_(snapshot, draft, endpoint), "matching SSH endpoint")
    var login = BbsEditor.sshLogin_(SettingsTestApp.new([row_("Use saved")]), snapshot, entry.name, "Help")
    check_(login[0] == "Regular" && login[1] == "local" && login[2], "selected saved login")
    login = BbsEditor.sshLogin_(SettingsTestApp.new([row_("Guest"), answer_("Guest"), answer_("")]), snapshot, entry.name, "Help")
    check_(login[0] == "Guest" && login[1] == "" && !login[2], "Guest never uses saved credentials")
    check_(BbsEditor.sshLogin_(SettingsTestApp.new([cancel_]), snapshot, entry.name, "Help") == null, "cancel login choice")
    endpoint.port = 2203
    check_(!BbsEditor.canUseSshLogin_(snapshot, draft, endpoint), "different SSH port")
    endpoint.port = 2202
    endpoint.addr = "other"
    saved.addr = "other"
    check_(!BbsEditor.canUseSshLogin_(snapshot, draft, endpoint), "different SSH host")
    endpoint.addr = "localhost"
    draft["user"] = "Another"
    check_(!BbsEditor.canUseSshLogin_(snapshot, draft, endpoint), "different SSH account")
    snapshot.passwordRef = "stale"
    var linked = SettingsTestApp.new([row_("Use saved")])
    check_(BbsEditor.sshLogin_(linked, snapshot, entry.name, "Help") == null && linked.alerts == 1,
        "a stale login link must not fall back to a local or system password")
    check_((entry.delete() == null), "discard SSH login fixture")
  }
  static testAddressFamily_() {
    check_(Menu.defaults.addressFamily == AddressFamily.unspec,
        "factory defaults must use only the preferred address")
    var names = ["As per DNS", "IPv4 only", "IPv6 only", "Happy Eyeballs"]
    var b = Menu.create("Address Family Test")
    check_(b.profile.addressFamily == AddressFamily.unspec, "new entry uses DNS by default")
    for (choice in [AddressFamily.happyEyeballs, AddressFamily.unspec]) {
      var app = SettingsTestApp.new([Fn.new {|pane|
        select_(pane, "Connection Options")
        check_(list_(pane).selectedItem.startsWith("Connection Options"), "keep the parent selection")
        pane.handle(KeyEvent.new(Key.escape))
      }, Fn.new {|pane|
        check_(pane.helpText.contains("Address Family") && !pane.helpText.contains("Screen Mode"),
            "connection help only lists this group's fields")
        var bounds = pane.bounds
        select_(pane, "Address Family")
        check_(pane.bounds == bounds && list_(pane).innerWidth >= 20 + "Happy Eyeballs".count,
            "connection options fit every address family without moving")
        pane.handle(KeyEvent.new(Key.left))
      }, Fn.new {|pane|
        var items = list_(pane).items
        check_(items.count == 4, "four address-family choices")
        for (i in 0...names.count) check_(items[i] == names[i],
            "address-family choice order")
        select_(pane, names[choice])
      }])
      check_(BbsEditor.edit(app, b, false, false) && app.remaining == 0 &&
          b.profile.addressFamily == choice, "address-family UI applies selected mode")
      check_(Menu.load(null) == null, "reload address-family UI choice")
      for (entry in Menu.entries) if (entry.name == "Address Family Test") b = entry
      check_(b.profile.addressFamily == choice, "address-family UI choice persists")
    }
    check_((b.delete() == null), "discard address-family test entry")
  }
  static testCTermLog_() {
    var b = Menu.defaults
    var d = BbsEditor.draft_(b)
    var log = stableRows_()
    var editLevel = log.call("CTerm Log Level")
    var app = SettingsTestApp.new([
      editLevel, row_("Emergency"),
      Fn.new {|pane|
        for (example in ["retries", "Telnet", "glyphs", "memory"]) {
          check_(pane.helpText.contains(example), "log configuration help covers %(example)")
        }
        editLevel.call(pane)
      }, Fn.new {|pane|
        check_(pane.helpText.contains("Unicode") && pane.helpText.contains("initial level"),
            "saved CTerm level explains diagnostics and scope")
        select_(pane, "Debug")
      }, log.call(null)
    ])
    BbsEditor.editLog_(app, d, Fn.new { b.ctermLogLevel = d["ctermLogLevel"] })
    check_(app.remaining == 0 && b.ctermLogLevel == 7,
        "CTerm log submenu must apply the accepted level immediately")
    check_((Menu.saveDefaults() == null) && Menu.load(null) == null && Menu.defaults.ctermLogLevel == 7,
        "CTerm log submenu value must persist")
  }
  static testConnectedMenu_() {
    var names = SettingsMenu.rows(true).map {|row| row[1] }.toList
    check_(names.join(",") == "Default Connection Settings,Program Settings,Appearance,Information",
        "connected settings groups")
    var connected = SettingsTestApp.new([Fn.new {|pane|
      var list = list_(pane)
      for (label in names) {
        var text = list.formatItem(label, list.innerWidth)
        check_(text.startsWith(label + " ") && text.endsWith(">") && text.count == list.innerWidth,
            "connected settings marker for %(label)")
        var narrow = list.formatItem(label, 16)
        check_(narrow.count == 16 && narrow.endsWith(" >"), "narrow settings marker for %(label)")
      }
      list.selected = list.items.indexOf("Appearance")
      list.handle(KeyEvent.new(Key.right))
    }, Fn.new {|pane|
      check_(!pane.helpText.contains("Amiga Font Management") && pane.helpText.contains("Themes"),
          "connected appearance help")
      check_(!list_(pane).items.contains("Amiga Font Management"), "connected appearance restrictions")
    }, cancel_])
    check_(!SettingsMenu.run(connected, true) && connected.remaining == 0, "close connected appearance")
    var app = SettingsTestApp.new([Fn.new {|pane|
      var list = list_(pane)
      check_(list.selected == 0 && list.items[0].startsWith("Main Interface"),
          "Program Settings must open on Main Interface")
      check_(!pane.helpText.contains("Startup Screen Mode"), "show only top-level help")
      select_(pane, "Display")
    }, Fn.new {|pane|
      check_(pane.helpText.contains("Startup Screen Mode") && !pane.helpText.contains("Custom Screen Mode"),
          "display help matches the connected settings")
      check_(pane.helpText.contains("Blocky") && pane.helpText.indexOf("Blocky") < pane.helpText.indexOf("Enter selects"),
          "scaling choices appear before navigation")
      for (label in list_(pane).items) {
        check_(!label.startsWith("Custom Screen Mode"),
            "connected program settings must omit custom geometry")
      }
    }, row_("Directory & Passwords"), Fn.new {|pane|
      check_(list_(pane).items.contains("Web Lists") && !list_(pane).items.contains("List Encryption"),
          "connected directory settings")
      check_(!pane.helpText.contains("List Encryption"), "connected directory help")
    }, cancel_])
    check_(!SettingsMenu.program_(app, true) && app.remaining == 0, "cancel must not change settings")
  }
  static testTlsPairs_() {
    var b = Menu.defaults
    var app = null
    app = SettingsTestApp.new([Fn.new {|pane|
      check_(!list_(pane).items.any {|label| label.startsWith("Name") || label.startsWith("Wren Scripts") },
          "defaults omit entry-only fields")
      select_(pane, "TLS Security")
      check_(b.tlsPskIdentity == "", "first PSK edit must reach working entry")
      check_(app.alerts == 0, "paired fields must be editable one at a time")
      pane.handle(KeyEvent.new(Key.escape))
      check_(app.modalStack.indexOf(pane) >= 0 && app.alerts == 1,
          "an incomplete PSK pair must keep the editor open")
      pane.handle(KeyEvent.new(Key.right))
      pane.handle(KeyEvent.new(Key.escape))
    }, Fn.new {|pane|
      select_(pane, "TLS PSK Identity")
      pane.handle(KeyEvent.new(Key.escape))
    }, answer_(""), Fn.new {|pane|
      check_(list_(pane).selectedItem.startsWith("TLS PSK Identity"), "restore the last TLS field")
      select_(pane, "TLS PSK (Text)")
      pane.handle(KeyEvent.new(Key.escape))
    }, answer_("")])
    check_(BbsEditor.edit(app, b, true, false) &&
        b.tlsPskIdentity == "" && b.tlsPsk == "", "completed PSK clear must save")
    check_(app.remaining == 0, "TLS field actions consumed")
  }
  static testInputLimits_() {
    var tooLong = (0...16).map {|i| "é" }.join()
    var app = SettingsTestApp.new([answer_(tooLong), answer_("valid")])
    var result = MenuUi.promptBytes(app, "Username", "Username", "", 30,
        false, null)
    check_(result == "valid" && app.alerts == 1 && app.remaining == 0,
        "bounded fields must reject UTF-8 byte overflow without aborting")
    app = SettingsTestApp.new([answer_(tooLong), answer_(null)])
    check_(MenuUi.promptBytes(app, "Username", "Username", "", 30,
        false, null) == null && app.alerts == 1,
        "invalid byte-length input must remain cancellable")
    var decomposed = (0...15).map {|i| "e\u0301" }.join()
    app = SettingsTestApp.new([answer_(decomposed)])
    check_(MenuUi.promptBytes(app, "Username", "Username", "", 30,
        false, null) == decomposed && app.alerts == 0,
        "byte limits must use the same NFC normalization as the setter")
  }
  static testFileLocations_() {
    var s = Menu.settings
    var original = s.listPath
    s.listPath = original + ".alternate"
    check_((s.apply() == null), "switch personal list")
    check_(Menu.fileLocations["personalList"] == s.listPath,
        "file locations must show the active personal list")
    s.listPath = original
    check_((s.apply() == null), "restore personal list")
  }
  static testLicenses_() {
    var notices = Menu.licenses
    var seen = {}
    for (notice in notices) {
      check_(notice.count == 2 && notice[1].count > 200,
          "license entries contain a name and full notice")
      check_(!seen.containsKey(notice[0]), "unique license names")
      seen[notice[0]] = notice[1]

      var pane = Help.new(notice[0], SettingsMenu.licenseBody_(notice[1]))
      pane.literal = true
      var original = Popup.splitHardLines_(notice[1]).map {|line|
        return line.replace(" ", "").replace("\t", "").replace("\f", "")
      }.join()
      for (width in [35, 73]) {
        var rows = pane.wrappedLines_(width)
        var displayed = rows.map {|row|
          var text = row.runs[0].text
          check_(Screen.textWidth(text, 0) <= width, "%(notice[0]) fits %(width) cells")
          return text.replace(" ", "")
        }.join()
        check_(displayed == original, "%(notice[0]) retains all text at %(width) cells")
      }
    }
    check_(seen["Wren (MIT)"].contains("Robert Nystrom") &&
        seen["Wren (MIT)"].endsWith("OTHER DEALINGS IN THE\nSOFTWARE.\n"),
        "embedded MIT notice includes attribution and final terms")
    check_(seen["libretro API (MIT)"].contains("2010-2023 The RetroArch team") &&
        seen["libretro API (MIT)"].contains("OTHER DEALINGS IN THE SOFTWARE."),
        "libretro header attribution and terms")
    check_(seen["Unicode data (Unicode License v3)"].contains("Unicode, Inc.") &&
        seen["UNSCII (Public domain)"].contains("unscii-16-full"),
        "embedded Unicode and UNSCII notices")
    var emoji = seen["SyncTERM Emoji (SIL OFL 1.1)"]
    check_(emoji.contains("Copyright 2013 Google LLC") &&
        emoji.contains("Copyright 2022 Google Inc.") &&
        emoji.contains("Noto Color Emoji 2.057") &&
        emoji.endsWith("OTHER DEALINGS IN THE FONT SOFTWARE.\n"),
        "emoji notice retains both source copyrights and complete OFL")
    var hasFont = false
    for (row in Menu.buildOptions) {
      if (row[1] == "Unifont (SyncTERM Unicode)") hasFont = row[2]
    }
    var fontName = "SyncTERM Unicode (SIL OFL 1.1)"
    check_(seen.containsKey(fontName) == hasFont,
        "OFL notice is present exactly when the font is built")
    if (hasFont) {
      var text = seen[fontName]
      check_(text.contains("Ælla Chiana Moskopp") &&
          text.contains("SIL OPEN FONT LICENSE Version 1.1") &&
          text.endsWith("OTHER DEALINGS IN THE FONT SOFTWARE.\n"),
          "font notice retains upstream copyright and complete OFL")
    }
    notices[0][1] = "changed"
    notices.clear()
    check_(Menu.licenses[0][1].contains("Copyright (c) 2026 Stephen Hurd"),
        "mutating a returned catalog cannot change embedded notices")
    for (connected in [false, true]) {
      var app = null
      app = SettingsTestApp.new([
        row_("Information"), row_("Licenses"),
        row_(connected && hasFont ? fontName : "Wren (MIT)"),
        Fn.new {|pane|
          check_(app.modalStack[-2].title == "Licenses",
              "license picker stays mounted beneath the notice")
          check_(pane.literal && !pane.preformatted,
              "license viewer uses literal wrapped text")
          if (pane.title == "Wren (MIT)") {
            var lines = pane.wrappedLines_(73)
            check_(lines[5].runs[0].text.startsWith("copy of this software") &&
                lines[-2].runs[0].text.endsWith("IN THE SOFTWARE."),
                "MIT prose flows across source breaks at the viewer width")
            lines = pane.wrappedLines_(35)
            check_(lines[7].runs[0].text == "a copy of this software and",
                "MIT prose reflows in a narrow viewer")
          }
          pane.handle(KeyEvent.new(Key.end))
          check_(pane.scrollTop > 0, "license viewer reaches final terms")
          pane.handle(KeyEvent.new(Key.home))
          check_(pane.scrollTop == 0, "license viewer returns to copyright")
          pane.handle(KeyEvent.new(Key.escape))
        }, cancel_, cancel_, cancel_
      ])
      check_(!SettingsMenu.run(app, connected) && app.remaining == 0 &&
          app.alerts == 0, "licenses work in offline and connected settings")
    }
    var bsd = SettingsMenu.licenseBody_(seen["ZMODEM (BSD 2-Clause)"])
    check_(bsd.contains("Rob Swindell\nCopyright") &&
        bsd.contains("Stephen Hurd\nAll rights reserved.\n\n") &&
        bsd.contains("copyright notice, this list") &&
        bsd.contains("disclaimer.\n2. Redistributions"),
        "BSD clauses reflow within each item and retain attribution lines")
    var ofl = SettingsMenu.licenseBody_(emoji)
    check_(ofl.contains("PREAMBLE\nThe goals") &&
        ofl.contains("Copyright 2013 Google LLC\nCopyright 2022 Google Inc.") &&
        ofl.contains("components, in Original or Modified Versions"),
        "font notice keeps headings and copyright lines separate from prose")
  }

  static inspectEncryption_(title, canChange) {
    var app = SettingsTestApp.new([Fn.new {|pane|
      check_(pane.title == title, "encryption title")
      check_(list_(pane).items.contains("Change Password") == canChange,
          "password action visibility")
    }])
    check_(!SettingsMenu.encryption_(app) && app.remaining == 0,
        "cancelling encryption leaves list unchanged")
  }

  static testEncryption_() {
    inspectEncryption_("Not Encrypted", false)
    if (!Menu.encryptionAvailable) return
    for (choice in [["Encrypt Using ChaCha20", 7, 256],
        ["Encrypt Using AES-128", 6, 128], ["Encrypt Using AES-256", 6, 256]]) {
      var actions = [row_(choice[0])]
      if (Menu.encryptionInfo.algorithm == 0) actions.add(answer_("audit password"))
      var app = SettingsTestApp.new(actions)
      check_(SettingsMenu.encryption_(app) && app.alerts == 0 &&
          Menu.encryptionInfo.algorithm == choice[1] &&
          Menu.encryptionInfo.keyBits == choice[2], "encryption choice: %(choice[0])")
    }
    var retained = Menu.encryptionInfo
    var cancel = SettingsTestApp.new([row_("Change Password"), answer_(null)])
    check_(!SettingsMenu.encryption_(cancel) && cancel.remaining == 0 &&
        Menu.encryptionInfo.algorithm == retained.algorithm,
        "cancel password change")
    var app = SettingsTestApp.new([row_("Change Password"), answer_("new password")])
    check_(SettingsMenu.encryption_(app) && app.alerts == 0, "change list password")
    SettingsMenu.begin()
    app = SettingsTestApp.new([row_("Directory & Passwords"), row_("List Encryption"),
        row_("Decrypt"), cancel_, cancel_])
    check_(SettingsMenu.program_(app, false) && Menu.encryptionInfo.algorithm == 0 &&
        SettingsMenu.passwordChanged && SettingsMenu.directoryPassword == null &&
        app.remaining == 0, "decrypt list through Program Settings")
  }
  static testInvalidNames_() {
    var app = SettingsTestApp.new([answer_("\u00a0Font")])
    var count = Menu.fonts.count
    check_(!SettingsMenu.addFont_(app, Menu.fonts, count) &&
        Menu.fonts.count == count && app.alerts == 1,
        "invalid Unicode font name must report an error without aborting")
    app = SettingsTestApp.new([answer_("\u00a0Sort"), cancel_])
    count = Menu.sortProfiles.count
    SortProfiles.new_(app, count)
    check_(Menu.sortProfiles.count == count && app.alerts == 1,
        "invalid Unicode sort name must report an error without aborting")
  }
  static testLongFontName_() {
    var name = (0...45).map {|i| "é" }.join()
    var font = Menu.createFont(name, 0)
    check_(font != null, "create a valid long UTF-8 font name")
    var entry = Menu.create("Long Font")
    entry.profile.font = name
    check_((entry.save() == null) && Menu.load(null) == null, "persist a long font selection")
    var saved = null
    for (bbs in Menu.entries) if (bbs.name == "Long Font") saved = bbs
    check_(saved != null && saved.profile.font == name, "long font selection round trip")
    check_((saved.delete() == null) && (font.delete() == null) && (Menu.saveFonts() == null), "discard long font fixtures")
  }
  static testThemeFilenames_() {
    var document = Menu.newThemeDocument()
    for (entry in [["é.ini", "é.ini"], ["界.INI", "界.INI"],
        ["Thème", "Thème.ini"]]) {
      var app = SettingsTestApp.new([answer_(entry[0])])
      check_(ThemeEditor.filename_(app, document) == entry[1],
          "theme filename must preserve its UTF-8 basename and existing extension")
    }
  }
}
