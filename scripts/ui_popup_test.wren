// Self-tests for ui_popup.  Use a fake "app" that records modal
// pushes and pops without running drainOnce_ — gives us synchronous
// observation of popup state transitions without spinning the event
// loop.

import "ui_widget" for Rect, Container
import "ui_popup"  for Alert, Confirm, Prompt, LinePrompt, Find, Popup,
                       PopStatus
import "ui_help" for Help
import "ui_style" for Style, Theme
import "menu_ui" for MenuUi, ModalPane, StandaloneChoice
import "syncterm"  for KeyEvent, Key, Screen

class FakeApp {
  construct new() {
    _stack = []
    _theme = Theme.default
  }
  modalStack { _stack }
  modalTop { _stack.count == 0 ? null : _stack[-1] }
  effectiveTheme { _theme }
  theme=(value) { _theme = value }
  markDirty() {}
  pushModal(w) {
    w.parent = this
    _stack.add(w)
    return w
  }
  popModal() {
    if (_stack.count == 0) return null
    var w = _stack.removeAt(-1)
    w.parent = null
    return w
  }
  // Synchronous "modal": push, let caller drive handle() directly,
  // pop is widget-driven.  Returns the widget so tests can inspect it.
  modal(w) {
    pushModal(w)
    return w
  }
}

class EscapeFakeApp is FakeApp {
  construct new() {
    super()
    _last = null
  }

  last { _last }

  modal(w) {
    _last = w
    pushModal(w)
    w.handle(KeyEvent.new(Key.escape))
    return w
  }
}

class CommandFakeApp is FakeApp {
  construct new(key, selected) {
    super()
    _key = key
    _selected = selected
  }

  modal(w) {
    pushModal(w)
    w.children[0].selected = _selected
    var event = KeyEvent.new(_key)
    w.handle(event)
    return w
  }
}

class UiPopupTest {
  static run() {
    __pass = 0
    __fail = 0
    System.print("=== ui_popup self-test starting ===")

    testSemanticFrameKinds_()
    testCenteredFramesAvoidMenuChrome_()
    testAlertConstruction_()
    testAlertTitledConstruction_()
    testAlertTitledSizingAvoidsCloseButton_()
    testAlertShowCarriesHelp_()
    testAlertEscDismisses_()
    testConfirmYes_()
    testConfirmNo_()
    testConfirmEnterIsYes_()
    testConfirmEscIsNo_()
    testConfirmShowCarriesHelp_()
    testConfirmUnrecognizedKeyDoesNotDismiss_()
    testPromptConstruction_()
    testPromptLongInitialShowsEnd_()
    testPromptSizesForInput_()
    testPromptEnterReturnsValue_()
    testPromptEscReturnsNull_()
    testPromptForwardsTypingToInput_()
    testPromptMovementPreservesInitial_()
    testLinePromptLayout_()
    testPromptHelpButton_()
    testLinePromptEnterReturnsValue_()
    testLinePromptEscReturnsNull_()
    testFindReplacesPreviousQuery_()
    testMenuChoiceEscReturnsNull_()
    testMenuChoiceCarriesHelp_()
    testMenuChoiceCarriesKeyHints_()
    testMenuChoiceRunsCallbackBeforeDismiss_()
    testMenuCommandChoiceReturnsCommandAndRow_()
    testMenuCommandChoiceUsesCompactInsertDeleteHints_()
    testMenuCommandChoicePreemptsTypeahead_()
    testMenuCommandChoiceProtectsBlankRow_()
    testMenuCommandChoiceCompatibilityAliases_()
    testMenuPromptCarriesHelp_()
    testMenuPromptAvoidsDuplicateTitle_()
    testMenuPromptKeepsMinimumWidth_()
    testMenuPromptUsesFieldLength_()
    testStandaloneChoiceEscReturnsNull_()
    testStandaloneChoiceKeepsActionsVisible_()
    testStandaloneChoiceScrollsMessage_()
    testStandaloneChoicePagesList_()
    testStandaloneChoiceSingleActionNavigation_()
    testModalPaneEscDismisses_()
    testWrappingAscii_()
    testWrappingUnicode_()
    testBrowserAcceptAndCancel_()
    testBrowserHelpTracksSelection_()
    testBrowserRejectedAccept_()
    testBrowserCommandRestoresPreview_()

    var total = __pass + __fail
    System.print("=== ui_popup: %(total) tests, %(__pass) pass, %(__fail) fail ===")
    return [__pass, __fail]
  }

