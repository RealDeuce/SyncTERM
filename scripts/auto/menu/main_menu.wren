import "syncterm" for Host, KeyEvent, MouseEvent, Key, Mouse, REPL, Screen, Mod, IOErr, ConnType
import "syncterm_menu" for Menu, MenuError, BBSListSource
import "wren_console" for WrenConsole
import "menu_ui" for MenuUi, StandaloneChoice
import "menu_password" for PasswordManager
import "menu_bbs_editor" for BbsEditor
import "menu_settings_ui" for SettingsMenu
import "menu_scrollback" for OfflineScrollbackView
import "menu_sort_profiles" for SortProfiles
import "menu_dos" for DosTable, DosHeading, DosBackdrop, DosFooter
import "menu_dos_forms" for DosForms
import "ui_app" for App
import "ui_widget" for Widget, Container, Rect
import "ui_input" for SelectOnFocusInput
import "ui_draw" for Painter
import "ui_pane" for Pane
import "ui_list" for ListView
import "ui_popup" for Alert, Confirm, Popup

class ClassicBackdrop is Widget {
  construct new() {
    super()
    focusable = false
    activitySensitive = false
  }

  onPaint_() {
    var sf = surface
    Painter.fill(sf, Rect.new(0, 0, bounds.w, bounds.h), glyph("classic.backdrop"),
        style("classic.backdrop"))
    Painter.fill(sf, Rect.new(0, 0, bounds.w, 1), " ",
        style("classic.header"))
    Painter.text(sf, 2, 0, Menu.applicationTitle, style("classic.header"),
        (bounds.w - 4).max(0))
    if (bounds.w >= 80) {
      Painter.text(sf, bounds.w - 26, 0, Menu.timeText,
          style("classic.header"), 24)
    }
  }
}

class ConsoleIndicator is Widget {
  construct new() {
    super()
    focusable = false
    activitySensitive = false
    _error = false
    refresh()
  }

  refresh() {
    _error = Host.logUnreadError
    visible = Host.logUnread
    markDirty()
  }

  onPaint_() {
    Painter.text(surface, 0, 0, "\u203c",
        style(_error ? "classic.console.error" : "classic.console"), 1)
  }
}

class CommentInput is SelectOnFocusInput {
  construct new(onFocus) {
    super()
    _onFocus = onFocus
    _passiveValue = ""
  }

  passiveValue=(value) {
    _passiveValue = value
    markDirty()
  }

  onPaint_() {
    if (parent.focused) {
      super.onPaint_()
      return
    }
    var sf = surface
    Painter.fill(sf, Rect.new(0, 0, bounds.w, bounds.h), " ",
        style("classic.comment"))
    var offset = 0
    var width = Screen.checked_(Screen.textWidth(_passiveValue, 0))
    if (width < bounds.w) {
      offset = ((bounds.w - width) / 2).floor
    }
    Painter.text(sf, offset, 0, _passiveValue, style("classic.comment"),
        bounds.w - offset)
  }

  handle(event) {
    if (event is MouseEvent && event.event == Mouse.button1Click) {
      var active = parent != null && parent.focused
      if (!active) _onFocus.call()
      if (!active) return true
    }
    if (event is MouseEvent && parent != null && !parent.focused &&
        (event.event == Mouse.button2Click ||
         event.event == Mouse.button3Click)) return false
    return super.handle(event)
  }
}

class ClassicFooter is Container {
  construct new(hints, helpAvailable, onFocus, onCommit, onCancel) {
    super()
    activitySensitive = false
    _comment = ""
    _hints = hints
    _helpAvailable = helpAvailable
    _paintedHints = null
    _paintedHelp = false
    _onCommit = onCommit
    _onCancel = onCancel
    _input = CommentInput.new(onFocus)
    _input.helpText = "# Entry Comment\n\nEdit the note shown when this entry is selected. Enter saves the comment. " +
        "Tab saves and moves to Settings. Shift-Tab saves and returns to the directory. Escape discards the edit."
    _input.keyHints = [["Enter", "Save"], ["Tab", "Settings"], ["Esc", "Cancel"]]
    _input.maxLen = 1023
    _input.onSubmit = Fn.new {|value| _onCommit.call(value, 0) }
    add(_input)
  }

  gatesActiveLayer { true }

  comment=(value) {
    _comment = value == null ? "" : value
    _input.passiveValue = _comment
    markDirty()
  }

  value { _input.value }

  selectComment() {
    _input.value = _comment
    _input.selectAll()
  }

  paintHints_(sf) {
    var x = 4
    if (_paintedHelp && !hintsContainHelp_) {
      Painter.text(sf, x, 1, "F1", style("classic.hotkey"), bounds.w - x)
      x = x + 2
      Painter.text(sf, x, 1, " Help  ", style("classic.hint"),
          bounds.w - x)
      x = x + 7
    }
    if (_paintedHints == null) return
    for (hint in _paintedHints) {
      if (x >= bounds.w) return
      var key = hint[0]
      var action = " " + hint[1] + "  "
      Painter.text(sf, x, 1, key, style("classic.hotkey"), bounds.w - x)
      x = x + key.count
      if (x >= bounds.w) return
      Painter.text(sf, x, 1, action, style("classic.hint"), bounds.w - x)
      x = x + action.count
    }
  }

  hintsContainHelp_ {
    if (_paintedHints == null) return false
    for (hint in _paintedHints) {
      if (hint[0] == "F1") return true
    }
    return false
  }

  draw() {
    var hints = _hints.call()
    var help = _helpAvailable.call()
    if (hints != _paintedHints || help != _paintedHelp) {
      _paintedHints = hints
      _paintedHelp = help
      markDirty()
    }
    return super.draw()
  }

  onPaint_() {
    var sf = surface
    Painter.fill(sf, Rect.new(0, 0, bounds.w, 1), " ",
        focused ? style("default") : style("classic.comment"))
    if (bounds.h < 2) {
      compositeChildren_()
      return
    }
    Painter.fill(sf, Rect.new(0, 1, bounds.w, bounds.h - 1), " ",
        style("classic.hint"))

    paintHints_(sf)
    compositeChildren_()
  }

  handle(event) {
    if (event is KeyEvent && event.shortcut_ == Key.tab) {
      _onCommit.call(_input.value, 1)
      return true
    }
    if (event is KeyEvent && event.shortcut_ == Key.chord_(Key.tab, Mod.shift)) {
      _onCommit.call(_input.value, -1)
      return true
    }
    if (event is KeyEvent && event.shortcut_ == Key.escape) {
      _input.value = _comment
      _onCancel.call()
      return true
    }
    return super.handle(event)
  }

