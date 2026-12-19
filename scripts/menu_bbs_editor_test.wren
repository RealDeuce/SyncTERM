// Menu-VM self-tests for per-entry Wren script configuration.

import "syncterm" for Key, KeyEvent, TLSVersion, ScreenMode, GraphicsMode
import "syncterm_menu" for Menu
import "menu_bbs_editor" for BbsEditor, EditorPane, ScriptListPane

class FakeApp {
  construct new() { _popped = 0 }
  popModal() { _popped = _popped + 1 }
  popped { _popped }
}

class MenuTest {
  // Read-only subset for the isolated audit host, which has no list paths.
  static runHelpers() {
    __pass = 0
    __fail = 0
    testMoveCommit_()
    testMoveCancel_()
    testDelete_()
    testEditorClear_()
    testDiscovery_()
    testSkyPixSettings_()
    testBigSettings_()
    testC64Bank_()
    testPaletteChanges_()
    return [__pass, __fail]
  }

  static run() {
    __pass = 0
    __fail = 0
    System.print("=== menu_bbs_editor self-test starting ===")

    testMoveCommit_()
    testMoveCancel_()
    testDelete_()
    testEditorClear_()
    testDiscovery_()
    testSkyPixSettings_()
    testBigSettings_()
    testC64Bank_()
    testPaletteChanges_()
    testDefaultsRejectScripts_()
    testEditorScripts_()
    testPersistence_()

    var total = __pass + __fail
    System.print("=== menu_bbs_editor: %(total) tests, %(__pass) pass, " +
        "%(__fail) fail ===")
    return [__pass, __fail]
  }

  static check_(ok, label) {
    if (ok) {
      __pass = __pass + 1
    } else {
      __fail = __fail + 1
      System.print("  FAIL %(label)")
    }
  }

  static same_(left, right) {
    if (left.count != right.count) return false
    for (i in 0...left.count) {
      if (left[i] != right[i]) return false
    }
    return true
  }

  static pane_(scripts, changes) {
    return ScriptListPane.new(FakeApp.new(), scripts,
        Fn.new { changes[0] = changes[0] + 1 })
  }

  static testPaletteChanges_() {
    var custom = [0xffffff, 0xff0000, 0x00ff00, 0x123456]
    var d = {"graphics": GraphicsMode.igs221, "screenMode": ScreenMode.atariSt80x25,
        "encoding": 28, "font": "Atari ST", "palette": custom}
    var copy = BbsEditor.copyDraft_(d)
    BbsEditor.changeScreen_(copy, ScreenMode.atariSt80x25Mono)
    check_(copy["palette"].count == 0 && d["palette"].count == 4,
        "Changing a copy to ST mono clears only the copy's palette")
    BbsEditor.changeScreen_(d, ScreenMode.atariSt80x25)
    check_(same_(d["palette"], custom), "Selecting the current mode keeps the palette")
    BbsEditor.changeScreen_(d, ScreenMode.c80x25)
    d["palette"] = custom
    BbsEditor.changeScreen_(d, ScreenMode.c80x50)
    check_(same_(d["palette"], custom), "Modes sharing a default palette retain custom colours")
    BbsEditor.changeScreen_(d, ScreenMode.c64)
    check_(d["palette"].count == 0, "Different palettes of the same size reset custom colours")
    d["palette"] = custom
    BbsEditor.changeGraphics_(d, GraphicsMode.igs221)
    check_(d["palette"].count == 0, "A graphics preset also changes the palette")
  }

  static testC64Bank_() {
    var d = {"graphics": 0, "screenMode": 1, "encoding": 0}
    BbsEditor.changeScreen_(d, 17)
    check_(d["encoding"] == 24 && d["font"] == Menu.fontsCatalog[32][1],
        "C64 starts in uppercase/graphics")
    BbsEditor.changeEncoding_(d, 25)
    BbsEditor.changeScreen_(d, 17)
    check_(d["encoding"] == 25 && d["font"] == Menu.fontsCatalog[33][1],
        "C64 keeps an explicitly selected lowercase bank")
  }

  static testBigSettings_() {
    var d = {"graphics": 0, "screenMode": 27, "encoding": 28,
        "font": Menu.fontsCatalog[44][1], "noStatus": true}
    BbsEditor.changeGraphics_(d, 6)
    check_(d["graphics"] == 6 && d["screenMode"] == 23 &&
        d["encoding"] == 0 && d["font"] == Menu.fontsCatalog[0][1],
        "BIG starts with EGA, CP437 and original IBM font")
    for (mode in [32, 23, 4]) {
      BbsEditor.changeScreen_(d, mode)
      BbsEditor.changeEncoding_(d, 255)
      check_(d["graphics"] == 6 && d["screenMode"] == mode &&
          d["encoding"] == 255 && d["font"] == Menu.fontsCatalog[0][1],
          "BIG keeps its supported initial modes and UTF-8")
      BbsEditor.changeEncoding_(d, 0)
      check_(d["graphics"] == 6 && d["encoding"] == 0,
          "BIG retains CP437")
    }
    BbsEditor.changeScreen_(d, 24)
    check_(d["graphics"] == 0 && d["screenMode"] == 24,
        "A screen outside BIG modes selects ordinary emulation")
    BbsEditor.changeGraphics_(d, 6)
    BbsEditor.changeEncoding_(d, 12)
    check_(d["graphics"] == 0 && d["encoding"] == 12,
        "Another codepage selects ordinary emulation")
    BbsEditor.changeGraphics_(d, 6)
    BbsEditor.changeFont_(d, Menu.fontsCatalog[1][1])
    check_(d["graphics"] == 0, "Another console font leaves BIG")
  }

