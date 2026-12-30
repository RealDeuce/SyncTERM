import "syncterm" for Key, KeyEvent, Mouse, MouseEvent, Screen, Text, Mod
import "ui_app" for App
import "ui_draw" for Painter
import "ui_widget" for Rect, Widget
import "ui_pane" for Pane
import "ui_list" for ListView
import "ui_button" for Button
import "ui_help" for Help
import "ui_popup" for Alert, Confirm, Prompt, LinePrompt, Popup

class ChoiceMessage is Widget {
  construct new(message) {
    super()
    focusable = false
    _message = message == null ? "" : message
    _lines = []
    _layoutW = -1
    _layoutH = -1
    _layoutTheme = null
    _scrollTop = 0
  }

  scrollTop { _scrollTop }

  bounds=(value) {
    super.bounds = value
    _layoutW = -1
  }

  ensureLayout_() {
    if (bounds == null) return
    var currentTheme = effectiveTheme
    if (_layoutW == bounds.w && _layoutH == bounds.h &&
        _layoutTheme == currentTheme) return
    _layoutW = bounds.w
    _layoutH = bounds.h
    _layoutTheme = currentTheme
    var width = bounds.w.max(1)
    var font = currentTheme.style("default").font
    if (font == null) font = 0
    var lines = Popup.wrap_(_message, width, font)
    if (lines.count > bounds.h && width > 2) {
      lines = Popup.wrap_(_message, width - 2, font)
    }
    _lines = lines
    setScrollTop_(_scrollTop)
  }

  setScrollTop_(value) {
    var maxTop = (_lines.count - (bounds == null ? 0 : bounds.h)).max(0)
    var next = value.max(0).min(maxTop)
    if (next == _scrollTop) return
    _scrollTop = next
    markDirty()
  }

  overflowing_ { _lines.count > bounds.h }

  onPaint_() {
    ensureLayout_()
    var sf = surface
    var st = style("default")
    Painter.fill(sf, Rect.new(0, 0, bounds.w, bounds.h), " ", st)
    var width = bounds.w - (overflowing_ ? 2 : 0)
    var row = 0
    while (row < bounds.h && _scrollTop + row < _lines.count) {
      Painter.text(sf, 0, row, _lines[_scrollTop + row], st, width)
      row = row + 1
    }
    if (!overflowing_) return
    var glyphs = effectiveTheme.glyphs
    Painter.scrollbar(sf, bounds.w - 1, 0, bounds.h, _scrollTop,
        _lines.count, bounds.h, glyphs, style("scrollbar.track"),
        style("scrollbar.thumb"))
    var sep = glyph("scrollbar.separator")
    for (y in 0...bounds.h) {
      Painter.fill(sf, Rect.new(bounds.w - 2, y, 1, 1), sep, st)
    }
  }

  handle(event) {
    ensureLayout_()
    if (event is KeyEvent) {
      var code = event.shortcut_
      if (code == Key.up) {
        setScrollTop_(_scrollTop - 1)
      } else if (code == Key.down) {
        setScrollTop_(_scrollTop + 1)
      } else if (code == Key.pageUp) {
        setScrollTop_(_scrollTop - bounds.h.max(1))
      } else if (code == Key.pageDown) {
        setScrollTop_(_scrollTop + bounds.h.max(1))
      } else if (code == Key.home) {
        setScrollTop_(0)
      } else if (code == Key.end) {
        setScrollTop_(_lines.count)
      } else {
        return false
      }
      return true
    }
    if (!(event is MouseEvent) || !bounds.contains(event.startX, event.startY)) {
      return false
    }
    if (event.event == Mouse.wheelUp) {
      setScrollTop_(_scrollTop - event.wheelY.abs.max(1))
      return true
    }
    if (event.event == Mouse.wheelDown) {
      setScrollTop_(_scrollTop + event.wheelY.abs.max(1))
      return true
    }
    if (event.event == Mouse.button1Click && overflowing_ &&
        event.startX == bounds.right) {
      setScrollTop_(Painter.scrollbarClick(event.endY - bounds.y,
          bounds.h, _lines.count, bounds.h, _scrollTop))
      return true
    }
    return false
  }
}

class StandaloneChoice is Popup {
  construct new(message, labels) {
    super(null)
    _ripHotkeys = null
    _required = false
    keyHints = [["PgUp/PgDn", "Scroll"], ["Enter", "Select"],
        ["Esc", "Close"]]
    if (labels.count == 1) {
      keyHints = [["Up/Down", "Scroll"], ["PgUp/PgDn", "Page"],
          ["Home/End", "Jump"], ["Enter", "Select"], ["Esc", "Close"]]
    }
    _message = message == null ? "" : message
    _messageView = ChoiceMessage.new(_message)
    _messageView.visible = _message.count > 0
    add(_messageView)
    _list = ListView.new()
    _list.items = labels
    _list.onSelect = Fn.new {|index, item| dismissWith_(index) }
    add(_list)
    focusedIndex = 1
  }