  bounds=(value) {
    super.bounds = value
    _input.bounds = Rect.new(value.x + 2, value.y,
        (value.w - 4).max(1), 1)
  }
}

class MainPane is Pane {
  construct new(onFocus) {
    super()
    _onFocus = onFocus
  }

  handle(event) {
    if (event is MouseEvent && bounds != null &&
        bounds.contains(event.startX, event.startY) &&
        event.event == Mouse.button1Click) {
      var active = focused
      var activate = _onFocus.call()
      if (!active && activate != true) return true
    }
    return super.handle(event)
  }
}

class MainList is ListView {
  construct new(onFocus, onCycle, onComment, commentKey, onSwitchPane,
      onInsert, onDelete) {
    super()
    _onFocus = onFocus
    _onCycle = onCycle
    _onComment = onComment
    _commentKey = commentKey
    _onSwitchPane = onSwitchPane
    _onInsert = onInsert
    _onDelete = onDelete
    _onInactiveWheel = null
  }

  onInactiveWheel=(fn) { _onInactiveWheel = fn }

  handle(event) {
    if (event is MouseEvent && bounds != null &&
        bounds.contains(event.startX, event.startY) &&
        event.event == Mouse.button1Click) {
      var active = parent != null && parent.focused
      var activate = _onFocus.call()
      if (!active && activate != true) return true
    }
    if (event is MouseEvent && parent != null && !parent.focused &&
        (event.event == Mouse.wheelUp ||
         event.event == Mouse.wheelDown)) {
      if (_onInactiveWheel != null) _onInactiveWheel.call(event)
      return true
    }
    if (_onComment != null && event is KeyEvent &&
        event.shortcut_ == _commentKey) {
      _onComment.call()
      return true
    }
    if (_onSwitchPane != null && event is KeyEvent &&
        (event.shortcut_ == Key.left || event.shortcut_ == Key.right)) {
      _onSwitchPane.call()
      return true
    }
    if (_onCycle != null && event is KeyEvent &&
        event.codepoint == 0x3C) {
      _onCycle.call(-1)
      return true
    }
    if (_onCycle != null && event is KeyEvent &&
        event.codepoint == 0x3E) {
      _onCycle.call(1)
      return true
    }
    if (event is KeyEvent && event.codepoint == 0x2B) {
      if (_onInsert != null) _onInsert.call()
      return true
    }
    if (event is KeyEvent && event.codepoint == 0x2D) {
      if (_onDelete != null) _onDelete.call()
      return true
    }
    return super.handle(event)
  }
}

class SettingsList is MainList {
  construct new(onFocus, onComment, onSwitchPane) {
    super(onFocus, null, onComment, Key.chord_(Key.tab, Mod.shift),
        onSwitchPane, null, null)
  }

  searchTextFor_(row) { row[1] }

  formatItem(row, width) {
    return row[2] ? MenuUi.submenuLabel(row[1], width) : row[1]
  }

  handle(event) {
    if (event is KeyEvent && event.shortcut_ == Key.right && selectedItem != null && selectedItem[2]) {
      return super.handle(KeyEvent.new(Key.enter))
    }
    return super.handle(event)
  }
}

class DosMainList is MainList {
  construct new(onFocus, onCycle, onComment, commentKey, onSwitchPane, onInsert, onDelete) {
    super(onFocus, onCycle, onComment, commentKey, onSwitchPane, onInsert, onDelete)
    _records = {}
    _horizontalOffset = 0
    _focus = onFocus
  }
  horizontalOffset { _horizontalOffset.min((DosTable.minimumWidth - innerWidth).max(0)) }
  draw() {
    if (_horizontalOffset != horizontalOffset) {
      _horizontalOffset = horizontalOffset
      markDirty()
    }
    return super.draw()
  }
  handle(event) {
    if (event is KeyEvent && (event.shortcut_ == Key.left || event.shortcut_ == Key.right) && innerWidth < DosTable.minimumWidth) {
      var delta = event.shortcut_ == Key.left ? -8 : 8
      _horizontalOffset = (horizontalOffset + delta).max(0).min(DosTable.minimumWidth - innerWidth)
      markDirty()
      return true
    }
    if (event is MouseEvent && bounds != null && bounds.contains(event.startX, event.startY) &&
        (event.event == Mouse.button1Click || event.event == Mouse.button1DblClick)) {
      var x = event.startX - bounds.x
      if (!scrollbarVisible_ || (x != scrollbarColumn_ && x != separatorColumn_)) {
        _focus.call()
        var index = scrollTop + event.startY - bounds.y
        if (index >= 0 && index < count) {
          selected = index
          if (event.event == Mouse.button1DblClick) super.handle(KeyEvent.new(Key.enter))
        }
        return true
      }
    }
    return super.handle(event)
  }
  entries=(entries) {
    _records = {}
    for (entry in entries) _records[entry.name] = entry
    markDirty()
  }
  formatItem(item, width) {
    var text = _records.containsKey(item) ? DosTable.row(_records[item], width) : item
    return DosTable.viewport(text, horizontalOffset, width)
  }
  searchTextFor_(item) {
    return _records.containsKey(item) ? DosTable.values(_records[item]).join(" ") : item
  }
}

class MainMenuEventApp is App {
  construct new(afterDispatch) {
    super()
    _afterDispatch = afterDispatch
  }

  dispatchSync_(event) {
    var result = super.dispatchSync_(event)
    _afterDispatch.call()
    return result
  }
}