  // Requires the C fixture's synthetic double-width ASCII font in slot 255.
  static runSyntheticFontAudit() {
    __pass = 0
    __fail = 0
    testWrappingUsesPaintedFont_()
    testOverwideGlyphStaysIntact_()
    testStatusFitsUnicodeByCells_()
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

  static testBrowserAcceptAndCancel_() {
    var rows = [[10, "One"], [20, "Two"]]
    var app = CommandFakeApp.new(Key.enter, 1)
    var accepted = null
    var canceled = 0
    var result = MenuUi.browserChoice(app, "Browser", rows, 10,
        Fn.new {|v| "Help" }, Fn.new {|v| null },
        Fn.new {|v|
          accepted = v
          return true
        }, Fn.new { canceled = canceled + 1 })
    check_(result == 20 && accepted == 20 && canceled == 0 &&
        app.modalStack.count == 0,
        "browser acceptance returns mapped value without cancel callback")
    app = EscapeFakeApp.new()
    result = MenuUi.browserChoice(app, "Browser", rows, 10,
        Fn.new {|v| "Help" }, Fn.new {|v| null }, Fn.new {|v| true },
        Fn.new { canceled = canceled + 1 })
    check_(result == null && canceled == 1 && app.modalStack.count == 0,
        "browser Escape invokes cancellation once and removes pane")
  }

  static testBrowserHelpTracksSelection_() {
    var app = FakeApp.new()
    MenuUi.browserChoice(app, "Browser", [[10, "One"], [20, "Two"]], 10,
        Fn.new {|v| v == 10 ? "First" : null }, Fn.new {|v| null },
        Fn.new {|v| false }, Fn.new {})
    var pane = app.modalTop
    var first = pane.helpText == "First" && pane.keyHints[0][0] == "F1"
    pane.handle(KeyEvent.new(Key.down))
    check_(first && pane.helpText == null && !pane.keyHints.any {|h| h[0] == "F1" },
        "browser removes the F1 hint on a row without help")
  }

  static testBrowserRejectedAccept_() {
    var app = CommandFakeApp.new(Key.enter, 0)
    var canceled = false
    var result = MenuUi.browserChoice(app, "Browser", [[10, "Info"]], 10,
        Fn.new {|v| "Help" }, Fn.new {|v| null }, Fn.new {|v| false },
        Fn.new { canceled = true })
    check_(result == null && app.modalStack.count == 1 && !canceled,
        "browser rejected acceptance leaves its pane open")
    app.popModal()
  }

  static testBrowserCommandRestoresPreview_() {
    var app = CommandFakeApp.new(Key.f2, 1)
    var canceled = 0
    var commands = {}
    commands[Key.f2] = ["edit", false]
    var result = MenuUi.browserCommandChoice(app, "Browser",
        [[10, "One"], [20, "Two"]], 10, Fn.new {|v| "Help" },
        Fn.new {|v| null }, Fn.new {|v| true },
        Fn.new { canceled = canceled + 1 }, commands)
    check_(result[0] == "edit" && result[1] == 20 && canceled == 1 &&
        app.modalStack.count == 0,
        "browser direct command restores preview and returns mapped command")
  }

  static testWrappingAscii_() {
    var lines = Popup.wrap_("ab cd\r\nef\rg\n", 3)
    check_(lines.count == 5 && lines[0] == "ab" && lines[1] == "cd" &&
           lines[2] == "ef" && lines[3] == "g" && lines[4] == "",
           "wrapping preserves hard breaks including a trailing empty line")
  }

  static testWrappingUnicode_() {
    var lines = Popup.wrap_("\u00e9\u00e9", 1)
    check_(lines.count == 2 && lines[0] == "\u00e9" && lines[1] == "\u00e9",
           "one-cell wrapping keeps each CP437-representable Unicode glyph intact")
    lines = Popup.wrap_("\u2500\u2500", 2)
    check_(lines.count == 1 && lines[0] == "\u2500\u2500",
           "two box-drawing glyphs fit a two-cell line")
  }

  static wideTheme_() {
    return Theme.new({
      "default": Style.new(255, 0x07, 0xaaaaaa, 0x000000)
    }, Theme.default.glyphs)
  }

  static testWrappingUsesPaintedFont_() {
    var lines = Popup.wrap_("AAA", 4, 255)
    var narrow = Popup.centeredBounds_("AAAA", 0, 1, false, 0)
    var wide = Popup.centeredBounds_("AAAA", 0, 1, false, 255)
    var app = FakeApp.new()
    app.theme = wideTheme_()
    Alert.show(app, "AAAAAAAAAA")
    check_(lines.count == 2 && lines[0] == "AA" && lines[1] == "A" &&
        wide.w == narrow.w + 4 && app.modalTop.bounds.w == 24,
        "popup wrapping and sizing use the font that paints the message")
  }

  static testOverwideGlyphStaysIntact_() {
    var lines = Popup.wrap_("\u4e00", 1, 255)
    check_(lines.count == 1 && lines[0] == "\u4e00",
        "a glyph wider than the row remains intact for painter clipping")
  }

  static testStatusFitsUnicodeByCells_() {
    var status = PopStatus.new("\u00e9\u00e9")
    status.bounds = Rect.new(1, 1, 5, 5)
    status.draw()
    check_(Popup.fitPrefix_("\u00e9\u00e9", 1, 0) == "\u00e9" &&
        Popup.fitPrefix_("\u4e00", 1, 255) == "",
        "status truncation preserves codepoint boundaries and cell width")
  }

  // ----- Alert ----------------------------------------------------

  static testSemanticFrameKinds_() {
    var alert = Alert.new("hi")
    var find = Find.new("Find", "")
    var choice = StandaloneChoice.new("", ["One"])
    var help = Help.new("Help", "Body")
    var status = PopStatus.new("Working")
    check_(alert.frameKind == "control" && find.frameKind == "control" &&
           choice.frameKind == "control" && help.frameKind == "display" &&
           status.frameKind == "display",
           "Popup frame kinds follow control/display semantics")
  }

  static clearsMenuChrome_(bounds) {
    var height = Screen.size[1]
    return bounds.y >= 2 && bounds.bottom + 1 <= height - 2
  }

  static testCenteredFramesAvoidMenuChrome_() {
    var status = PopStatus.centeredBounds_("Working")
    var popup = Popup.centeredBounds_("Tall", Screen.size[1], 24)
    var help = Help.centeredBounds_()
    var line = LinePrompt.new("Name", "")
    line.sizeForInput(20)
    var find = Find.centeredBounds_("Find")

    var app = FakeApp.new()
    var rows = []
    for (i in 0...Screen.size[1]) rows.add("Row %(i)")
    MenuUi.commandChoice(app, "Tall Choice", rows, null, null, {})
    var choice = app.modalStack[-1].bounds

    check_(clearsMenuChrome_(status) && clearsMenuChrome_(popup) &&
           clearsMenuChrome_(help) && clearsMenuChrome_(line.bounds) &&
           clearsMenuChrome_(find) && clearsMenuChrome_(choice),
           "Centered shadowed frames preserve title and footer rows")
  }

  static testAlertConstruction_() {
    var a = Alert.new("hi")
    check_(a.message == "hi" && a.title == "Alert" && a.result == null,
           "Alert: message + title + null result on construct")
  }

  static testAlertTitledConstruction_() {
    var a = Alert.new("Notice", "hi")
    check_(a.message == "hi" && a.title == "Notice" && a.result == null,
           "Alert: explicit title on construct")
  }

  static testAlertTitledSizingAvoidsCloseButton_() {
    var app = FakeApp.new()
    var title = "Travel and Sensor Scan"
    Alert.show(app, title, "Ready")
    var alert = app.modalStack[-1]
    var start = ((alert.bounds.w - title.count - 4) / 2).floor
    check_(alert.bounds.w >= title.count + 12 && start >= 4,
           "Alert: explicit title remains clear of the close button")
  }

  static testAlertShowCarriesHelp_() {
    var app = FakeApp.new()
    Alert.show(app, "Notice", "hi", "# Notice Help")
    check_(app.modalStack[-1].helpText == "# Notice Help",
           "Alert: optional help reaches the popup")
  }

  static testAlertEscDismisses_() {
    // Alert dismisses on Esc directly, or via Enter / Space / mouse
    // click on the OK button (handled by Container's focus dispatch
    // to the focused Button child).  Random printable keys fall
    // through and don't dismiss — the OK button is meant to feel like
    // an actual confirmation step, not a "press any key" trap.
    var app = FakeApp.new()
    var a   = Alert.new("hi")
    a.bounds = Rect.new(1, 1, 20, 5)
    app.modal(a)
    check_(app.modalStack.count == 1, "Alert: pushed onto modal stack")
    a.handle(KeyEvent.new(0x41))                // 'A' — falls through
    check_(app.modalStack.count == 1,
           "Alert: random key does not dismiss")
    a.handle(KeyEvent.new(Key.escape))
    check_(app.modalStack.count == 0,
           "Alert: Esc pops the modal")
  }

  // ----- Confirm --------------------------------------------------

  static testConfirmYes_() {
    var app = FakeApp.new()
    var c   = Confirm.new("Delete?")
    c.bounds = Rect.new(1, 1, 20, 5)
    app.modal(c)
    c.handle(KeyEvent.new(0x59))   // 'Y'
    check_(c.result == true && app.modalStack.count == 0,
           "Confirm: Y → result true, dismissed")
  }

  static testConfirmNo_() {
    var app = FakeApp.new()
    var c   = Confirm.new("Delete?")
    c.bounds = Rect.new(1, 1, 20, 5)
    app.modal(c)
    c.handle(KeyEvent.new(0x6E))   // 'n' lowercase
    check_(c.result == false && app.modalStack.count == 0,
           "Confirm: n → result false, dismissed")
  }

  static testConfirmEnterIsYes_() {
    var app = FakeApp.new()
    var c   = Confirm.new("Delete?")
    c.bounds = Rect.new(1, 1, 20, 5)
    app.modal(c)
    c.handle(KeyEvent.new(Key.enter))
    check_(c.result == true,
           "Confirm: Enter → result true")
  }

  static testConfirmEscIsNo_() {
    var app = FakeApp.new()
    var c   = Confirm.new("Delete?")
    c.bounds = Rect.new(1, 1, 20, 5)
    app.modal(c)
    c.handle(KeyEvent.new(Key.escape))
    check_(c.result == false,
           "Confirm: Esc → result false")
  }

  static testConfirmShowCarriesHelp_() {
    var app = FakeApp.new()
    Confirm.show(app, "Delete?", "# Delete Help")
    check_(app.modalStack[-1].helpText == "# Delete Help",
           "Confirm: optional help reaches the popup")
  }

  static testConfirmUnrecognizedKeyDoesNotDismiss_() {
    var app = FakeApp.new()
    var c   = Confirm.new("Delete?")
    c.bounds = Rect.new(1, 1, 20, 5)
    app.modal(c)
    c.handle(KeyEvent.new(0x41))   // 'A'
    check_(app.modalStack.count == 1 && c.result == null,
           "Confirm: unrecognized key doesn't dismiss")
  }

  // ----- Prompt ---------------------------------------------------

  static testPromptConstruction_() {
    var p = Prompt.new("Name?", "default")
    p.bounds = Rect.new(1, 1, 30, 6)
    check_(p.message == "Name?" && p.title == "Prompt" &&
           p.result == null && p.input.allSelected,
           "Prompt: initial value starts selected")
  }

  static testPromptLongInitialShowsEnd_() {
    var p = Prompt.new("URI", "https://example.com/a/long/web-list/path")
    p.bounds = Rect.new(1, 1, 24, 7)
    var input = p.input
    var cursor = input.cursorPos
    var expected = input.count - input.bounds.w + 1
    check_(input.scrollOff == expected && cursor[0] == input.bounds.right,
           "Prompt: long initial value shows its end and cursor")
  }

  static testPromptSizesForInput_() {
    var p = Prompt.new("URI", "")
    p.title = "Web List URI"
    p.sizeForInput(1024, 34)
    var size = Screen.size
    check_(p.bounds.w == size[0] - 4 && p.bounds.right + 2 <= size[0] &&
           p.input.bounds.w == p.bounds.w - 4,
           "Prompt.sizeForInput: long fields use available screen width")
  }

  static testPromptEnterReturnsValue_() {
    var app = FakeApp.new()
    var p   = Prompt.new("Name?", "abc")
    p.bounds = Rect.new(1, 1, 30, 6)
    app.modal(p)
    p.handle(KeyEvent.new(Key.enter))
    check_(p.result == "abc" && app.modalStack.count == 0,
           "Prompt: Enter → result is input.value, dismissed")
  }

  static testPromptEscReturnsNull_() {
    var app = FakeApp.new()
    var p   = Prompt.new("Name?", "abc")
    p.bounds = Rect.new(1, 1, 30, 6)
    app.modal(p)
    p.handle(KeyEvent.new(Key.escape))
    check_(p.result == null && app.modalStack.count == 0,
           "Prompt: Esc → result null, dismissed")
  }

  static testPromptForwardsTypingToInput_() {
    var app = FakeApp.new()
    var p   = Prompt.new("Name?", "ab")
    p.bounds = Rect.new(1, 1, 30, 6)
    app.modal(p)
    p.handle(KeyEvent.new(0x43))      // 'C'
    p.handle(KeyEvent.new(Key.enter))
    check_(p.result == "C",
           "Prompt: typing replaces the selected initial value")
  }

  static testPromptMovementPreservesInitial_() {
    var app = FakeApp.new()
    var p = Prompt.new("Name?", "ab")
    p.bounds = Rect.new(1, 1, 30, 6)
    app.modal(p)
    p.handle(KeyEvent.new(Key.left))
    p.handle(KeyEvent.new(0x43))
    p.handle(KeyEvent.new(Key.enter))
    check_(p.result == "aCb",
           "Prompt: cursor movement preserves initial value")
  }

  static testLinePromptLayout_() {
    var p = LinePrompt.new("Name", "abc")
    p.sizeForInput(20, 34)
    check_(p.bounds.h == 3 && p.children.count == 1 &&
           p.input.bounds.y == p.bounds.y + 1 &&
           p.input.bounds.x == p.bounds.x + 8,
           "LinePrompt: label and input share the only interior row")
  }

  static testPromptHelpButton_() {
    for (p in [LinePrompt.new("URI", ""), Prompt.new("URI", "")]) {
      p.title = "Web List URI"
      p.sizeForInput(10, 24)
      check_(p.helpButtonRect_ == null, "Prompt without help omits the button")
      p.helpText = "# Web List URI"
      var frame = p.draw()
      var row = ""
      for (x in 0...p.bounds.w) row = row + frame.cellAt(x, 0).ch
      check_(row.contains("[■][?]") && row.contains("╡ Web List URI ╞"),
             "Prompt help button leaves room for the title")
      p.helpText = ""
      check_(p.helpButtonRect_ == null && p.draw().cellAt(5, 0).ch != "?",
             "Clearing help removes the button and its mouse target")
    }
  }

  static testLinePromptEnterReturnsValue_() {
    var app = FakeApp.new()
    var p = LinePrompt.new("Name", "abc")
    p.sizeForInput(20)
    app.modal(p)
    p.handle(KeyEvent.new(Key.enter))
    check_(p.result == "abc" && app.modalStack.count == 0,
           "LinePrompt: Enter returns input.value")
  }

  static testLinePromptEscReturnsNull_() {
    var app = FakeApp.new()
    var p = LinePrompt.new("Name", "abc")
    p.sizeForInput(20)
    app.modal(p)
    p.handle(KeyEvent.new(Key.escape))
    check_(p.result == null && app.modalStack.count == 0,
           "LinePrompt: Esc cancels")
  }

  static testFindReplacesPreviousQuery_() {
    var app = FakeApp.new()
    var p = Find.new("Find", "previous")
    p.bounds = Rect.new(1, 1, 30, 3)
    app.modal(p)
    p.handle(KeyEvent.new(0x4E))
    p.handle(KeyEvent.new(Key.enter))
    check_(p.result == "N",
           "Find: typing replaces the previous query")
  }

  static testMenuChoiceEscReturnsNull_() {
    var app = EscapeFakeApp.new()
    var result = MenuUi.choice(app, "Choice", ["One", "Two"], 0)
    check_(result == null && app.modalStack.count == 0,
           "MenuUi.choice: Esc returns null and dismisses")
  }

  static testMenuChoiceCarriesHelp_() {
    var app = EscapeFakeApp.new()
    MenuUi.choice(app, "Choice", ["One", "Two"], 0, "# Choice Help")
    check_(app.last.helpText == "# Choice Help",
           "MenuUi.choice: optional help reaches the modal pane")
  }

  static testMenuChoiceCarriesKeyHints_() {
    var app = EscapeFakeApp.new()
    MenuUi.choice(app, "Choice", ["One", "Two"], 0, "# Choice Help")
    var hints = app.last.keyHints
    check_(hints.count == 3 && hints[0][0] == "F1" &&
           hints[1][0] == "Enter" && hints[2][0] == "Esc",
           "MenuUi.choice: modal pane describes its direct commands")
  }

  static testMenuChoiceRunsCallbackBeforeDismiss_() {
    var app = CommandFakeApp.new(Key.enter, 1)
    var resident = false
    var result = MenuUi.choice(app, "Choice", ["One", "Two"], 0, null,
        Fn.new {|picked|
      var child = ModalPane.new(Fn.new {})
      app.pushModal(child)
      resident = picked == 1 && app.modalStack.count == 2
      app.popModal()
    })
    check_(resident && result == 1 && app.modalStack.count == 0,
           "MenuUi.choice: callback runs while parent remains modal")
  }

  static testMenuCommandChoiceReturnsCommandAndRow_() {
    var app = CommandFakeApp.new(Key.insert, 1)
    var commands = {}
    commands[Key.insert] = ["insert", true]
    var result = MenuUi.commandChoice(app, "Choice",
        [[10, "One"], [20, "Two"], [-1, ""]], 10, null,
        commands)
    check_(result[0] == "insert" && result[1] == 20,
           "MenuUi.commandChoice: returns command and mapped row")
  }

  static testMenuCommandChoiceUsesCompactInsertDeleteHints_() {
    var app = EscapeFakeApp.new()
    var commands = {}
    commands[Key.insert] = ["insert", true]
    commands[Key.delete] = ["delete", false]
    MenuUi.commandChoice(app, "Choice", ["One", "Two"], 0, null,
        commands)
    var hints = app.last.keyHints
    check_(hints.count == 4 && hints[1][0] == "INS" &&
           hints[1][1] == "Add" && hints[2][0] == "DEL" &&
           hints[2][1] == "Delete",
           "MenuUi.commandChoice: Insert/Delete use compact hints")
  }

  static testMenuCommandChoicePreemptsTypeahead_() {
    var app = CommandFakeApp.new(0x5B, 0)
    var commands = {}
    commands[0x5B] = ["previous", true]
    var result = MenuUi.commandChoice(app, "Choice",
        ["One", "Two"], 0, null, commands)
    check_(result[0] == "previous" && result[1] == 0,
           "MenuUi.commandChoice: printable command preempts typeahead")
  }

  static testMenuCommandChoiceProtectsBlankRow_() {
    var app = CommandFakeApp.new(Key.delete, 2)
    var commands = {}
    commands[Key.delete] = ["delete", false]
    var result = MenuUi.commandChoice(app, "Choice",
        [[10, "One"], [20, "Two"], [-1, ""]], 10, null,
        commands)
    check_(result == null && app.modalStack.count == 1,
           "MenuUi.commandChoice: disallowed command leaves blank row open")
    app.popModal()
  }

  static testMenuCommandChoiceCompatibilityAliases_() {
    var app = CommandFakeApp.new(0x2B, 1)
    var commands = {}
    commands[Key.insert] = ["insert", true]
    var result = MenuUi.commandChoice(app, "Choice",
        ["One", "Two"], 0, null, commands)
    check_(result[0] == "insert" && result[1] == 1,
           "MenuUi.commandChoice: + aliases Insert")
  }

  static testMenuPromptCarriesHelp_() {
    var app = EscapeFakeApp.new()
    MenuUi.prompt(app, "Name", "Name", "", 20, false, "# Name Help")
    check_(app.last.helpText == "# Name Help",
           "MenuUi.prompt: optional help reaches the prompt")
  }

  static testMenuPromptAvoidsDuplicateTitle_() {
    var app = EscapeFakeApp.new()
    MenuUi.prompt(app, "Name", "Name", "", 20, false)
    check_(app.last is LinePrompt && app.last.title == null,
           "MenuUi.prompt: repeated field label is not drawn as a title")
  }

  static testMenuPromptKeepsMinimumWidth_() {
    var app = EscapeFakeApp.new()
    MenuUi.prompt(app, "Name", "Name", "", 20, false)
    var expected = 34.min((Screen.size[0] - 4).max(1))
    check_(app.last.bounds.w == expected,
           "MenuUi.prompt: short fields retain the standard minimum width")
  }

  static testMenuPromptUsesFieldLength_() {
    var app = EscapeFakeApp.new()
    MenuUi.prompt(app, "Web List URI", "URI", "", 1024, false)
    check_(app.last.bounds.w == Screen.size[0] - 4,
           "MenuUi.prompt: maxLen determines the available field width")
  }

  static testStandaloneChoiceEscReturnsNull_() {
    var app = FakeApp.new()
    var popup = StandaloneChoice.new("", ["One", "Two"])
    popup.bounds = Rect.new(1, 1, 24, 7)
    app.pushModal(popup)
    var consumed = popup.handle(KeyEvent.new(Key.escape))
    check_(consumed && popup.result == null && app.modalStack.count == 0,
           "StandaloneChoice: Esc returns null and dismisses")
  }

  static testStandaloneChoiceKeepsActionsVisible_() {
    var lines = []
    for (i in 0...20) lines.add("Certificate detail row %(i)")
    var popup = StandaloneChoice.new(lines.join("\n"), ["Back",
        "Trust for This Connection"])
    popup.bounds = Rect.new(1, 1, 50, 14)
    check_(popup.listBounds.h == 2 && popup.messageBounds.h > 0 &&
           popup.listBounds.y > popup.messageBounds.bottom,
           "StandaloneChoice: long messages leave all actions visible")
  }

  static testStandaloneChoiceScrollsMessage_() {
    var lines = []
    for (i in 0...20) lines.add("Certificate detail row %(i)")
    var popup = StandaloneChoice.new(lines.join("\n"), ["Back", "Trust"])
    popup.bounds = Rect.new(1, 1, 50, 14)
    popup.handle(KeyEvent.new(Key.end))
    check_(popup.messageScrollTop == 0 && popup.focusedChild.selected == 1,
           "StandaloneChoice: End selects the last action with multiple choices")
    popup.handle(KeyEvent.new(Key.home))
    check_(popup.focusedChild.selected == 0,
           "StandaloneChoice: Home selects the first action with multiple choices")
    popup.handle(KeyEvent.new(Key.down))
    check_(popup.messageScrollTop == 0 && popup.focusedChild.selected == 1,
           "StandaloneChoice: arrows select actions with multiple choices")
    var surface = popup.draw()
    var consumed = popup.handle(KeyEvent.new(Key.pageDown))
    check_(surface != null && consumed && popup.messageScrollTop > 0,
           "StandaloneChoice: PageDown scrolls the message viewport")
  }

  static testStandaloneChoicePagesList_() {
    var entries = []
    for (i in 0...60) entries.add("BBS %(i)")
    var popup = StandaloneChoice.new("Select entries", entries)
    popup.bounds = Rect.new(1, 1, 40, 14)
    var step = popup.listBounds.h - 1
    for (move in [[Key.pageDown, step], [Key.pageDown, step * 2],
        [Key.pageUp, step], [Key.pageUp, 0]]) {
      var consumed = popup.handle(KeyEvent.new(move[0]))
      check_(consumed && popup.focusedChild.selected == move[1] && popup.messageScrollTop == 0,
          "StandaloneChoice: page through entries under a short message")
    }
    popup = StandaloneChoice.new("Personal dialing list", ["Manage", "Import", "Export"])
    popup.bounds = Rect.new(1, 1, 40, 10)
    popup.handle(KeyEvent.new(Key.pageDown))
    check_(popup.focusedChild.selected == 2, "StandaloneChoice: PageDown reaches the last action")
    popup.handle(KeyEvent.new(Key.pageUp))
    check_(popup.focusedChild.selected == 0, "StandaloneChoice: PageUp reaches the first action")
  }

  static testStandaloneChoiceSingleActionNavigation_() {
    var lines = []
    for (i in 0...20) lines.add("Warning row %(i)")
    var app = FakeApp.new()
    var popup = StandaloneChoice.new(lines.join("\n"), ["Continue"])
    popup.bounds = Rect.new(1, 1, 50, 14)
    app.pushModal(popup)
    var bottom = 20 - popup.messageBounds.h
    for (step in [[Key.up, 0], [Key.down, 1], [Key.up, 0],
        [Key.end, bottom], [Key.down, bottom], [Key.up, bottom - 1],
        [Key.home, 0], [Key.pageDown, popup.messageBounds.h],
        [Key.pageUp, 0]]) {
      var consumed = popup.handle(KeyEvent.new(step[0]))
      check_(consumed && popup.messageScrollTop == step[1] &&
          popup.focusedChild.selected == 0 && app.modalStack.count == 1,
          "StandaloneChoice: single-action navigation %(step[0]) scrolls and clamps")
    }
    popup.handle(KeyEvent.new(Key.enter))
    check_(popup.result == 0 && app.modalStack.count == 0,
           "StandaloneChoice: Enter still selects the single action")
    popup = StandaloneChoice.new("Short warning", ["Continue"])
    popup.bounds = Rect.new(1, 1, 50, 14)
    app.pushModal(popup)
    for (code in [Key.up, Key.down, Key.home, Key.end,
        Key.pageUp, Key.pageDown]) {
      popup.handle(KeyEvent.new(code))
      check_(popup.messageScrollTop == 0 && app.modalStack.count == 1,
             "StandaloneChoice: short message navigation stays at the top")
    }
    popup.handle(KeyEvent.new(Key.escape))
    check_(popup.result == null && app.modalStack.count == 0,
           "StandaloneChoice: Escape still dismisses the single-action message")
  }

  static testModalPaneEscDismisses_() {
    var app = FakeApp.new()
    var pane = ModalPane.new(Fn.new { app.popModal() })
    pane.bounds = Rect.new(1, 1, 24, 7)
    app.pushModal(pane)
    var consumed = pane.handle(KeyEvent.new(Key.escape))
    check_(pane.shadow && consumed && app.modalStack.count == 0,
           "ModalPane: casts a shadow and Esc invokes dismissal callback")
  }

}