  selected=(value) { _list.selected = value }
  ripOptions=(value) {
    _ripHotkeys = value[0]
    _required = value[1]
    if (_required) keyHints = [["Up/Down", "Move"], ["Enter", "Select"]]
  }
  messageScrollTop { _messageView.scrollTop }
  messageBounds { _messageView.bounds }
  listBounds { _list.bounds }
  closesOnOutsideClick(event) {
    return !_required && (event == Mouse.button1Click || event == Mouse.button3Click)
  }

  bounds=(value) {
    super.bounds = value
    var cb = contentBounds
    if (cb == null) return
    var reserved = _message.count > 0 && cb.h >= 3 ? 2 : 0
    var listHeight = _list.count.min(cb.h - reserved).max(1)
    var gap = _message.count > 0 && cb.h > listHeight ? 1 : 0
    var messageHeight = (cb.h - listHeight - gap).max(0)
    _messageView.bounds = Rect.new(cb.x, cb.y, cb.w, messageHeight)
    _messageView.visible = messageHeight > 0 && _message.count > 0
    _list.bounds = Rect.new(cb.x, cb.y + messageHeight + gap, cb.w,
        listHeight)
  }

  handle(event) {
    if (event is KeyEvent && event.shortcut_ == Key.escape) {
      if (!_required) dismissWith_(null)
      return true
    }
    if (event is KeyEvent && _ripHotkeys != null && event.codepoint != null) {
      var key = event.codepoint
      if (key >= 97 && key <= 122) key = key - 32
      for (i in 0..._ripHotkeys.count) {
        var hotkey = _ripHotkeys[i]
        if (hotkey >= 97 && hotkey <= 122) hotkey = hotkey - 32
        if (hotkey > 0 && key == hotkey) {
          dismissWith_(i)
          return true
        }
      }
    }
    if (event is KeyEvent && _messageView.visible) {
      var code = event.shortcut_
      // A short prompt leaves the page keys for the focused list.
      if (code == Key.pageUp || code == Key.pageDown) {
        _messageView.ensureLayout_()
        if (_messageView.overflowing_) return _messageView.handle(event)
      }
      if (_list.count == 1 && (code == Key.up || code == Key.down ||
          code == Key.home || code == Key.end)) {
        return _messageView.handle(event)
      }
    }
    return super.handle(event)
  }
}

// An embedded help viewer scrolls but never dismisses its owning panel.
class MenuPanelInfo is Help {
  construct new(body) {
    super("Information", body)
    focusable = false
    closeable = false
    helpable = false
    shadow = false
  }

  dismissWith_(value) {}

  handle(event) {
    if (event is MouseEvent) return super.handle(event)
    return false
  }
}

// Menu policy and ListView state stay with their callers. Only DOS opts
// into this full-page layout; attached enum choices remain field-sized.
class MenuPanel is Pane {
  construct new() {
    super()
    _panelMode = false
    _selection = null
    _options = null
    _information = null
    _informationText = null
    _informationOverride = null
    _back = null
  }

  panelMode { _panelMode }
  informationText=(value) {
    _informationOverride = value
    markDirty()
  }
  panelMode=(value) {
    _panelMode = value
    if (value) {
      titleAsBar = false
      shadow = false
      helpable = false
      closeable = false
    }
  }

  add(child) {
    if (!_panelMode || !(child is ListView)) return super.add(child)
    _selection = child
    _options = Pane.new()
    _options.title = "Options"
    _options.titleAsBar = false
    _options.frameKind = "display"
    _options.helpable = false
    _options.closeable = false
    _options.add(child)
    super.add(_options)
    _back = Button.new("Back")
    _back.hotkeyIdx = -1
    _back.onPress = Fn.new { handle(KeyEvent.new(Key.escape)) }
    super.add(_back)
    return child
  }