class MainMenuApp {
  construct new(current, connected) {
    _dos = Menu.settings.mainUi == 1
    _switchUI = false
    var view = MainMenu.view_(connected)
    var lastSearch = view == null ? "" : view[3]
    if (connected) {
      var offline = MainMenu.view_(false) || Menu.inheritedView_
      if (offline != null) view = offline
    }
    _app = MainMenuEventApp.new(Fn.new { _consoleIndicator.refresh() })
    _app.menuPanels = _dos
    _connected = connected
    _current = current
    _result = null
    _entries = []
    _selected = null
    _clipboard = null
    _clipboardSource = null
    _confirmingExit = false
    _commentReturn = null
    _restoreScrollTop = view == null ? null : view[2]
    _centerCurrent = false
    _settingRows = SettingsMenu.rows(_connected)

    var backdropClass = _dos ? DosBackdrop : ClassicBackdrop
    _backdrop = backdropClass.new()
    _backdrop.visible = _dos || !_connected
    _app.root.add(_backdrop)

    _directory = MainPane.new(Fn.new { focusDirectory_() })
    _directory.helpText = directoryHelp_()
    _directory.keyHints = directoryHints_()
    _directory.onClose = Fn.new { exit_(false) }
    _app.root.add(_directory)

    var listClass = _dos ? DosMainList : MainList
    _list = listClass.new(Fn.new { focusDirectory_() },
        Fn.new {|delta| cycleSort_(delta) },
        Fn.new { focusComment_(1) }, Key.tab,
        Fn.new { focusSettings_() }, Fn.new { add_() },
        Fn.new { delete_() })
    _list.lastSearch = lastSearch
    _list.onChange = Fn.new {|index, item|
      _selected = index != null && index >= 0 &&
          index < _entries.count ? _entries[index] : null
      updateWindowTitle_()
      _footer.comment = _selected == null ? "" : _selected.profile.comment
    }
    _list.onSelect = Fn.new {|index, item|
      if (index == _entries.count) {
        add_()
      } else if (_connected) {
        edit_()
      } else {
        connect_()
      }
    }
    _directory.add(_list)
    _heading = DosHeading.new(_list)
    _heading.visible = _dos
    _directory.add(_heading)

    var footerClass = _dos ? DosFooter : ClassicFooter
    _footer = footerClass.new(Fn.new { _app.keyHints },
        Fn.new { _app.helpAvailable },
        Fn.new { focusComment_(0) },
        Fn.new {|value, destination| finishComment_(value, destination) },
        Fn.new { cancelComment_() })
    _app.root.add(_footer)
    if (_dos) _footer.onActivate = Fn.new {|key| activateDosHint_(key) }

    _settings = MainPane.new(Fn.new { focusSettings_() })
    _settings.title = "SyncTERM Settings"
    if (_dos) {
      _settings.focusable = false
    } else {
      _settings.menuDepth_ = 0
    }
    _settings.helpText = SettingsMenu.helpText(_connected)
    _settings.keyHints = settingsHints_()
    _settings.onClose = Fn.new { exit_(false) }
    _app.root.add(_settings)

    _settingsList = SettingsList.new(Fn.new { focusSettings_() },
        Fn.new { focusComment_(-1) }, Fn.new { focusDirectory_() })
    _settingsList.items = _settingRows
    _settingsList.onSelect = Fn.new {|index, row| settingsAction_(row[0]) }
    _settings.add(_settingsList)

    _consoleIndicator = ConsoleIndicator.new()
    _app.root.add(_consoleIndicator)
    if (_dos) {
      _app.root.keyHints = _directory.keyHints
      _app.root.helpText = _directory.helpText
    }
    _app.onError = Fn.new {|fiber|
      System.print("menu UI error: " + fiber.error)
      REPL.printTrace_(fiber)
      _consoleIndicator.refresh()
    }

    var inactiveWheel = Fn.new {|event| routeWheel_(event) }
    _list.onInactiveWheel = inactiveWheel
    _settingsList.onInactiveWheel = inactiveWheel

    _app.onLayout = Fn.new {|width, height| layout_(width, height) }
    _app.onUnhandledMouse = Fn.new {|event, hit|
      backgroundMouse_(event, hit)
    }
    bind_(Key.escape, Fn.new { exit_(false) })
    if (_dos) bind_(Key.f4, Fn.new { focusSettings_() })
    var openConsole = Fn.new {|event| console_() }
    _app.bind(96, Mod.control, openConsole)
    if (Screen.checked_(Host.localControlKeys)) _app.bind(113, Mod.control, openConsole)
    bindDirectory_(Key.f2, Fn.new {
      if (_selected != null) edit_()
    })
    bindDirectory_(Key.chord_(101, Mod.control), Fn.new { edit_() })
    bindDirectory_(Key.insert, Fn.new { add_() })
    bindDirectory_(Key.delete, Fn.new { delete_() })
    bindDirectory_(Key.delChar, Fn.new { delete_() })
    bindDirectory_(Key.chord_(115, Mod.control), Fn.new { sort_() })
    bindDirectory_(Key.f5, Fn.new { copy_() })
    bindDirectory_(Key.chord_(Key.insert, Mod.control), Fn.new { copy_() })
    bindDirectory_(Key.f6, Fn.new { paste_() })
    bindDirectory_(Key.chord_(Key.insert, Mod.shift), Fn.new { paste_() })
    if (!_connected) bindDirectory_(Key.chord_(100, Mod.control), Fn.new { quick_() })
    if (!_connected) {
      bind_(Key.chord_(98, Mod.command), Fn.new { OfflineScrollbackView.show(_app) })
    }
    for (command in MainMenu.commands_) bindCommand_(command)
    _app.root.focusedIndex = 1
    var preferred = current
    if (preferred == null && view != null) preferred = view[0]
    var fallback = view == null || view[1] == null ? 0 : view[1]
    refresh_(preferred, fallback)
    _centerCurrent = connected && view == null && _selected != null &&
        _selected.name == current
  }

  switchingUI { _switchUI }

  view_ {
    var name = _switchName
    if (!_switchUI && _selected != null) name = _selected.name
    return [name, _list.selected, _list.scrollTop, _list.lastSearch]
  }

  bindCommand_(command) {
    bind_(command[0], Fn.new {
      command[3].call(_app, _connected)
    })
  }

  bind_(key, fn) {
    _app.bind(key, Fn.new {|event|
      if (_app.modalStack.count == 0) fn.call()
    })
  }

  bindDirectory_(key, fn) {
    bind_(key, Fn.new {
      if (_dos || _app.root.focusedChild == _directory) fn.call()
    })
  }

  run() {
    _app.runSync()
    return _result
  }

  console_() {
    WrenConsole.run("main_menu")
    _consoleIndicator.refresh()
  }