  static testSkyPixSettings_() {
    for (variant in [3, 4]) {
      var d = {"graphics": variant, "screenMode": 0, "encoding": 0, "amigaFont": "Ruby.font", "amigaFontSize": 12}
      d["graphics"] = variant
      BbsEditor.changeScreen_(d, 3)
      BbsEditor.changeEncoding_(d, 255)
      check_(d["graphics"] == variant && d["screenMode"] == 3 && d["encoding"] == 255,
          "SkyPix screen and encoding remain configurable")
      check_(d["amigaFont"] == "Ruby.font" && d["amigaFontSize"] == 12,
          "SkyPix font survives independent screen and encoding edits")
    }
  }

  static testMoveCommit_() {
    var scripts = ["alpha", "beta", "gamma"]
    var changes = [0]
    var pane = pane_(scripts, changes)
    pane.selected = 1
    pane.handle(KeyEvent.new(Key.enter))
    var tagged = pane.moving && pane.tagged.count == 1 &&
        pane.tagged[0] == 1
    pane.handle(KeyEvent.new(Key.down))
    pane.handle(KeyEvent.new(Key.enter))
    check_(tagged && !pane.moving &&
           same_(scripts, ["alpha", "gamma", "beta"]) &&
           changes[0] == 1,
           "ScriptListPane: Enter tags and arrows move in stored order")
  }

  static testMoveCancel_() {
    var scripts = ["alpha", "beta", "gamma"]
    var changes = [0]
    var pane = pane_(scripts, changes)
    pane.selected = 1
    pane.handle(KeyEvent.new(Key.enter))
    pane.handle(KeyEvent.new(Key.up))
    pane.handle(KeyEvent.new(Key.escape))
    check_(!pane.moving && pane.selected == 1 &&
           same_(scripts, ["alpha", "beta", "gamma"]) && changes[0] == 0,
           "ScriptListPane: Escape restores the pre-move order")
  }

  static testDelete_() {
    var scripts = ["alpha", "beta"]
    var changes = [0]
    var pane = pane_(scripts, changes)
    var oldHeight = pane.bounds.h
    pane.selected = 0
    pane.handle(KeyEvent.new(Key.delete))
    check_(same_(scripts, ["beta"]) && changes[0] == 1 &&
           pane.bounds.h == oldHeight - 1,
           "ScriptListPane: Delete removes the script and refits the pane")
  }

  static testEditorClear_() {
    var clears = [0]
    var pane = EditorPane.new()
    pane.onClear = Fn.new { clears[0] = clears[0] + 1 }
    var handled = pane.handle(KeyEvent.new(Key.delete))
    check_(handled && clears[0] == 1,
           "EditorPane: Delete invokes the selected row's clear action")
  }

  static testDiscovery_() {
    var modules = Menu.scriptModules
    modules.add("__catalog_mutation_test")
    var fresh = Menu.scriptModules
    check_(fresh.indexOf("__catalog_mutation_test") < 0 &&
           fresh.indexOf("syncterm_menu") < 0 &&
           fresh.indexOf("syncterm_picker") < 0 &&
           fresh.indexOf("picker_bootstrap") < 0 &&
           Menu.wrenScriptsMaxLength == 1023,
           "Menu.scriptModules: returns a fresh catalog without reserved VMs")
  }

  static testDefaultsRejectScripts_() {
    var loaded = Menu.load(null) == null
    var defaults = loaded ? Menu.defaults : null
    var fiber = Fiber.new {
      defaults.wrenScripts = ["user_script"]
    }
    if (defaults != null) fiber.try()
    check_(defaults != null && fiber.error != null &&
           defaults.wrenScripts.count == 0,
           "Profile.wrenScripts: defaults reject per-entry scripts")
  }