  layoutPanel_() {
    var size = Screen.checked_(Screen.size)
    var rect = Rect.new(1, 1, size[0], size[1])
    if (bounds != rect) bounds = rect
    if (_selection == null) return
    var text = _informationOverride == null ? helpText : _informationOverride
    var showInformation = size[0] >= 80 && text != null && text != ""
    if (_information == null || _informationText != text) {
      if (_information != null) remove(_information)
      _informationText = text
      _information = MenuPanelInfo.new(text)
      super.add(_information)
    }
    _information.visible = showInformation
    var width = size[0] - 2
    if (showInformation) {
      var longest = 0
      for (label in _selection.items) {
        longest = longest.max(Screen.checked_(Screen.textWidth(label, 0)))
      }
      width = (longest + 5).max(30).min(((size[0] - 3) * 0.6).floor)
    }
    var height = (size[1] - 6).max(3)
    _options.bounds = Rect.new(2, 3, width, height)
    _selection.bounds = _options.innerBounds
    if (showInformation) {
      _information.bounds = Rect.new(width + 3, 3, size[0] - width - 3, height)
    }
    _back.bounds = Rect.new(size[0] - _back.intrinsicWidth - 1,
        size[1] - 1, _back.intrinsicWidth, 1)
  }

  draw() {
    if (_panelMode) layoutPanel_()
    return super.draw()
  }

  handle(event) {
    if (_panelMode && event is KeyEvent && event.shortcut_ == Key.escape) {
      triggerClose_()
      return true
    }
    return super.handle(event)
  }

  onPaint_() {
    super.onPaint_()
    if (!_panelMode) return
    var x = 2
    var y = bounds.h - 3
    var hints = keyHints == null ? [] : keyHints
    for (hint in hints) {
      var text = hint[0] + " " + hint[1]
      var width = Screen.checked_(Screen.textWidth(text, 0))
      if (x + width > bounds.w - 2) {
        x = 2
        y = y + 1
      }
      var limit = y == bounds.h - 2 ? _back.bounds.x - 2 : bounds.w - 2
      if (y >= bounds.h - 1 || x + width > limit) break
      Painter.text(surface, x, y, hint[0], style("classic.hotkey"), width)
      Painter.text(surface, x + hint[0].count + 1, y, hint[1],
          style("classic.hint"), width)
      x = x + width + 3
    }
  }
}

class ModalPane is MenuPanel {
  construct new(onDismiss) {
    super()
    shadow = true
    _onDismiss = onDismiss
  }

  closesOnOutsideClick(event) {
    return event == Mouse.button1Click || event == Mouse.button3Click
  }

  handle(event) {
    if (event is KeyEvent && event.shortcut_ == Key.escape) {
      _onDismiss.call()
      return true
    }
    return super.handle(event)
  }
}

// A titleless choice list joined to a form field's value rectangle.
class AttachedChoice is ModalPane {
  construct new(app, owner, list, labels, selected, helpText, minimumWidth) {
    super(Fn.new { app.popModal() })
    _app = app
    _owner = owner
    _anchorFor = owner.choiceAnchor_
    _anchor = _anchorFor.call()
    _result = null
    _minimumWidth = minimumWidth
    focused = true
    shadow = false
    frameKind = "display"
    titleAsBar = false
    closeable = false
    helpable = false
    this.helpText = helpText
    keyHints = [["Up/Down", "Choose"], ["Enter", "Accept"], ["Esc", "Cancel"]]
    _list = list
    _list.items = labels
    _list.selected = selected
    _list.onSelect = Fn.new {|index, item| accept_(index) }
    add(_list)
    layout_()
  }

  result { _result }
  activeOwner_ { _owner }
  accept_(index) {
    _result = index
    _app.popModal()
  }

  layout_() {
    var anchor = _anchorFor.call()
    if (anchor != null) _anchor = anchor
    var size = Screen.checked_(Screen.size)
    var below = size[1] - _anchor.bottom
    var above = _anchor.y - 1
    var height = _list.count + 2
    var upwards = below < height && above > below
    height = height.min(upwards ? above : below).max(3).min(size[1])
    var width = _anchor.w.max(3).max(_minimumWidth).min(size[0])
    var x = _anchor.x.max(1).min(size[0] - width + 1)
    var y = upwards ? _anchor.y - height : _anchor.bottom + 1
    var rect = Rect.new(x, y.max(1).min(size[1] - height + 1), width, height)
    if (bounds == rect) return
    bounds = rect
    _list.bounds = innerBounds
    // A taller viewport can make the whole list fit while its old scroll
    // offset is still valid for the selection. Clamp it to the new extent.
    _list.scrollTop = _list.scrollTop
  }

  draw() {
    // The form is drawn first and has already reflowed on resize. If its
    // enum moved out of view, close instead of leaving a detached list.
    if (_anchorFor.call() == null && _app.modalTop == this) {
      _app.popModal()
      return null
    }
    layout_()
    return super.draw()
  }