  directoryHelp_() {
    var action = "Connect to the selected entry"
    var consoleKey = Screen.checked_(Host.localControlKeys) ? "Ctrl-Q" : "Ctrl-`"
    if (_connected) action = "Edit the selected entry"
    var text = "# SyncTERM Directory\n\n" +
        "Personal entries keep the address, login details and terminal settings for each BBS. " +
        "To customize a read-only system entry, edit it and accept the offer to make a personal copy.\n\n" +
        "## Commands\n\n" +
        "Enter\n:  %(action)\n" +
        "F2 or Ctrl-E\n:  Edit the selected entry\n" +
        "Insert or +\n:  Add a new personal entry\n" +
        "Blank final row\n:  Add a new personal entry\n" +
        "Delete or -\n:  Remove the selected personal entry\n" +
        "F5 / Ctrl-Insert\n:  Copy an entry\n" +
        "F6 / Shift-Insert\n:  Paste an entry\n" +
        "Ctrl-S\n:  Manage sort profiles\n" +
        "< / >\n:  Cycle through sort profiles\n" +
        (_dos ? "Tab\n:  Move between the directory and bottom command bar\nLeft / Right, Enter\n:  Choose and run a focused command\nF4\n:  Open full-page Settings\nMouse\n:  Click a command or select a row; double-click a row to activate" : "Tab\n:  Edit the selected comment, then move to settings")
    if (!_connected) {
      text = text + "\nCtrl-D\n:  Quick-connect to an address or URL\n" +
          "Alt-B\n:  View the scrollback from the last session"
    }
    for (command in MainMenu.commands_) {
      text = text + "\n%(command[1])\n:  %(command[2])"
    }
    return text + "\n\n" +
        "## Window Keys\n\n" +
        "%(consoleKey)\n:  Open the Wren console\n" +
        "Alt-Left / Alt-Right\n:  Snap to the next smaller or larger width\n" +
        "Alt-Home\n:  Center the window when supported\n" +
        "Alt-Enter\n:  Toggle full-screen mode when available\n" +
        "Alt-Left Mouse Drag (Wayland)\n:  Move an undecorated window\n\n" +
        "## List Keys\n\n" +
        "Ctrl-F\n:  Find text in the current list\n" +
        "Ctrl-G\n:  Repeat the last search"
  }

  directoryHints_() {
    var hints = [
      ["F1", "Help"], ["F2", "Edit Item"], ["F5", "Copy"]
    ]
    if (_dos) {
      hints.insert(1, ["Enter", _connected ? "Edit" : "Connect"])
      hints.add(["F4", "Settings"])
      hints.add(["Ctrl-F", "Find"])
    }
    if (_clipboard != null) hints.add(["F6", "Paste"])
    hints.add(["INS", "Add"])
    hints.add(["DEL", "Delete"])
    if (_connected || !Menu.kiosk) hints.add(["Esc", "Exit"])
    return hints
  }

  settingsHints_() {
    var hints = [["F1", "Help"], ["Enter", "Open"]]
    if (_connected || !Menu.kiosk) hints.add(["Esc", "Exit"])
    return hints
  }

  activateDosHint_(label) {
    var keys = {
      "F1": Key.f1, "Enter": Key.enter, "F2": Key.f2,
      "F4": Key.f4, "F5": Key.f5, "F6": Key.f6,
      "Ctrl-F": 102, "INS": Key.insert, "DEL": Key.delete,
      "Esc": Key.escape
    }
    var key = keys[label]
    if (key == null) return
    focusDirectory_()
    _app.dispatchKey_(KeyEvent.new(key, label == "Ctrl-F" ? Mod.control : 0))
  }

  focusDirectory_() {
    if (!_dos && _app.root.focusedChild == _footer) {
      var activate = _commentReturn == _directory
      finishComment_(_footer.value, -1)
      return activate
    }
    _app.root.focusedIndex = 1
    updateWindowTitle_()
    return false
  }

  focusComment_(fallback) {
    if (_dos) {
      _app.root.focusedIndex = _app.root.children.indexOf(_footer)
      return false
    }
    if (_selected == null || Host.safeMode) {
      if (fallback == 0) return false
      if (fallback > 0) {
        focusSettings_()
      } else {
        focusDirectory_()
      }
      return false
    }
    _commentReturn = fallback == 0 ? _app.root.focusedChild : _directory
    _footer.comment = _selected.profile.comment
    _footer.selectComment()
    _app.root.focusedIndex = 2
    return true
  }

  focusSettings_() {
    if (_dos) {
      settingsAction_(4)
      return false
    }
    if (_app.root.focusedChild == _footer) {
      var activate = _commentReturn == _settings
      finishComment_(_footer.value, 1)
      return activate
    }
    _app.root.focusedIndex = 3
    updateWindowTitle_()
    return false
  }

  cancelComment_() {
    if (_commentReturn == _settings) {
      _app.root.focusedIndex = 3
    } else {
      _app.root.focusedIndex = 1
    }
    _commentReturn = null
    updateWindowTitle_()
  }

  updateWindowTitle_() {
    var focused = _app.root.focusedChild
    if (focused == _footer) return
    if (focused == _settings) {
      Screen.optional_(Menu.showEntry(null))
    } else {
      Screen.optional_(Menu.showEntry(_selected))
    }
  }

  routeWheel_(event) {
    var up = event.event == Mouse.wheelUp
    var down = event.event == Mouse.wheelDown
    if (!up && !down) return false
    var focused = _app.root.focusedChild
    if (focused == _directory) {
      for (i in 0...event.wheelY.abs.max(1)) {
        if (up) {
          _list.up()
        } else {
          _list.down()
        }
      }
      return true
    }
    if (focused == _settings) {
      for (i in 0...event.wheelY.abs.max(1)) {
        if (up) {
          _settingsList.up()
        } else {
          _settingsList.down()
        }
      }
      return true
    }
    return true
  }

  backgroundMouse_(event, hit) {
    if (event.event == Mouse.wheelUp ||
        event.event == Mouse.wheelDown) return routeWheel_(event)
    if (event.event != Mouse.button1Click) return false
    if (hit != _app.root && hit != _backdrop) return false
    if (_dos) return true
    var focused = _app.root.focusedChild
    if (focused == _directory) {
      focusSettings_()
    } else if (focused == _settings) {
      focusDirectory_()
    } else if (_commentReturn == _directory) {
      finishComment_(_footer.value, 1)
    } else {
      finishComment_(_footer.value, -1)
    }
    return true
  }

  longest_(rows) {
    var length = 0
    for (row in rows) {
      var text = row is List ? row[1] : row
      if (text.bytes.count > length) length = text.bytes.count
    }
    return length
  }