  static testEditorScripts_() {
    if (Menu.load(null) != null) {
      check_(false, "per-entry scripts: load")
      return
    }
    var app = FakeApp.new()
    var defaults = Menu.defaults
    var draft = BbsEditor.draft_(defaults)
    var rows = BbsEditor.rows_(app, defaults, draft, true)
    var scriptRows = rows.where {|row| row[0].startsWith("Wren Scripts") }.toList
    check_(scriptRows.count == 0, "defaults editor: scripts are omitted")

    for (mode in [ScreenMode.vic20, ScreenMode.c64, ScreenMode.c128_40, ScreenMode.c128_80]) {
      BbsEditor.changeScreen_(draft, mode)
      rows = BbsEditor.rows_(app, defaults, draft, true)
      var labels = rows.map {|row| row[3][0] }.toList
      var bg = rows[labels.indexOf("Background Colour")][3]
      var name = mode == ScreenMode.vic20 ? "Light Orange" : mode == ScreenMode.c128_80 ? "Light Blue" : "Brown"
      check_(bg[5] == "Black" && bg[6].count == 16 && bg[6][9] == name,
          "Commodore background choices match screen mode %(mode)")
      check_(labels.contains("Detect Multi-Punter"), "Multi-Punter label fits the entry editor")
    }
    BbsEditor.changeGraphics_(draft, GraphicsMode.turbo56k)
    rows = BbsEditor.rows_(app, defaults, draft, true)
    check_(!rows.any {|row| row[3][0] == "Background Colour" }, "Turbo56K controls its own background")

    var entry = Menu.create("Empty Scripts Test")
    var profile = entry.profile
    draft = BbsEditor.draft_(entry)
    rows = BbsEditor.rows_(app, entry, draft, false)
    scriptRows = rows.where {|row| row[0].startsWith("Wren Scripts") }.toList
    check_(profile.wrenScripts.count == 0 && scriptRows.count == 1 &&
           scriptRows[0][0].endsWith("None"),
           "entry editor: an empty script list is shown as None")
    draft["comment"] = "edited without adding scripts"
    check_(BbsEditor.update_(app, entry, draft, false) &&
           profile.wrenScripts.count == 0 && (entry.save() == null),
           "entry editor: other edits keep scripts empty")
    check_((entry.delete() == null), "entry editor: remove test entry")
  }

  static testPersistence_() {
    var loaded = Menu.load(null) == null
    var entry = loaded ? Menu.create("Wren Script Test") : null
    var created = entry != null
    var assigned = false
    var saved = false
    if (created) {
      entry.profile.wrenScripts = ["ui_list", "menu_bbs_editor", "ui_list"]
      entry.profile.commodoreBackground = 15
      entry.profile.tlsTrustWebPki = false
      entry.profile.tlsTrustedCert = "/tls/bbs.pem"
      entry.profile.tlsClientCert = "/tls/client.pem"
      entry.profile.tlsClientKey = "/tls/client.key"
      entry.profile.tlsPskIdentity = "test identity"
      entry.profile.tlsPsk = "test shared secret"
      entry.profile.tlsPskVersion = TLSVersion.tls12
      entry.profile.tlsVersionFloor = TLSVersion.tls13
      assigned = same_(entry.profile.wrenScripts, ["ui_list", "menu_bbs_editor"]) &&
          entry.profile.tlsTrustedCert == "/tls/bbs.pem" &&
          entry.profile.tlsClientCert == "/tls/client.pem" &&
          entry.profile.tlsClientKey == "/tls/client.key" &&
          entry.profile.tlsPskIdentity == "test identity" &&
          entry.profile.tlsPsk == "test shared secret" &&
          entry.profile.tlsPskVersion == TLSVersion.tls12 &&
          entry.profile.tlsVersionFloor == TLSVersion.tls13
      saved = (entry.save() == null)
    }

    var reloaded = created && assigned && saved &&
        Menu.load(null) == null
    var found = null
    if (reloaded) {
      for (candidate in Menu.entries) {
        if (candidate.name == "Wren Script Test") found = candidate
      }
    }
    var retained = found != null && same_(found.profile.wrenScripts,
        ["ui_list", "menu_bbs_editor"]) && !found.profile.tlsTrustWebPki &&
        found.profile.commodoreBackground == 15 &&
        found.profile.tlsTrustedCert == "/tls/bbs.pem" &&
        found.profile.tlsClientCert == "/tls/client.pem" &&
        found.profile.tlsClientKey == "/tls/client.key" &&
        found.profile.tlsPskIdentity == "test identity" &&
        found.profile.tlsPsk == "test shared secret" &&
        found.profile.tlsPskVersion == TLSVersion.tls12 &&
        found.profile.tlsVersionFloor == TLSVersion.tls13
    if (!(loaded && created && assigned && saved && reloaded && retained)) {
      System.print("  persistence state: loaded=%(loaded), " +
          "created=%(created), assigned=%(assigned), saved=%(saved), " +
          "reloaded=%(reloaded), found=%(found != null), " +
          "scripts=%(found == null ? [] : found.profile.wrenScripts)")
    }
    if (found != null) (found.delete() == null)
    check_(loaded && created && assigned && saved && reloaded && retained,
           "BBS TLS and Wren settings survive save and reload")
  }
}