  handle(event) {
    if (event is KeyEvent && (event.shortcut_ == Key.tab || event.shortcut_ == Key.chord_(Key.tab, Mod.shift))) {
      accept_(_list.selected)
      _owner.handle(event)
      return true
    }
    return super.handle(event)
  }
}

class CommandPane is ModalPane {
  construct new(onDismiss, commands, onCommand) {
    super(onDismiss)
    _commands = commands
    _onCommand = onCommand
  }

  helpText=(text) {
    super.helpText = text
    keyHints = MenuUi.commandHints_(_commands, text != null && text != "")
  }

  handle(event) {
    if (event is KeyEvent) {
      var code = event.shortcut_
      var aliased = true
      if (code == 0x2B) {
        code = Key.insert
      } else if (code == 0x2D || code == Key.delChar) {
        code = Key.delete
      } else if (code == Key.chord_(Key.insert, Mod.control)) {
        code = Key.f5
      } else if (code == Key.chord_(Key.insert, Mod.shift)) {
        code = Key.f6
      } else {
        aliased = false
      }
      var spec = _commands[code]
      if (spec != null) {
        _onCommand.call(spec)
        return true
      }
      if (aliased) return true
    }
    return super.handle(event)
  }
}

// Retains the ListView used by a choice pane across repeated modal runs.
// Replacing its items then uses ListView's normal selection/viewport
// preservation instead of rebuilding from selection alone.
class ChoiceViewState {
  construct new() { _list = ListView.new() }
  list { _list }
}

// Keep the unpadded labels for type-ahead and align submenu markers to
// the actual content width, including when the list needs a scrollbar.
class CascadingMenuList is ListView {
  construct new() {
    super()
    _submenus = []
    _menuDepth = null
    _current = null
  }

  current { _current }
  current=(value) { _current = value }
  submenus { _submenus }
  menuDepth { _menuDepth }
  menuDepth=(depth) { _menuDepth = depth }
  searchTextFor_(item) { item }

  formatItem(item, width) {
    if (!_submenus.contains(item)) return item
    return MenuUi.submenuLabel(item, width)
  }

  handleKey_(key) {
    if (key.shortcut_ == Key.right && _submenus.contains(selectedItem)) {
      return super.handleKey_(KeyEvent.new(Key.enter))
    }
    return super.handleKey_(key)
  }
}

class MenuUi {
  static submenuLabel(name, width) {
    if (width <= 0) return ""
    var columns = Screen.checked_(Screen.textWidth(name, 0))
    if (columns >= width) {
      name = Popup.fitPrefix_(name, width - 2, 0)
      columns = Screen.checked_(Screen.textWidth(name, 0))
    }
    return name + (" " * (width - columns - 1)) + ">"
  }

  // Size a value column from all selectable labels, including the ones
  // that aren't displayed yet. Keep padding out of the searchable text.
  static choiceWidth(rows) {
    var width = 0
    for (row in rows) {
      var label = row is List ? row[1] : row
      width = width.max(Screen.checked_(Screen.textWidth(label.toString, 0)))
    }
    return width
  }

  static settingsWidth(choices) {
    // Allow one cell each side for the frame and one for the list inset.
    return settingsLine("", "").count + choiceWidth(choices) + 4
  }

  static settingsLine(label, value) {
    var text = label
    while (text.count < 24) text = text + " "
    return text + value.toString
  }

  static commandLabel_(name) {
    if (name == "new") return "New"
    if (name == "edit") return "Edit"
    if (name == "insert") return "Add"
    if (name == "delete") return "Delete"
    if (name == "clear") return "Clear"
    if (name == "rename") return "Rename"
    if (name == "copy") return "Copy"
    if (name == "cut") return "Cut"
    if (name == "paste") return "Paste"
    if (name == "previous") return "Previous"
    if (name == "next") return "Next"
    return name
  }

  static addCommandHint_(hints, commands, code, key) {
    var spec = commands[code]
    if (spec != null) hints.add([key, commandLabel_(spec[0])])
  }

  static commandHints_(commands, hasHelp) {
    var hints = []
    if (hasHelp) hints.add(["F1", "Help"])
    hints.add(["Enter", "Select"])
    if (commands.containsKey(Key.left) && commands.containsKey(Key.right)) {
      hints.add(["Left/Right", "Adjust"])
    }
    addCommandHint_(hints, commands, Key.f2, "F2")
    addCommandHint_(hints, commands, Key.f5, "F5")
    addCommandHint_(hints, commands, Key.f6, "F6")
    addCommandHint_(hints, commands, Key.insert, "INS")
    addCommandHint_(hints, commands, Key.delete, "DEL")
    addCommandHint_(hints, commands, Key.chord_(120, Mod.control), "Ctrl-X")
    addCommandHint_(hints, commands, 0x5B, "[")
    addCommandHint_(hints, commands, 0x5D, "]")
    hints.add(["Esc", "Close"])
    return hints
  }