  layout_(width, height) {
    if (_dos) {
      _backdrop.bounds = Rect.new(1, 1, width, height)
      _consoleIndicator.bounds = Rect.new(width, 1, 1, 1)
      _settings.visible = false
      _directory.bounds = Rect.new(1, 2, width, (height - 4).max(4))
      _directory.shadow = false
      var inner = _directory.innerBounds
      _heading.bounds = Rect.new(inner.x, inner.y, inner.w, 1)
      _list.bounds = Rect.new(inner.x, inner.y + 1, inner.w, (inner.h - 1).max(1))
      _footer.bounds = Rect.new(1, height - 2, width, 3)
      if (_restoreScrollTop != null) {
        _list.scrollTop = _restoreScrollTop
        _list.ensureVisible_()
        _restoreScrollTop = null
      }
      return
    }
    _backdrop.bounds = Rect.new(1, 1, width, height)
    _consoleIndicator.bounds = Rect.new(width, 1, 1, 1)
    _footer.bounds = Rect.new(1, height - 1, width, 2)

    var settingH = (_settingRows.count + 4).min(height - 5)
    // Frame, list insets, a space and the submenu marker.
    var settingW = (longest_(_settingRows) + 6).max(21)
    if (settingH < _settingRows.count + 4) settingW = settingW + 1
    var titleW = _directory.title.bytes.count + 4
    var labels = []
    for (bbs in _entries) labels.add(bbs.name)
    var directoryW = (longest_(labels) + 5).max(titleW)
    var directoryH = (_entries.count + 5).min(height - 5).max(5)
    var leftMargin = width >= 80 ? 5 : 1
    var rightMargin = width >= 80 ? 4 : 0
    var stacked = width < settingW + 28 + leftMargin + rightMargin

    if (stacked) {
      var paneW = (width - 2).max(12)
      settingW = paneW
      directoryW = paneW
      settingH = settingH.min((height - 8).max(5))
      directoryH = directoryH.min((height - 3 - settingH).max(5))
      _directory.bounds = Rect.new(2, 2, directoryW, directoryH)
      _settings.bounds = Rect.new(2, 2 + directoryH, settingW, settingH)
      _directory.shadow = false
      _settings.shadow = false
    } else {
      settingW = settingW.min(width - leftMargin - rightMargin)
      var settingsX = width - rightMargin - settingW + 1
      directoryW = directoryW.min(settingsX - leftMargin)
      var directoryY = 3 + (((height - directoryH) / 2).floor - 4).max(0)
      var settingsY = (1 + ((height - settingH) / 2).floor).max(2)
      _directory.bounds = Rect.new(leftMargin, directoryY,
          directoryW, directoryH)
      _settings.bounds = Rect.new(settingsX, settingsY,
          settingW, settingH)
      _directory.shadow = width >= 80
      _settings.shadow = width >= 80
    }
    _list.bounds = _directory.innerBounds
    _settingsList.bounds = _settings.innerBounds
    if (_centerCurrent) {
      _list.scrollTop = _list.selected - (_list.bounds.h / 2).floor
      _centerCurrent = false
    }
    // Restore only after layout gives scrollTop a real viewport to clamp to.
    // A reordered or shortened directory must still leave selection visible.
    if (_restoreScrollTop != null) {
      _list.scrollTop = _restoreScrollTop
      if (_connected) {
        _list.centerSelectedIfHidden_()
      } else {
        _list.ensureVisible_()
      }
      _restoreScrollTop = null
    }
  }

  refresh_(preferred) { refresh_(preferred, 0) }

  refresh_(preferred, fallback) {
    _entries = Menu.entries
    if (_dos) _list.entries = _entries
    var labels = []
    var searchKeys = []
    var selected = fallback.max(0)
    for (i in 0..._entries.count) {
      var bbs = _entries[i]
      labels.add(bbs.name)
      searchKeys.add(bbs.searchKey)
      if (preferred != null && bbs.name == preferred) selected = i
    }
    if (Menu.canAppendEntry) {
      labels.add("")
      searchKeys.add("")
    }
    _list.items = labels
    _list.searchKeys = _dos ? null : searchKeys
    if (labels.count > 0) _list.selected = selected.min(labels.count - 1)
    if (_entries.count == 0) {
      _selected = null
      Screen.optional_(Menu.showEntry(null))
      _footer.comment = ""
    }
    var profiles = Menu.sortProfiles
    var active = Menu.activeSortProfile
    if (active >= 0 && active < profiles.count) {
      _directory.title = "Directory: %(profiles[active][0])"
    } else {
      _directory.title = "Directory (%(_entries.count) items)"
    }
    updateWindowTitle_()
    _app.root.markDirty()
  }

  connect_() {
    if (_selected == null) return
    _result = _selected
    _app.quit()
  }

  safeModeHelp_(operation) {
    if (operation == "quick") {
      return "# Cannot Quick-Connect in safe mode\n\n" +
          "SyncTERM is currently running in safe mode. This means you " +
          "cannot use the Quick-Connect feature."
    }
    var action = "edit the directory"
    if (operation == "add") action = "add to the directory"
    if (operation == "remove") action = "remove from the directory"
    return "# Cannot edit list in safe mode\n\n" +
        "SyncTERM is currently running in safe mode. This means you " +
        "cannot %(action)."
  }

  mutable_(operation) {
    if (!Host.safeMode) return true
    Alert.show(_app, "Safe Mode",
        "Cannot edit list in safe mode", safeModeHelp_(operation))
    return false
  }

  systemCopyHelp_() {
    return "# Copy from system directory\n\n" +
        "This entry was loaded from the system directory. In order to " +
        "edit it, it must be copied into your personal directory."
  }

  maxListHelp_() {
    return "# Max List size reached\n\n" +
        "The total combined size of loaded entries is currently the " +
        "highest supported size. You must delete entries before adding " +
        "more."
  }

  systemDeleteHelp_() {
    return "# Cannot delete from system list\n\n" +
        "This entry was loaded from the system-wide list and cannot be " +
        "deleted."
  }

  emptyDeleteHelp_() {
    return "# Calming down\n\n" +
        "## Some handy tips on calming down\n\n" +
        "Close your eyes, imagine yourself alone on a brilliant white " +
        "beach. Picture the palm trees up towards the small town. " +
        "Glory in the deep blue of the perfectly clean ocean. Feel the " +
        "plush comfort of your beach towel. Enjoy the shade of your " +
        "satellite internet feed which envelops your head, keeping you " +
        "cool. Set your TEMPEST rated laptop aside on the beach, knowing " +
        "it is completely impervious to anything on the beach. Reach " +
        "over to your fridge, grab a cold one. Watch the seagulls in " +
        "their dance."
  }