  static choiceList_(viewState) {
    if (viewState is ListView) return viewState
    return viewState == null ? ListView.new() : viewState.list
  }

  static namesEqual(left, right) {
    return Text.caselessEqual(left, right)
  }

  static promptStandalone(title, message, initial, maxLen, masked) {
    return promptStandalone(title, message, initial, maxLen, masked, null)
  }

  static promptStandalone(title, message, initial, maxLen, masked,
      helpText) {
    return promptStandalone_(title, message, initial, maxLen, masked,
        helpText, false)
  }

  static promptStandaloneAtExit(title, message, initial, maxLen, masked,
      helpText) {
    return promptStandalone_(title, message, initial, maxLen, masked,
        helpText, true)
  }

  static promptStandalone_(title, message, initial, maxLen, masked,
      helpText, atExit) {
    var app = App.new()
    var p = Prompt.new(message, initial)
    p.title = title
    p.helpText = helpText
    p.atExit = atExit
    p.input.maxLen = maxLen
    if (masked) p.input.mask = "*"
    p.sizeForInput(maxLen, 34, Popup.appMessageFont_(app))
    p.onDismiss = Fn.new {|value| app.quit() }
    app.pushModal(p)
    app.runSync()
    return p.result
  }

  static alertStandalone(title, message) {
    alertStandalone(title, message, null)
  }

  static alertStandalone(title, message, helpText) {
    alertStandalone_(title, message, helpText, false)
  }

  static alertStandaloneAtExit(title, message) {
    alertStandalone_(title, message, null, true)
  }

  static alertStandaloneAtExit(title, message, helpText) {
    alertStandalone_(title, message, helpText, true)
  }

  static alertStandalone_(title, message, helpText, atExit) {
    var app = App.new()
    var p = Alert.new(title, message)
    p.helpText = helpText
    p.atExit = atExit
    p.bounds = Popup.centeredTitledBounds_(title, message, 1, 24, false,
        Popup.appMessageFont_(app))
    p.onDismiss = Fn.new {|value| app.quit() }
    app.pushModal(p)
    app.runSync()
  }

  static confirmStandalone(title, message) {
    return confirmStandalone_(title, message, false)
  }

  static confirmStandaloneAtExit(title, message) {
    return confirmStandalone_(title, message, true)
  }

  static confirmStandalone_(title, message, atExit) {
    var app = App.new()
    var p = Confirm.new(message)
    p.title = title
    p.atExit = atExit
    p.bounds = Popup.centeredTitledBounds_(title, message, 1, 24, false,
        Popup.appMessageFont_(app))
    p.onDismiss = Fn.new {|value| app.quit() }
    app.pushModal(p)
    app.runSync()
    return p.result
  }

  static choiceStandalone(title, rows, current) {
    return choiceStandalone(title, "", rows, current)
  }

  static choiceStandalone(title, message, rows, current) {
    return choiceStandalone(title, message, rows, current, null)
  }

  static choiceStandalone(title, message, rows, current, helpText) {
    return messageChoice_(null, title, message, rows, current, null, false, helpText)
  }

  static choiceStandalone(title, message, rows, current, hotkeys, required) {
    return messageChoice_(null, title, message, rows, current, hotkeys, required, null)
  }

  // For choices that must display a literal message alongside their actions.
  static messageChoice(app, title, message, rows, current, helpText) {
    return messageChoice_(app, title, message, rows, current, null, false, helpText)
  }

  static messageChoice_(app, title, message, rows, current, hotkeys, required, helpText) {
    if (rows.count == 0) return null
    var standalone = app == null
    if (standalone) app = App.new()
    var font = Popup.appMessageFont_(app)
    // Keep the centered title clear of the close and optional help buttons.
    var titleWidth = Screen.checked_(Screen.textWidth(title, font))
    var longest = titleWidth + (helpText == null ? 12 : 18)
    var labels = []
    for (row in rows) {
      var label = row is List ? row[1] : row
      if (hotkeys != null && hotkeys[labels.count] > 0) {
        label = "%(label) [%(String.fromCodePoint(hotkeys[labels.count]))]"
      }
      labels.add(label)
      // Two cells each for frame, popup padding and the ListView insets.
      var labelWidth = Screen.checked_(Screen.textWidth(label, font)) + 6
      if (labelWidth > longest) longest = labelWidth
    }
    var popup = StandaloneChoice.new(message, labels)
    popup.ripOptions = [hotkeys, required]
    popup.helpText = helpText
    popup.title = title
    popup.bounds = Popup.centeredBounds_(message, labels.count + 1,
        longest.max(24), false, font)
    // A scrollbar and its separator replace the right inset on long lists.
    if (popup.listBounds.h < labels.count && popup.bounds.w < longest + 1) {
      popup.bounds = Popup.centeredBounds_(message, labels.count + 1,
          (longest + 1).max(24), false, font)
    }
    if (current == null) {
      popup.selected = 0
    } else if (rows[0] is List) {
      popup.selected = rowIndex(rows, current)
    } else {
      popup.selected = current
    }
    if (standalone) {
      popup.onDismiss = Fn.new {|value| app.quit() }
      app.pushModal(popup)
      app.runSync()
    } else {
      app.modal(popup)
    }
    if (popup.result == null) return null
    var row = rows[popup.result]
    return row is List ? row[0] : popup.result
  }