  editEntry_(first, isNew) {
    if (_dos) {
      var result = DosForms.entry(_app, first, false, isNew)
      return result == null ? first.name : result.name
    }
    var current = first
    var currentIsNew = isNew
    var finalName = first.name
    var selected = 0
    while (current != null) {
      var result = BbsEditor.editNavigable(_app, current, false,
          currentIsNew, selected)
      if (!result[0]) return finalName
      selected = result[2]
      finalName = current.name
      if (result[1] == 0) return finalName
      var entries = Menu.entries
      if (entries.count == 0) return finalName
      var index = 0
      for (i in 0...entries.count) {
        if (entries[i].name == finalName) index = i
      }
      index = ((index + result[1]) % entries.count + entries.count) % entries.count
      current = entries[index]
      currentIsNew = false
    }
    return finalName
  }

  edit_() {
    if (_selected == null) {
      if (_list.selected == _entries.count) add_()
      return
    }
    if (!mutable_("edit")) return
    var bbs = _selected
    if (_dos) {
      if (bbs.readOnly && !Confirm.show(_app, "Copy from system directory?", systemCopyHelp_())) return
      var result = DosForms.entry(_app, bbs, false, false)
      refresh_(result == null ? bbs.name : result.name)
      return
    }
    if (bbs.readOnly) {
      if (!Confirm.show(_app, "Copy from system directory?",
          systemCopyHelp_())) return
      var name = bbs.name
      bbs = Menu.copy(bbs, name)
      if (bbs is MenuError) {
        Alert.show(_app, "Copy Failed",
            bbs.message)
        return
      }
      name = editEntry_(bbs, true)
      refresh_(name)
      return
    }
    var name = editEntry_(bbs, false)
    refresh_(name)
  }

  finishComment_(value, destination) {
    var bbs = _selected
    if (bbs != null && value != bbs.profile.comment) {
      if (bbs.readOnly) {
        if (Confirm.show(_app, "Copy from system directory?",
            systemCopyHelp_())) {
          bbs = Menu.copy(bbs, bbs.name)
        } else {
          bbs = null
        }
      }
      if (bbs == null || bbs is MenuError) {
        if (bbs is MenuError) Alert.show(_app, "Entry Comment", bbs.message)
        _footer.comment = _selected.profile.comment
      } else {
        var name = bbs.name
        bbs.profile.comment = value
        var error = bbs.save()
        if (error != null) {
          Alert.show(_app, "Entry Comment",
              error.message)
        }
        refresh_(name)
      }
    }
    if (destination > 0 ||
        (destination == 0 && _commentReturn == _settings)) {
      _app.root.focusedIndex = 3
    } else {
      _app.root.focusedIndex = 1
    }
    _commentReturn = null
    updateWindowTitle_()
  }

  add_() {
    if (!Menu.canAppendEntry) {
      Alert.show(_app, "New Entry", "Max List size reached!",
          maxListHelp_())
      return
    }
    if (!mutable_("add")) return
    var preferred = _selected == null ? null : _selected.name
    if (_dos) {
      var result = DosForms.entry(_app, Menu.defaults, false, true)
      refresh_(result == null ? preferred : result.name)
      return
    }
    var name = ""
    while (true) {
      name = MenuUi.prompt(_app, "New Entry", "Entry name", name, 30,
          false, entryNameHelp_())
      if (name == null || name.count == 0) return
      if (Menu.nameAvailable(name)) break
      BbsEditor.showNameError(_app, "New Entry", name)
    }
    var bbs = Menu.create(name)
    if (bbs is MenuError) {
      Alert.show(_app, "New Entry",
          bbs.message)
      return
    }

    var type = BbsEditor.chooseConnectionType(_app, bbs.profile.connType)
    if (type == null) {
      bbs.delete()
      refresh_(preferred)
      return
    }
    var detect = type == ConnType.unknown
    var selectedPort = null
    if (!detect) {
      bbs.profile.connType = type
      var port = Menu.defaultPort(type)
      if (type == ConnType.dModem || (port >= 1 && port <= 65535)) bbs.profile.port = port
    }

    var label = addressLabel_(type)
    var address = bbs.profile.addr
    while (true) {
      address = MenuUi.prompt(_app, "New Entry", label, address, 64,
          false, addAddressHelp_(type))
      if (address == null || address.count == 0) {
        bbs.delete()
        refresh_(preferred)
        return
      }
      if (!addressCanContainPort_(type)) break
      var parsed = splitAddressPort_(address)
      if (parsed == null) {
        Alert.show(_app, "New Entry",
            "The TCP port must be a decimal number from 1 through 65535.")
        continue
      }
      address = parsed[0]
      selectedPort = parsed[1]
      if (selectedPort != null) bbs.profile.port = selectedPort
      break
    }
    bbs.profile.addr = address
    if (detect) {
      var draft = BbsEditor.draft_(bbs)
      if (!BbsEditor.autodetect(_app, draft, selectedPort, null) || !BbsEditor.update_(_app, bbs, draft, false)) {
        bbs.delete()
        refresh_(preferred)
        return
      }
    }
    var error = bbs.save()
    if (error != null) {
      Alert.show(_app, "New Entry", error.message)
      bbs.delete()
      refresh_(preferred)
      return
    }
    refresh_(name)
  }

  delete_() {
    if (_selected == null) {
      if (_list.selected == _entries.count && Menu.canAppendEntry) {
        Alert.show(_app, "Delete Entry", "It's gone, calm down man!",
            emptyDeleteHelp_())
      }
      return
    }
    if (!mutable_("remove")) return
    if (_selected.readOnly) {
      Alert.show(_app, "Delete Entry",
          "Cannot delete system list entries", systemDeleteHelp_())
      return
    }
    var name = _selected.name
    var selected = _list.selected
    if (!Confirm.show(_app, "Delete %(name)?")) return
    var error = _selected.delete()
    if (error != null) {
      Alert.show(_app, "Delete Entry", error.message)
      return
    }
    refresh_(null, selected)
  }

  copy_() {
    if (_selected == null) return
    if (!mutable_("edit")) return
    _clipboard = BbsEditor.draft_(_selected)
    _clipboardSource = _selected.source
    _directory.keyHints = directoryHints_()
    if (_dos) {
      _app.root.keyHints = _directory.keyHints
      _footer.keyHints = _directory.keyHints
    }
  }

  paste_() {
    if (_clipboard == null) return
    if (!mutable_("edit")) return
    var preferred = _selected == null ? null : _selected.name
    var name = _clipboard["name"]
    if (_clipboardSource == BBSListSource.personal) {
      while (true) {
        name = MenuUi.prompt(_app, "Paste Entry",
            "New personal entry name", name, 30, false, entryNameHelp_())
        if (name == null || name.count == 0) return
        if (pasteNameAvailable_(name)) break
        BbsEditor.showNameError(_app, "Paste Entry", name)
      }
    }
    var bbs = Menu.create(name)
    if (bbs is MenuError) {
      Alert.show(_app, "Paste Entry",
          bbs.message)
      return
    }
    var draft = {}
    for (key in _clipboard.keys) draft[key] = _clipboard[key]
    draft["palette"] = _clipboard["palette"].toList
    draft["name"] = name
    if (!BbsEditor.apply_(_app, bbs, draft, false)) {
      bbs.delete()
      refresh_(preferred)
      return
    } else {
      name = editEntry_(bbs, false)
      _clipboard = null
      _clipboardSource = null
      _directory.keyHints = directoryHints_()
      if (_dos) {
        _app.root.keyHints = _directory.keyHints
        _footer.keyHints = _directory.keyHints
      }
    }
    refresh_(name)
  }

  pasteNameAvailable_(name) {
    if (!Menu.nameAvailable(name)) return false
    for (bbs in Menu.entries) {
      if (MenuUi.namesEqual(bbs.name, name)) return false
    }
    return true
  }

  quick_() {
    if (!mutable_("quick")) return
    var url = MenuUi.prompt(_app, "Quick Connect", "Address or URL", "",
        2304, false,
        "# SyncTERM Quick Connect\n\n" +
        "Enter a host name or a URL. For Telnet over WebSocket, use " +
        "`ws+telnet://host[:port]/path?query` or `wss+telnet://host[:port]/path?query`.")
    if (url == null || url.count == 0) return
    var bbs = Menu.quickConnect(url)
    if (bbs == null) {
      Alert.show(_app, "Quick Connect", "The address could not be parsed.")
      return
    }
    _result = bbs
    _app.quit()
  }

  entryNameHelp_() {
    return "# Directory Entry Name\n\n" +
        "Enter the name of the entry as it is to appear in the directory."
  }

  addressLabel_(type) {
    if (type == ConnType.dModem) return "Phone or SIP URI"
    if (type == 7) return "Phone Number"
    if (type == 8 || type == 9) return "Device Name"
    if (type == 10) return "Command"
    return "Address"
  }

  addressCanContainPort_(type) {
    return type == ConnType.unknown || BbsEditor.network_(type)
  }

  splitAddressPort_(address) {
    var colon = address.indexOf(":")
    if (colon <= 0) return [address, null]
    if (colon + 1 >= address.bytes.count) return null
    if (address.indexOf(":", colon + 1) >= 0) return [address, null]
    var portText = address[(colon + 1)...address.bytes.count]
    for (i in 0...portText.bytes.count) {
      var digit = portText.bytes[i]
      if (digit < 0x30 || digit > 0x39) return null
    }
    var port = Num.fromString(portText)
    if (port == null || port < 1 || port > 65535) return null
    return [address[0...colon], port]
  }

  addAddressHelp_(type) {
    if (type == ConnType.dModem) return BbsEditor.addressHelp_()
    var text = "# Address, Phone Number, Serial Port, or Command\n\n" +
        "Enter the hostname, IP address, phone number, or serial port " +
        "device of the system to connect to. For example: " +
        "`nix.synchro.net`.\n\nFor a Shell connection, enter the command " +
        "to run. Shell connections are available on Unix-like systems."
    if (addressCanContainPort_(type)) {
      text = text + "\n\nA TCP port may follow a single colon, such as " +
          "`bbs.example.net:2323`. The port must be a decimal number from " +
          "1 through 65535."
    }
    return text
  }

  settingsAction_(picked) {
    var preferred = _selected == null ? null : _selected.name
    var previousComment = _selected == null ? "" : _selected.profile.comment
    SettingsMenu.begin()
    var changed = false
    if (_dos && picked == 4) {
      changed = DosForms.settings(_app, _connected)
    } else if (_dos && picked == 1) {
      var result = DosForms.entry(_app, Menu.defaults, true, false)
      changed = !Host.safeMode && result != null
    } else {
      changed = SettingsMenu.runAction(_app, picked, _connected,
          Fn.new {|value| _footer.comment = value })
    }
    if ((Menu.settings.mainUi == 1) != _dos) {
      _switchName = preferred
      _switchUI = true
      _app.quit()
      return
    }
    _footer.comment = previousComment
    if (!changed) return
    if (SettingsMenu.passwordChanged) {
      MainMenu.password = SettingsMenu.directoryPassword
    }
    if (MainMenu.prepare()) {
      refresh_(preferred)
    }
  }

  sort_() {
    var preferred = _selected == null ? null : _selected.name
    SortProfiles.show(_app)
    refresh_(preferred)
  }

  cycleSort_(delta) {
    var profiles = Menu.sortProfiles
    if (profiles.count < 2) return
    var next = (Menu.activeSortProfile + delta) % profiles.count
    if (next < 0) next = next + profiles.count
    var preferred = _selected == null ? null : _selected.name
    var error = Menu.setActiveSortProfile(next)
    if (error == null) error = Menu.saveSortProfiles()
    if (error != null) Alert.show(_app, "Sort Profiles", error.message)
    refresh_(preferred)
  }

  exit_(quitApplication) {
    if (_app.root.focusedChild == _footer) {
      finishComment_(_footer.value, 0)
    }
    if (!quitApplication && (_connected || Host.returnToConnection_())) {
      if (!_app.closeModals()) return
      _app.quit()
      return
    }
    if (Menu.kiosk) return
    if (_confirmingExit) return
    var settings = Menu.settings
    var confirmed = true
    if (settings.confirmClose) {
      _confirmingExit = true
      confirmed = Confirm.show(_app, "Exit SyncTERM?")
      _confirmingExit = false
    }
    if (confirmed) {
      if (!_app.closeModals()) return
      Menu.quitApplication()
      _app.quit()
    }
  }
}

class MainMenu {
  static password { __password }
  static password=(value) { __password = value }