  static rowName(rows, value) {
    for (row in rows) {
      if (row[0] == value) return row[1]
    }
    return "Unknown (%(value))"
  }

  static rowIndex(rows, value) {
    for (i in 0...rows.count) {
      if (rows[i][0] == value) return i
    }
    return 0
  }

  static choice(app, title, rows, current) {
    return choice(app, title, rows, current, null)
  }

  static choice(app, title, rows, current, helpText) {
    return choice(app, title, rows, current, helpText, null)
  }

  // When onSelect is supplied, run it while the choice pane remains
  // immediately below any modal UI opened by the callback.
  static choice(app, title, rows, current, helpText, onSelect) {
    return choice(app, title, rows, current, helpText, onSelect, null)
  }

  static choice(app, title, rows, current, helpText, onSelect, viewState) {
    return choice(app, title, rows, current, helpText, onSelect, viewState, 0)
  }

  static choice(app, title, rows, current, helpText, onSelect, viewState, minimumWidth) {
    return choice_(app, title, rows, current, helpText, onSelect, viewState, minimumWidth, false)
  }

  // A menu opens actions or further menus. A choice picks one value.
  // Both can use callbacks and retain the parent's list and selection.
  static menu(app, title, rows, current, helpText) {
    return menu(app, title, rows, current, helpText, null)
  }

  static menu(app, title, rows, current, helpText, onSelect) {
    return menu(app, title, rows, current, helpText, onSelect, null)
  }

  static menu(app, title, rows, current, helpText, onSelect, viewState) {
    return menu(app, title, rows, current, helpText, onSelect, viewState, 0)
  }

  static menu(app, title, rows, current, helpText, onSelect, viewState, minimumWidth) {
    return choice_(app, title, rows, current, helpText, onSelect, viewState, minimumWidth, true)
  }

  static choice_(app, title, rows, current, helpText, onSelect, viewState, minimumWidth, navigation) {
    if (app is App && onSelect == null && (viewState == null || viewState is ListView) && app.modalTop.choiceAnchor_ != null) {
      if (rows.count == 0) return null
      var labels = rows.map {|row| row is List ? row[1] : row }.toList
      var selected = current == null ? 0 : rows[0] is List ? rowIndex(rows, current) : current
      var pane = AttachedChoice.new(app, app.modalTop, choiceList_(viewState), labels, selected, helpText, minimumWidth)
      app.modal(pane)
      return pane.result == null ? null : rowValue_(rows, pane.result)
    }
    var onResult = null
    if (onSelect != null) {
      onResult = Fn.new {|picked| onSelect.call(picked[1]) }
    }
    var picked = commandChoice_(app, title, rows, current, helpText, {},
        onResult, viewState, minimumWidth, navigation)
    if (picked == null) return null
    return picked[1]
  }

  // Run a choice list with direct editing commands. `commands` maps
  // key codes to [commandName, allowOnBlankRow]. Enter returns
  // ["select", rowValue]; Escape returns null.
  static commandChoice(app, title, rows, current, helpText, commands) {
    return commandChoice(app, title, rows, current, helpText, commands, null)
  }

  // onResult receives [commandName, rowValue] before the choice pane
  // is dismissed, allowing nested UI to retain the owning menu as its
  // visible parent.
  static commandChoice(app, title, rows, current, helpText, commands,
      onResult) {
    return commandChoice(app, title, rows, current, helpText, commands,
        onResult, null)
  }

  static commandChoice(app, title, rows, current, helpText, commands,
      onResult, viewState) {
    return commandChoice(app, title, rows, current, helpText, commands, onResult, viewState, 0)
  }

  static commandChoice(app, title, rows, current, helpText, commands,
      onResult, viewState, minimumWidth) {
    return commandChoice_(app, title, rows, current, helpText, commands,
        onResult, viewState, minimumWidth, true)
  }