  // Keep only owned text and numeric view state, never generation-bound BBS
  // handles across prepare(). Connected editing starts from the offline
  // bookmark without replacing it when returning from a connection.
  static view_(connected) { connected ? __connectedView : __offlineView }

  static rememberView_(connected, view) {
    if (connected) {
      __connectedView = view
    } else {
      __offlineView = view
      Menu.saveView_(view[1] || 0, view[2])
    }
  }

  // Trusted auto/menu extensions register before MainMenu.run constructs the
  // controller. callback receives the active App and whether this directory
  // is being shown over a connected session.
  static registerCommand(key, keyName, description, callback) {
    registerCommand(key, 0, keyName, description, callback)
  }
  static registerCommand(key, modifiers, keyName, description, callback) {
    KeyEvent.new(key, modifiers)
    key = Key.chord_(key, modifiers)
    if (!(key is Num) || !key.isInteger || !(keyName is String) ||
        !(description is String) || !(callback is Fn)) {
      Fiber.abort("MainMenu.registerCommand: invalid command")
    }
    for (i in 0...commands_.count) {
      if (commands_[i][0] == key) {
        commands_[i] = [key, keyName, description, callback]
        return
      }
    }
    commands_.add([key, keyName, description, callback])
  }

  static commands_ {
    if (__commands == null) __commands = []
    return __commands
  }

  static drawBackdrop_() {
    var app = App.new()
    var backdropClass = Menu.settings.mainUi == 1 ? DosBackdrop : ClassicBackdrop
    var backdrop = backdropClass.new()
    var size = Screen.checked_(Screen.size)
    backdrop.bounds = Rect.new(1, 1, size[0], size[1])
    app.root.add(backdrop)
    app.drawAll_()
  }

  static prepare() {
    return prepare_(Host.exitRequested_)
  }

  static prepare_(atExit) {
    var status = Menu.load(__password)
    while (status != null && (status.code == IOErr.passwordRequired ||
        status.code == IOErr.decryptionFailed)) {
      var message = "Incorrect password.  Try again"
      if (status.code == IOErr.passwordRequired) {
        message = "Password for the personal directory"
      }
      var help = "# Encrypted List\n\nEnter the password used to encrypt " +
          "the personal directory."
      var password = atExit ?
          MenuUi.promptStandaloneAtExit("Directory Password", message,
              "", 1023, true, help) :
          MenuUi.promptStandalone("Directory Password", message, "",
              1023, true, help)
      if (password == null) return false
      status = Menu.load(password)
      if (status == null) __password = password
    }
    if (status != null) {
      if (atExit) {
        MenuUi.alertStandaloneAtExit("Directory Error",
            status.message)
      } else {
        MenuUi.alertStandalone("Directory Error", status.message)
      }
      return false
    }
    var warnings = Fiber.new { loadWarningsAutomatic_() }
    var message = warnings.try()
    if (warnings.error != null) {
      message = "The directory was loaded, but its warnings could not be retrieved. " +
          warnings.error.toString
    }
    if (warnings.error == null && message == __shownLoadWarnings) return true
    if (message != null) {
      var app = App.new()
      var pane = loadWarningsPane_(message, atExit, Popup.appMessageFont_(app))
      pane.onDismiss = Fn.new {|value| app.quit() }
      app.pushModal(pane)
      app.runSync()
    }
    // Keep owned text across reloads, never generation-bound directory views.
    // Retrieval failures must neither suppress errors nor acknowledge warnings.
    if (warnings.error == null) __shownLoadWarnings = message
    return true
  }

  static loadWarnings_() {
    return loadWarnings_(Menu.loadDiagnostics)
  }

  static loadWarningsAutomatic_() {
    var items = Menu.loadDiagnostics
    var show = items.any {|item|
      return item.source != BBSListSource.webSystem &&
          item.source != BBSListSource.webNamed
    }
    if (!show) return null
    return loadWarnings_(items)
  }

  static loadWarnings_(items) {
    if (items.count == 0) return null
    var lines = ["The directory was loaded, but some sources or entries need attention."]
    for (item in items) {
      var source = "Personal list"
      if (item.source == BBSListSource.shared) source = "Shared list"
      if (item.source == BBSListSource.webSystem) source = "System web list"
      if (item.source == BBSListSource.webNamed) source = "Named web list"
      if (item.sourceName != null) source = source + " — " + item.sourceName
      if (item.sectionName != null) source = source + " [" + item.sectionName + "]"
      lines.add(source + ": " + item.error.message)
    }
    return lines.join("\n\n")
  }

  static loadWarningsPane_(message, atExit, font) {
    var pane = StandaloneChoice.new(message, ["Continue"])
    pane.title = "Directory Warnings"
    pane.atExit = atExit
    pane.bounds = Popup.centeredTitledBounds_(pane.title, message, 2, 24, false, font)
    pane.selected = 0
    return pane
  }

  static passwordAction_(profile, action, name, source) {
    if (action == "resolve") return PasswordManager.resolve_(profile, name)
    if (!Host.safeMode && !prepare()) return null
    return PasswordManager.current(profile, name, source, action == "generate")
  }

  static offerSave(source, name) {
    if (!MenuUi.confirmStandaloneAtExit("Save Directory Entry",
        "Save this directory entry?")) return false
    while (!Menu.nameAvailable(name)) {
      name = MenuUi.promptStandaloneAtExit("Save Directory Entry",
          "Personal entry name", name, 30, false,
          "# Directory Entry Name\n\nEnter a unique name for the saved entry.")
      if (name == null || name.count == 0) return false
      if (!Menu.nameAvailable(name)) {
        BbsEditor.showNameErrorStandaloneAtExit("Save Directory Entry", name)
      }
    }
    if (Menu.settings.mainUi == 1) return DosForms.offerSave(source, name)
    var bbs = Menu.copy(source, name)
    if (bbs is MenuError) {
      MenuUi.alertStandaloneAtExit("Save Directory Entry",
          bbs.message)
      return false
    }
    return BbsEditor.editStandaloneAtExit(bbs, false, true)
  }

  static run(current, connected) {
    if (!prepare()) return null
    while (true) {
      var menu = MainMenuApp.new(current, connected)
      var result = menu.run()
      rememberView_(connected, menu.view_)
      if (!menu.switchingUI) return result
      current = menu.view_[0]
    }
  }
}

// Startup progress and alerts are displayed after the menu VM loads but
// before MainMenu.run() creates the interactive controller.
MainMenu.drawBackdrop_()