  static commandChoice_(app, title, rows, current, helpText, commands,
      onResult, viewState, minimumWidth, navigation) {
    if (rows.count == 0) return null
    var state = {"result": null}
    var cancel = Fn.new { app.popModal() }
    var list = null
    var pane = null
    var finish = Fn.new {|result|
      state["result"] = result
      if (onResult != null) onResult.call(result)
      if (app.modalStack.indexOf(pane) >= 0) app.popModal()
    }
    var onCommand = Fn.new {|spec|
      var index = list.selected
      if (index == null) return
      if (list.items[index].count == 0 && !spec[1]) return
      finish.call([spec[0], rowValue_(rows, index)])
    }
    pane = CommandPane.new(cancel, commands, onCommand)
    pane.panelMode = app is App && app.menuPanels
    pane.title = title
    pane.helpText = helpText
    pane.focused = true
    var size = Screen.checked_(Screen.size)
    var longest = Screen.checked_(Screen.textWidth(title, 0)) + 6
    var labels = []
    for (row in rows) {
      var label = row is List ? row[1] : row
      labels.add(label)
      var labelWidth = Screen.checked_(Screen.textWidth(label, 0)) + 4
      if (viewState is CascadingMenuList && viewState.submenus.contains(label)) {
        labelWidth = labelWidth + 2
      }
      if (labelWidth > longest) longest = labelWidth
    }
    var w = longest.max(24).max(minimumWidth).min(size[0] - 4)
    var h = (labels.count + 4).min(size[1] - 4)
    if (navigation && app is App && !pane.panelMode) {
      pane.followMenu_(app.modalTop)
      if (viewState is CascadingMenuList && viewState.menuDepth != null) pane.menuDepth_ = viewState.menuDepth
    }
    pane.bounds = pane.menuBounds_(w, h)
    pane.onClose = cancel

    list = choiceList_(viewState)
    pane.add(list)
    list.bounds = pane.innerBounds
    list.items = labels
    if (current == null) {
      list.selected = 0
    } else if (rows[0] is List) {
      list.selected = rowIndex(rows, current)
    } else {
      list.selected = current
    }
    list.onSelect = Fn.new {|i, item|
      finish.call(["select", rowValue_(rows, i)])
    }
    app.modal(pane)
    return state["result"]
  }

  // Choice variant for catalogs which preview on row movement and may
  // contain informational rows that cannot be activated. helpFor and
  // onChange receive the row value; onAccept returns true to close.
  static browserChoice(app, title, rows, current, helpFor, onChange,
      onAccept, onCancel) {
    if (rows.count == 0) return null
    var state = {"result": null, "closed": false}
    var list = null
    var pane = null
    var cancel = Fn.new {
      if (state["closed"]) return
      state["closed"] = true
      onCancel.call()
      app.popModal()
    }
    pane = CommandPane.new(cancel, {}, Fn.new {|spec| null })
    pane.panelMode = app is App && app.menuPanels
    pane.title = title
    pane.focused = true
    pane.onClose = cancel

    var size = Screen.checked_(Screen.size)
    var longest = Screen.checked_(Screen.textWidth(title, 0)) + 6
    var labels = []
    for (row in rows) {
      labels.add(row[1])
      if (row[1].count + 4 > longest) longest = row[1].count + 4
    }
    var w = longest.max(24).min(size[0] - 4)
    var h = (labels.count + 4).min(size[1] - 4)
    pane.bounds = Pane.modalBounds(w, h)

    list = ListView.new()
    list.bounds = pane.innerBounds
    list.items = labels
    if (rows[0] is List) {
      list.selected = rowIndex(rows, current)
    } else {
      list.selected = current == null ? 0 : current
    }
    list.onChange = Fn.new {|index, item|
      if (index == null) return
      var value = rowValue_(rows, index)
      pane.helpText = helpFor.call(value)
      onChange.call(value)
    }
    list.onSelect = Fn.new {|index, item|
      var value = rowValue_(rows, index)
      if (onAccept.call(value) == true) {
        state["result"] = value
        state["closed"] = true
        app.popModal()
      }
    }
    pane.add(list)
    var selected = list.selected
    if (selected != null) {
      var value = rowValue_(rows, selected)
      pane.helpText = helpFor.call(value)
      onChange.call(value)
    }
    app.modal(pane)
    return state["result"]
  }

  // Browser variant with direct commands. Returns [command, rowValue],
  // where command is "select" for Enter. A direct command closes the
  // browser after running onCancel so callers can rebuild a changed catalog.
  static browserCommandChoice(app, title, rows, current, helpFor, onChange,
      onAccept, onCancel, commands) {
    return browserCommandChoice(app, title, rows, current, helpFor, onChange,
        onAccept, onCancel, commands, 0)
  }

  static browserMaximumHeight_(screenHeight, bottomClearance) {
    return (screenHeight - 4 - bottomClearance.max(0)).max(4)
  }

  static browserCommandChoice(app, title, rows, current, helpFor, onChange,
      onAccept, onCancel, commands, bottomClearance) {
    if (rows.count == 0) return null
    var state = {"result": null, "closed": false}
    var list = null
    var pane = null
    var closeWith = Fn.new {|result|
      if (state["closed"]) return
      state["closed"] = true
      state["result"] = result
      onCancel.call()
      app.popModal()
    }
    var cancel = Fn.new { closeWith.call(null) }
    var onCommand = Fn.new {|spec|
      var value = list.selected == null ? null :
          rowValue_(rows, list.selected)
      if (value == null && !spec[1]) return
      closeWith.call([spec[0], value])
    }
    pane = CommandPane.new(cancel, commands, onCommand)
    pane.panelMode = app is App && app.menuPanels
    // Preview browsers stay centred but can be opened as submenus.
    if (app is App && !pane.panelMode) pane.followMenu_(app.modalTop)
    pane.title = title
    pane.focused = true
    pane.onClose = cancel

    var size = Screen.checked_(Screen.size)
    var longest = Screen.checked_(Screen.textWidth(title, 0)) + 6
    var labels = []
    for (row in rows) {
      labels.add(row[1])
      if (row[1].count + 4 > longest) longest = row[1].count + 4
    }
    var w = longest.max(24).min(size[0] - 4)
    var h = (labels.count + 4).min(
        browserMaximumHeight_(size[1], bottomClearance))
    pane.bounds = Pane.modalBounds(w, h)

    list = ListView.new()
    list.bounds = pane.innerBounds
    list.items = labels
    if (rows[0] is List) {
      list.selected = rowIndex(rows, current)
    } else {
      list.selected = current == null ? 0 : current
    }
    list.onChange = Fn.new {|index, item|
      if (index == null) return
      var value = rowValue_(rows, index)
      pane.helpText = helpFor.call(value)
      onChange.call(value)
    }
    list.onSelect = Fn.new {|index, item|
      var value = rowValue_(rows, index)
      if (onAccept.call(value) == true) {
        state["result"] = ["select", value]
        state["closed"] = true
        app.popModal()
      }
    }
    pane.add(list)
    var selected = list.selected
    if (selected != null) {
      var value = rowValue_(rows, selected)
      pane.helpText = helpFor.call(value)
      onChange.call(value)
    }
    app.modal(pane)
    return state["result"]
  }

  static rowValue_(rows, index) {
    return rows[index] is List ? rows[index][0] : index
  }

  static prompt(app, title, message, initial, maxLen, masked) {
    return prompt(app, title, message, initial, maxLen, masked, null)
  }

  static prompt(app, title, message, initial, maxLen, masked, helpText) {
    var p = LinePrompt.new(message, initial)
    if (title != message) p.title = title
    p.helpText = helpText
    p.input.maxLen = maxLen
    if (masked) p.input.mask = "*"
    p.sizeForInput(maxLen, 34)
    app.modal(p)
    return p.result
  }

  // TextInput limits Unicode scalars; C-backed fields also have byte limits.
  static promptBytes(app, title, message, initial, maximum, masked, helpText) {
    var value = initial
    while (true) {
      value = prompt(app, title, message, value, maximum, masked, helpText)
      if (value == null || Text.normalizedByteCount(value) <= maximum) return value
      Alert.show(app, title,
          "Enter at most %(maximum) UTF-8 bytes for this value.")
    }
  }

  static integer(app, title, message, initial, minimum, maximum) {
    return integer(app, title, message, initial, minimum, maximum, null)
  }

  static integer(app, title, message, initial, minimum, maximum, helpText) {
    while (true) {
      var value = prompt(app, title, message, initial.toString,
          12, false, helpText)
      if (value == null) return null
      var number = Num.fromString(value)
      if (number != null && number.isInteger &&
          number >= minimum && number <= maximum) return number
      Alert.show(app, title,
          "Enter an integer from %(minimum) through %(maximum).")
    }
  }

  static text(app, title, message) {
    var p = Alert.new(title, message)
    p.preformatted = true
    p.bounds = Popup.centeredTitledBounds_(title, message, 1, 34, true,
        Popup.appMessageFont_(app))
    app.modal(p)
  }
}
