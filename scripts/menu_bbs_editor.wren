import "syncterm" for ConnType, GraphicsMode, FilePickerOptions, Host, Input, IOErr, Key, KeyEvent, Mod,
    MouseEvent, TLSVersion, Profile, Error, Text, Screen, ScreenMode, Font, Codepage, DoorDetection
import "menu_password" for PasswordManager
import "log_help" for LogHelp
import "syncterm_menu" for Menu, DirectoryEntry
import "menu_ui" for ChoiceViewState, MenuUi, MenuPanel, StandaloneChoice
import "ui_app" for App
import "ui_help" for Help
import "ui_pane" for Pane
import "ui_list" for ListView
import "ui_popup" for Alert, Confirm, Popup, PopStatus
import "menu_palette_picker" for PaletteColorPicker, PaletteSwatchList

class EditorPane is Pane {
  construct new() {
    super()
    shadow = true
    _onOpen = null
    menuDepth_ = 0
    _group = false
    _onClear = null
    _onSort = null
    _onNavigate = null
    updateHints_()
  }

  groupOf_(owner) {
    _group = true
    followMenu_(owner)
    updateHints_()
  }

  onOpen=(fn) {
    _onOpen = fn
    updateHints_()
  }
  onClear=(fn) {
    _onClear = fn
    updateHints_()
  }
  onSort=(fn) {
    _onSort = fn
    updateHints_()
  }
  onNavigate=(fn) {
    _onNavigate = fn
    updateHints_()
  }

  updateHints_() {
    var hints = [["F1", "Help"], ["Enter", _onOpen == null ? "Edit" : "Open"]]
    if (_onClear != null) hints.add(["DEL", "Clear"])
    if (_onSort != null) hints.add(["Ctrl-S", "Sort Order"])
    if (_onNavigate != null) {
      hints.add(["[", "Previous"])
      hints.add(["]", "Next"])
    }
    hints.add(["Esc", _group ? "Back" : "Save"])
    keyHints = hints
  }

  handle(event) {
    if (event is KeyEvent) {
      if (event.shortcut_ == Key.right && _onOpen != null) {
        _onOpen.call()
        return true
      }
      if (event.shortcut_ == Key.escape) {
        triggerClose_()
        return true
      }
      if (event.shortcut_ == Key.chord_(115, Mod.control) && _onSort != null) {
        _onSort.call()
        return true
      }
      if ((event.shortcut_ == Key.delete || event.shortcut_ == Key.delChar) &&
          _onClear != null) {
        _onClear.call()
        return true
      }
      if (_onNavigate != null && event.codepoint == 0x5B) {
        _onNavigate.call(-1)
        triggerClose_()
        return true
      }
      if (_onNavigate != null && event.codepoint == 0x5D) {
        _onNavigate.call(1)
        triggerClose_()
        return true
      }
    }
    return super.handle(event)
  }
}

// The editor refits after each change, including when rows appear or
// disappear. Measure the value choices once, before Pane fits the list.
class EditorList is ListView {
  construct new() {
    super()
    _width = 0
  }

  setRows(rows, labels) {
    _width = MenuUi.choiceWidth(labels)
    for (row in rows) {
      var field = row[3]
      var label = field[0]
      var choices = null
      if (field.count > 6) {
        choices = field[6]
        if (label == "Comm Rate" || label == "Fake Comm Rate") {
          choices = choices.map {|rate| BbsEditor.rateName_(rate[0], rate[1]) }
        }
      } else if (field[1] == "bool") {
        choices = ["Yes", "No"]
      } else if (field[4]) {
        choices = ["********", "<none>"]
      } else {
        continue
      }
      var width = MenuUi.choiceWidth(choices)
      _width = _width.max(BbsEditor.line_(label, "").count + width)
    }
    items = labels
  }

  preferredWidth { _width + leftInset_ + rightInset_ }
}

class ScriptListView is ListView {
  construct new(owner) {
    super()
    _owner = owner
    selectionMode = "tag"
  }

  handle(event) {
    if (_owner.moving && event is MouseEvent) return true
    return super.handle(event)
  }
}

class ScriptListPane is MenuPanel {
  construct new(app, scripts, onChange) {
    super()
    shadow = true
    panelMode = app is App && app.menuPanels
    if (app is App && !panelMode) followMenu_(app.modalTop)
    title = "Wren Scripts"
    helpText = BbsEditor.wrenScriptsHelp_()
    focused = true
    _app = app
    _scripts = scripts
    _onChange = onChange
    _catalog = Menu.scriptModules
    _moving = false
    _moveStart = -1
    _list = ScriptListView.new(this)
    _list.onChange = Fn.new {|index, item| updateHints_() }
    _list.onSelect = Fn.new {|index, item| select_(index) }
    add(_list)
    onClose = Fn.new { close_() }
    refresh_(0)
    fitContentToScreen()
  }

  moving { _moving }
  selected { _list.selected }
  selected=(index) { _list.selected = index }
  tagged { _list.tagged }

  labels_() {
    var labels = []
    for (name in _scripts) {
      labels.add(_catalog.indexOf(name) < 0 ? "[Missing] %(name)" : name)
    }
    labels.add("")
    return labels
  }

  refresh_(selected) {
    _list.items = labels_()
    _list.selected = selected.max(0).min(_scripts.count)
    if (_moving) _list.toggleTagged(_list.selected)
    updateHints_()
  }

  updateHints_() {
    if (_moving) {
      keyHints = [["Up/Down", "Move"], ["Enter", "Place"],
          ["Esc", "Cancel"]]
    } else {
      var enterAction = _list.selected == _scripts.count ? "Add" : "Move"
      keyHints = [["F1", "Help"], ["Enter", enterAction],
          ["INS", "Add"], ["DEL", "Delete"], ["Esc", "Close"]]
    }
  }

  available_() {
    var used = (_scripts.count - 1).max(0)
    for (name in _scripts) used = used + name.bytes.count
    var separator = _scripts.count == 0 ? 0 : 1
    return _catalog.where {|name|
      return _scripts.indexOf(name) < 0 &&
          used + separator + name.bytes.count <=
          Menu.wrenScriptsMaxLength
    }.toList
  }

  add_(index) {
    var available = available_()
    if (available.count == 0) {
      var unselected = _catalog.where {|name|
        return _scripts.indexOf(name) < 0
      }.toList
      var message = unselected.count == 0 ?
          "No additional scripts are available." :
          "The per-connection script list is full."
      Alert.show(_app, "Add Wren Script",
          message, helpText)
      return
    }
    var choices = available.map {|name| [name, name] }.toList
    var name = MenuUi.choice(_app, "Add Wren Script", choices,
        choices[0][0], BbsEditor.wrenScriptsHelp_())
    if (name == null) return
    var at = index.max(0).min(_scripts.count)
    _scripts.insert(at, name)
    refresh_(at)
    fitContentToScreen()
    _onChange.call()
  }

  delete_() {
    var index = _list.selected
    if (index == null || index >= _scripts.count) return
    _scripts.removeAt(index)
    refresh_(index.min(_scripts.count))
    fitContentToScreen()
    _onChange.call()
  }

  select_(index) {
    if (index == null) return
    if (index >= _scripts.count) {
      add_(_scripts.count)
      return
    }
    _moving = true
    _moveStart = index
    refresh_(index)
  }

  move_(delta) {
    var index = _list.selected
    if (index == null || _scripts.count < 2) return
    var target = (index + delta).max(0).min(_scripts.count - 1)
    if (target == index) return
    var name = _scripts.removeAt(index)
    _scripts.insert(target, name)
    refresh_(target)
  }

  finishMove_() {
    _moving = false
    _moveStart = -1
    refresh_(_list.selected)
    _onChange.call()
  }

  cancelMove_() {
    var index = _list.selected
    var name = _scripts.removeAt(index)
    _scripts.insert(_moveStart, name)
    var restore = _moveStart
    _moving = false
    _moveStart = -1
    refresh_(restore)
  }

  close_() {
    if (_moving) {
      cancelMove_()
      return
    }
    _app.popModal()
  }

  handle(event) {
    if (event is KeyEvent) {
      var code = event.shortcut_
      if (_moving) {
        if (code == Key.up) {
          move_(-1)
          return true
        }
        if (code == Key.down) {
          move_(1)
          return true
        }
        if (code == Key.enter) {
          finishMove_()
          return true
        }
        if (code == Key.escape) {
          cancelMove_()
          return true
        }
        if (code == Key.pageUp || code == Key.pageDown ||
            code == Key.home || code == Key.end || code == Key.insert ||
            code == Key.delete || code == Key.delChar ||
            event.codepoint == 0x20) return true
      } else {
        if (code == Key.escape) {
          close_()
          return true
        }
        if (code == Key.insert || code == 0x2B) {
          add_(_list.selected)
          return true
        }
        if (code == Key.delete || code == Key.delChar || code == 0x2D) {
          delete_()
          return true
        }
        if (event.codepoint == 0x20) return true
      }
    }
    return super.handle(event)
  }
}

class BbsEditor {
  static nameError_(name) {
    if (name.count == 0) {
      return ["Can not use an empty name",
          "# Can Not Use an Empty Name\n\n" +
          "Entry names can not be empty. Please enter an entry name.\n"]
    }
    if (MenuUi.namesEqual(name, "syncterm-system-cache")) {
      return ["Reserved Name!",
          "# Reserved Name\n\n" +
          "The name you entered is reserved for internal use.\n"]
    }
    return ["Entry Name Already Exists!",
        "# Entry Name Already Exists\n\n" +
        "An entry with that name already exists in the directory.\n" +
        "Please choose a unique name.\n"]
  }

  static showNameError(app, title, name) {
    var error = nameError_(name)
    Alert.show(app, title, error[0], error[1])
  }

  static showNameErrorStandalone(title, name) {
    var error = nameError_(name)
    MenuUi.alertStandalone(title, error[0], error[1])
  }

  static showNameErrorStandaloneAtExit(title, name) {
    var error = nameError_(name)
    MenuUi.alertStandaloneAtExit(title, error[0], error[1])
  }

  // Unknown is a picker action only. Never put it in a directory record.
  static connectionChoices_(defaults) {
    var types = Menu.connectionTypes
    if (!defaults) types.add([ConnType.unknown, "Autodetect"])
    return types
  }

  static chooseConnectionType(app, current) {
    return MenuUi.choice(app, "Connection Type", connectionChoices_(false),
        current, connectionTypeHelp_())
  }

  static probe_(app, p, user, password, saved) {
    var error = Menu.probeStart_(p, user, password, saved)
    if (error != null) return error
    var message = user == null ? "Detecting protocol" : "Testing SSH window"
    app.pushModal(PopStatus.show("%(message) (Esc cancels)"))
    app.drawAll_()
    var result = Menu.probePoll_(false)
    while (result == null) {
      var ev = Input.nextForWidget_(false, 40)
      result = Menu.probePoll_(Host.exitRequested_ || (ev is KeyEvent && (ev.key == Key.escape || ev.key == Key.quit)))
    }
    app.popModal()
    return result
  }

  // Classic updates the working entry between dialogs. Keep the original
  // login separate so edits cannot redirect it to a different endpoint.
  static savedSsh_(entry) {
    if (!(entry is DirectoryEntry) || entry.readOnly) return null
    var saved = entry.profile
    if (saved.connType != ConnType.ssh || saved.user == "") return null
    return saved.copy()
  }

  static canUseSshLogin_(saved, draft, endpoint) {
    return saved != null && saved.user == draft["user"] &&
        saved.addr == endpoint.addr && saved.port == endpoint.port &&
        saved.addressFamily == endpoint.addressFamily && saved.sshFingerprint == endpoint.sshFingerprint &&
        saved.passwordRef == draft["passwordRef"] && saved.password == draft["password"]
  }

  static sshLogin_(app, saved, name, help) {
    if (saved != null) {
      var choice = MenuUi.choice(app, "SSH Test Login",
          ["Guest or enter credentials", "Use saved SSH login (%(saved.user))"], 0, help)
      if (choice == null) return null
      if (choice == 1) {
        var password = saved.password
        if (saved.passwordRef != "") {
          var reply = PasswordManager.request_(1, saved, false, saved.passwordRef, "", name)
          if (reply is Error) {
            if (reply.code != IOErr.cancelled) Alert.show(app, "SSH Test Login", reply.message)
            return null
          }
          password = reply[0]
        }
        return [saved.user, password, true]
      }
    }
    var user = MenuUi.promptBytes(app, "SSH Test Login", "Username", "Guest", 30, false, help)
    if (user == null || user == "") return null
    var password = MenuUi.promptBytes(app, "SSH Test Login", "Password", "", 128, true, help)
    if (password == null) return null
    return [user, password, false]
  }

  static testSsh_(app, p, saved, name, cipher) {
    var help = "# SSH Test Login\n\nOpen a second connection and request a shell. " +
        "SyncTERM checks for data while the receive window stays closed for three seconds. " +
        "Guest and manual logins send only the values entered here, including an empty password. " +
        "Choose Use saved SSH login to try your SSH key and the entry's local or linked login password. " +
        "The test does not save credentials."
    var message = "SSH detected. "
    if (cipher == true) message = message + "This server requires legacy AES128-CBC. "
    if (!Confirm.show(app, message + "Test Accept Early Data with a one-time login?", help)) return null
    var login = sshLogin_(app, saved, name, help)
    if (login == null || Host.exitRequested_) return null
    var result = probe_(app, p, login[0], login[1], login[2])
    if (result is Error) {
      if (result.code != IOErr.cancelled) Alert.show(app, "SSH Test Login", result.message +
          " Accept Early Data is unchanged.")
      return null
    }
    return result
  }

  static applyDetection_(d, port, type, flag, cipher) {
    changeConnection_(d, type)
    d["port"] = port
    if (telnet_(type)) d["telnetForceBinary"] = flag
    if (type == ConnType.ssh) {
      if (flag != null) d["sshAcceptEarlyData"] = flag
      if (cipher != null) d["sshAllowAes128Cbc"] = cipher
    }
  }

  static autodetect(app, d, port, saved) {
    var address = d["addr"]
    if (address == "") address = MenuUi.promptBytes(app, "Autodetect", "Address", "", 64, false, addressHelp_())
    if (address == null || address == "") return false
    if (port == null) {
      port = MenuUi.integer(app, "Autodetect", "TCP port", d["port"] > 0 ? d["port"] : 23, 1, 65535, tcpPortHelp_())
      if (port == null) return false
    }
    var p = Menu.defaults.copy()
    p.addr = address
    p.port = port
    p.connType = d["connType"]
    p.addressFamily = d["addressFamily"]
    p.tlsTrustWebPki = d["tlsTrustWebPki"]
    p.tlsTrustedCert = d["tlsTrustedCert"]
    p.tlsVersionFloor = d["tlsVersionFloor"]
    p.webSocketTarget = ""
    if (websocket_(p.connType)) {
      var target = d["webSocketTarget"]
      if (target.contains("?") && !Confirm.show(app,
          "Include the WebSocket query in the test request to %(address):%(port)?")) return false
      var edit = Fiber.new { p.webSocketTarget = target }
      edit.try()
      if (edit.error != null) {
        Alert.show(app, "Autodetect", "Check the WebSocket path and query.")
        return false
      }
    }
    p.sshFingerprint = d["sshFingerprint"]
    p.sshAllowAes128Cbc = d["sshAllowAes128Cbc"]
    var result = probe_(app, p, null, null, false)
    if (result is Error) {
      if (result.code != IOErr.cancelled) Alert.show(app, "Autodetect", result.message)
      return false
    }
    var type = result[0]
    var flag = result[1]
    var cipher = result[2]
    var message = "No terminal protocol detected. Use Raw TCP?"
    if (telnet_(type)) {
      var label = type == ConnType.telnets ? "TelnetS" : MenuUi.rowName(Menu.connectionTypes, type)
      message = "Use %(label) with Force Binary Mode " + (flag ? "on?" : "off?")
    } else if (type == ConnType.ssh) {
      if (cipher == null || !canUseSshLogin_(saved, d, p)) saved = null
      if (cipher != null) {
        // Bind the second connection to the first without pinning the draft.
        p.sshFingerprint = result[3]
        p.sshAllowAes128Cbc = cipher
      }
      flag = testSsh_(app, p, saved, d["name"], cipher)
      var aes = cipher == null ? "unchanged" : (cipher ? "on" : "off")
      var early = flag == null ? "unchanged" : (flag ? "on" : "off")
      message = "Use SSH with Allow AES128-CBC %(aes) and Accept Early Data %(early)?"
    }
    if (Host.exitRequested_ || !Confirm.show(app, message)) return false
    d["addr"] = address
    if (websocket_(type)) d["webSocketTarget"] = p.webSocketTarget
    applyDetection_(d, port, type, flag, cipher)
    return true
  }

  static edit(app, bbs, isDefaults, isNew) {
    return editNavigable(app, bbs, isDefaults, isNew)[0]
  }

  static editNavigable(app, bbs, isDefaults, isNew) {
    return editNavigable(app, bbs, isDefaults, isNew, 0)
  }

  static editNavigable(app, bbs, isDefaults, isNew, selected) {
    var editor = build_(app, bbs, isDefaults, isNew, false, selected)
    app.modal(editor[0])
    var saved = finish_(editor[1], bbs, isNew)
    return [saved, saved ? editor[1]["navigate"] : 0,
        editor[1]["selected"]]
  }

  static editStandalone(bbs, isDefaults, isNew) {
    return editStandalone_(bbs, isDefaults, isNew, false)
  }

  static editStandaloneAtExit(bbs, isDefaults, isNew) {
    return editStandalone_(bbs, isDefaults, isNew, true)
  }

  static editStandalone_(bbs, isDefaults, isNew, atExit) {
    var app = App.new()
    var editor = build_(app, bbs, isDefaults, isNew, true, 0)
    editor[0].atExit = atExit
    app.pushModal(editor[0])
    app.runSync()
    return finish_(editor[1], bbs, isNew)
  }

  static finish_(state, bbs, isNew) {
    if (!state["saved"] && isNew) (bbs.delete() == null)
    return state["saved"]
  }

  static build_(app, bbs, isDefaults, isNew, standalone, initialSelected) {
    var draft = draft_(bbs)
    // Classic edits the defaults in place, so remember the configured value.
    if (isDefaults) draft["defaultNoStatus"] = draft["noStatus"]
    var state = {"saved": false, "navigate": 0,
        "selected": initialSelected}
    if (!isNew && !isDefaults) state["savedSsh"] = savedSsh_(bbs)
    var pane = EditorPane.new()
    if (app is App && !app.menuPanels) pane.followMenu_(app.modalTop)
    pane.title = "Edit Directory Entry"
    if (isDefaults) pane.title = "Default Connection Settings"
    pane.focused = true
    var dismiss = Fn.new {
      app.popModal()
      if (standalone) app.quit()
    }
    pane.onClose = Fn.new {
      var dirty = isDefaults ? Menu.defaultsDirty : bbs.dirty
      if (dirty && !validate_(app, draft)) {
        state["navigate"] = 0
        return
      }
      if (!dirty || (isDefaults && Host.safeMode) || save_(app, bbs)) {
        state["saved"] = true
        dismiss.call()
      } else {
        state["navigate"] = 0
      }
    }

    var rebuild = populate_(app, pane, bbs, draft, isDefaults, state, null)
    if (!isDefaults) {
      pane.onSort = Fn.new {
        var value = MenuUi.integer(app, "Explicit Sort Order",
            "Signed sort index", draft["sortOrder"],
            -2147483648, 2147483647, explicitSortHelp_())
        if (value != null) {
          draft["sortOrder"] = value
          update_(app, bbs, draft, isDefaults)
          rebuild.call()
        }
      }
      if (!standalone) {
        pane.onNavigate = Fn.new {|delta| state["navigate"] = delta }
      }
    }
    rebuild.call()
    return [pane, state]
  }

  // Keep the parent on the modal stack. Only its close action validates
  // and saves the entry, including changes made across several submenus.
  static populate_(app, pane, bbs, draft, defaults, state, group) {
    var list = EditorList.new()
    pane.add(list)
    var rows = []
    var positions = {}
    var rebuild = null
    var edit = Fn.new {|action|
      action.call()
      update_(app, bbs, draft, defaults)
      rebuild.call()
    }
    var open = Fn.new {|title|
      var child = EditorPane.new()
      child.title = title
      child.groupOf_(pane)
      child.focused = true
      child.onClose = Fn.new { app.popModal() }
      if (!positions.containsKey(title)) positions[title] = {"selected": 0}
      populate_(app, child, bbs, draft, defaults, positions[title], title).call()
      app.modal(child)
      rebuild.call()
    }
    var activate = Fn.new {|row|
      if (row[1] == null) {
        open.call(row[3][0])
      } else {
        edit.call(row[1])
      }
    }
    var select = Fn.new {|index|
      state["selected"] = index
      var row = rows[index]
      pane.onOpen = group == null && opensMenu_(row) ? Fn.new { activate.call(row) } : null
      pane.onClear = row[2] == null ? null : Fn.new { edit.call(row[2]) }
    }
    list.onChange = Fn.new {|index, item|
      if (index != null) select.call(index)
    }
    list.onSelect = Fn.new {|index, item| activate.call(rows[index]) }
    rebuild = Fn.new {
      var selected = state["selected"]
      var label = rows.isEmpty ? null : rows[selected][3][0]
      rows = menuRows_(rows_(app, bbs, draft, defaults, state["savedSsh"]), group)
      pane.helpText = editorHelp_(pane.title, rows, group == null, defaults)
      var labels = rows.map {|row|
        if (group == null && opensMenu_(row) && row[3][5] != "") return row[0] + "  >"
        return row[0]
      }.toList
      list.setRows(rows, labels)
      pane.fitContentToScreen()
      if (group == null) {
        // The title, current values and viewport all affect the final width.
        for (i in 0...rows.count) {
          if (!opensMenu_(rows[i])) continue
          var name = rows[i][3][0]
          var value = rows[i][3][5]
          if (value != "" && labels[i].count <= list.innerWidth) name = rows[i][0]
          labels[i] = MenuUi.submenuLabel(name, list.innerWidth)
        }
      }
      // A new screen or graphics mode can insert or remove related fields.
      var index = rows.map {|row| row[3][0] }.toList.indexOf(label)
      list.selected = index < 0 ? selected.min(rows.count - 1).max(0) : index
      select.call(list.selected)
    }
    return rebuild
  }

  static opensMenu_(row) {
    return row[1] == null || row[3][0] == "Log Configuration" || row[3][0] == "Wren Scripts"
  }

  static menuRows_(fields, group) {
    if (group != null) return fields.where {|row| row[4] == group }.toList
    var rows = []
    var seen = []
    for (row in fields) {
      var title = row[4]
      if (title == null) {
        rows.add(row)
      } else if (!seen.contains(title)) {
        seen.add(title)
        rows.add(row_(title, "", null))
      }
    }
    return rows
  }

  static draft_(b) {
    var p = b is DirectoryEntry ? b.profile : b
    return {
      "name": b is DirectoryEntry ? b.name : "",
      "addr": p.addr,
      "webSocketTarget": p.webSocketTarget,
      "dModemInit": p.dModemInit,
      "voipMsRoute": p.voipMsRoute,
      "port": p.port,
      "connType": p.connType,
      "user": p.user,
      "password": p.password,
      "syspass": p.syspass,
      "passwordRef": p.passwordRef,
      "systemPasswordRef": p.systemPasswordRef,
      "addressFamily": p.addressFamily,
      "screenMode": p.graphics == 2 ? rip3Mode_(p.screenMode, p.customScreenMode) : p.screenMode,
      "customScreenMode": p.customScreenMode,
      "encoding": p.encoding,
      "termName": p.termName,
      "font": p.font,
      "amigaFont": p.amigaFont,
      "amigaFontSize": p.amigaFontSize,
      "music": p.music,
      "graphics": p.graphics,
      "comment": p.comment,
      "bpsRate": p.bpsRate,
      "noAspectCorrection": p.noAspectCorrection,
      "noStatus": p.noStatus,
      "autoDetectMultiPunter": p.autoDetectMultiPunter,
      "hidePopups": p.hidePopups,
      "disabledDoorDetection": p.disabledDoorDetection,
      "yellowIsYellow": p.yellowIsYellow,
      "forceLcf": p.forceLcf,
      "lfExpand": p.lfExpand,
      "commodoreBackground": p.commodoreBackground,
      "protermDestructiveBackspace": p.protermDestructiveBackspace,
      "dlDir": p.dlDir,
      "ulDir": p.ulDir,
      "logFile": p.logFile,
      "appendLogFile": p.appendLogFile,
      "xferLogLevel": p.xferLogLevel,
      "protocolLogLevel": p.protocolLogLevel,
      "ctermLogLevel": p.ctermLogLevel,
      "stopBits": p.stopBits,
      "dataBits": p.dataBits,
      "parity": p.parity,
      "flowControl": p.flowControl,
      "telnetNoBinary": p.telnetNoBinary,
      "telnetForceBinary": p.telnetForceBinary,
      "localEcho": p.localEcho,
      "deferTelnetNegotiation": p.deferTelnetNegotiation,
      "tlsTrustWebPki": p.tlsTrustWebPki,
      "tlsTrustedCert": p.tlsTrustedCert,
      "tlsClientCert": p.tlsClientCert,
      "tlsClientKey": p.tlsClientKey,
      "tlsPskIdentity": p.tlsPskIdentity,
      "tlsPsk": p.tlsPsk,
      "tlsPskVersion": p.tlsPskVersion,
      "tlsVersionFloor": p.tlsVersionFloor,
      "sftpPublicKey": p.sftpPublicKey,
      "sshAllowAes128Cbc": p.sshAllowAes128Cbc,
      "sshAcceptEarlyData": p.sshAcceptEarlyData,
      "sshFingerprint": p.sshFingerprint,
      "wrenScripts": p.wrenScripts,
      "palette": p.palette,
      "sortOrder": b is DirectoryEntry ? b.sortOrder : 0
    }
  }

  static line_(label, value) {
    var text = label
    while (text.count < 20) text = text + " "
    return text + value.toString
  }

  static logLine_(label, value) {
    var text = label
    while (text.count < 26) text = text + " "
    return text + value.toString
  }

  static yesNo_(value) { value ? "Yes" : "No" }

  // The first three slots retain the Classic label/action/clear contract.
  // Typed metadata lets the DOS form render the same field definitions.
  static row_(label, value, action) {
    return [line_(label, value), action, null,
        [label, "action", null, null, false, value]]
  }

  static row_(label, value, choices, action) {
    var row = row_(label, value, action)
    row[3].add(choices)
    return row
  }

  static fileRow_(app, d, key, label) {
    return fileRow_(app, d, key, label, null)
  }

  static fileRow_(app, d, key, label, onChange) {
    var changed = Fn.new {|value|
      d[key] = value
      if (onChange != null) onChange.call(value)
    }
    return [line_(label, d[key]), Fn.new {
      var initial = d[key].count > 0 ? d[key] :
          Menu.fileLocations["configuration"]
      app.releaseFocus()
      var file = Host.pickFile(initial, "*",
          FilePickerOptions.allowEntry | FilePickerOptions.fileMustExist |
              FilePickerOptions.maskLocked, label)
      app.restoreFocus()
      if (file != null) changed.call(file.path)
    }, Fn.new { changed.call("") },
        [label, "action", key, null, false, d[key]]]
  }

  static textRow_(app, d, key, label, maxLen, masked) {
    return textRow_(app, d, key, label, maxLen, masked, masked)
  }

  static textRow_(app, d, key, label, maxLen, displayMasked, inputMasked) {
    var shown = d[key]
    if (displayMasked) shown = shown.count > 0 ? "********" : "<none>"
    var row = row_(label, shown,
        Fn.new {
      var value = MenuUi.promptBytes(app, label, label, d[key], maxLen,
          inputMasked, fieldHelp_(key, d))
      if (value != null) d[key] = value
    })
    row[3] = [label, "text", key, maxLen, displayMasked, shown]
    return row
  }

  static nameRow_(app, b, d) {
    return row_("Name", d["name"], Fn.new {
      var name = d["name"]
      while (true) {
        name = MenuUi.prompt(app, "Name", "Name", name, 30, false,
            fieldHelp_("name", d))
        if (name == null) return
        if (name.count == 0 ||
            MenuUi.namesEqual(name, "syncterm-system-cache")) {
          showNameError(app, "Name", name)
        } else if (name == b.name) {
          d["name"] = name
          return
        } else {
          var error = b.rename(name)
          if (error == null) {
            d["name"] = name
            return
          }
          Alert.show(app, "Name", error.message)
        }
      }
    })
  }

  static boolRow_(d, key, label) {
    var row = row_(label, yesNo_(d[key]), Fn.new { d[key] = !d[key] })
    row[3] = [label, "bool", key, null, false, d[key]]
    return row
  }

  static choiceRow_(app, d, key, label, choices) {
    return row_(label, MenuUi.rowName(choices, d[key]), choices, Fn.new {
      var value = MenuUi.choice(app, label, choices, d[key],
          fieldHelp_(key, d))
      if (value != null) d[key] = value
    })
  }

  static network_(type) {
    return type == 1 || type == 2 || type == 3 || type == 4 ||
        type == 5 || type == 6 || type == 11 || type == 12 || type == 13 || websocket_(type)
  }

  static serial_(type) { type == 7 || type == 8 || type == 9 }
  static ssh_(type) { type == 5 || type == 6 }
  static websocket_(type) { type == ConnType.wsTelnet || type == ConnType.wssTelnet }
  static tlsTelnet_(type) { type == ConnType.telnets || type == ConnType.wssTelnet }
  static telnet_(type) { type == ConnType.telnet || tlsTelnet_(type) || websocket_(type) }

  static ansi_(mode) {
    return family_(mode) == 0
  }

  static binmodeBrokenHelp_ {
    return "SyncTERM skips both Telnet binary mode requests when connecting. " +
        "Both directions start in text mode unless Force Binary Mode is on. " +
        "The BBS can request binary mode in either direction at any time. " +
        "SyncTERM can still request it when a file transfer starts."
  }

  static editorHelp_(title, rows, main, defaults) {
    var text = "# %(title)\n\n"
    var descriptions = {
      "Name": "Identifies this entry in the directory. Use a different name for each personal entry.",
      "Address": "Enter the host name or IP address. Set the port separately under Connection Options.",
      "Phone Number": "The phone number to dial",
      "Phone or SIP URI": "The phone number or SIP URI to dial",
      "Device Name": "The communications-port device to open",
      "Command": "The local command to run",
      "Connection Type": "Match the service offered by the BBS. Changing protocols also changes the default port and available settings.",
      "Connection Options": "Network, serial or modem settings and initial local echo",
      "Login & Passwords": "Usernames, passwords and automatic login",
      "TLS Security": "Server trust, client certificates and pre-shared keys",
      "Display": "Screen mode, graphics, encoding, fonts, colours and status line",
      "Terminal": "Terminal behaviour, door detection, ANSI music and simulated speed",
      "File Transfers": "Upload and download directories and transfer detection",
      "Log Configuration": "Choose which diagnostics to keep for each connection and whether to save a copy to disk.",
      "Wren Scripts": "Load scripts in the listed order when connecting to this entry.",
      "D-Modem init": "Leave blank to use the command in Program Settings. Delete clears the override.",
      "VoIP.ms route": "Override the phone route and its estimated rate for this BBS. Delete restores the default.",
      "WebSocket Path and Query": "The HTTP path and optional query, for example /wss?mode=ansi. Blank requests /.",
      "Address Family": "Use the preferred DNS result, force IPv4 or IPv6, or try both with Happy Eyeballs.",
      "Flow Control": "Let the receiver pause the sender using RTS/CTS wires or XON/XOFF characters to prevent lost data.",
      "Comm Rate": "Match the speed of the serial port on the other end.",
      "Stop Bits": "The number of stop bits per byte",
      "Data Bits": "The number of data bits per byte",
      "Parity": "Match the device setting. Even and Odd add a bit to detect transmission errors.",
      "TCP Port": "Use the port the BBS listens on. Change this if it advertises a nonstandard port.",
      "SSH Username": "The username used by SSH",
      "BBS Username": "The username sent by auto-login",
      "BBS Password": "The password sent by auto-login",
      "Username": "The username sent to the remote system",
      "Password": "The password sent by auto-login",
      "GHost Program": "The requested GHost program",
      "System Password": "An additional password sent by auto-login",
      "Password Manager": "Manage local passwords and linked system credentials",
      "SFTP Public Key": "Open SFTP and transfer the public key to `.ssh/authorized_keys`",
      "Allow AES128-CBC": "Offer legacy `aes128-cbc` for old servers after AES-256-GCM and `aes256-ctr`",
      "Accept Early Data": "Accept data before PTY and shell requests finish for servers that otherwise drop their welcome banner",
      "Initial local echo": "Turn on if typed characters are invisible. Turn off if they appear twice.",
      "Binmode Broken": binmodeBrokenHelp_,
      "Force Binary Mode": "Start in binary mode both ways for servers that send binary data without confirming it.",
      "Defer Negotiate": "Wait for a remote Telnet command before negotiating with systems whose mailer rejects Telnet commands",
      "Trust Web PKI": "Verify the server name and certificate using public CA roots",
      "Trusted Certificate": "Select a PEM certificate for this connection. Delete clears it.",
      "TLS Client Cert.": "Select an override client certificate. Delete clears it.",
      "TLS Client Key": "Select its private key. Delete clears it.",
      "TLS PSK Identity": "Identity sent by a PSK-only connection",
      "TLS PSK (Text)": "Literal text bytes used as the shared secret",
      "TLS PSK Version": "Exact TLS version used for PSK authentication",
      "Screen Mode": "Match the BBS display size and terminal emulation, such as 80-column ANSI or Commodore PETSCII.",
      "Custom Screen Mode": "Edit this profile's geometry or use Program Settings",
      "Background Colour": "Choose the PETSCII screen background",
      "Use Square Pixels": "Prevent aspect correction from stretching pixels, including when a door changes modes.",
      "Encoding": "Match the character set sent by the BBS. Check this first if accented letters or box borders look wrong.",
      "Font": "Choose the shapes used to draw characters. Check Encoding if the wrong characters appear.",
      "Graphics": "Enable the graphics protocol used by the BBS. This can also change the screen mode, encoding and font.",
      "Yellow is Yellow": "Use yellow instead of IBM CGA brown",
      "Hide Status Line": "Use the status row as an additional display row",
      "Hide Popups": "Hide connection and disconnection popups",
      "Palette": "Edit the colour palette. Delete restores the default colours.",
      "Terminal Type": "Tell the server which terminal you use. Automatic derives the name from the screen mode.",
      "Destructive Backspace": "Erase the destination cell on a received backspace",
      "LF Expand": "Start each new line at the left margin. Try this if lines form a staircase.",
      "Door Detection": "Start game terminals when their banners appear. Disable a game if unrelated text triggers it.",
      "ANSI Music": "Choose which escape sequences play music. All ANSI Music takes over the Delete Line command.",
      "Force LCF Mode": "Delay wrapping at the right edge until the next printable character, as on a VT terminal.",
      "Fake Comm Rate": "Slow down incoming text for ANSI animations. Unlimited removes the delay.",
      "Detect Multi-Punter": "Start a Commodore batch download after 16 incoming TABs",
      "Download Path": "Save incoming files here. Leave blank to choose a folder at transfer time.",
      "Upload Path": "Start browsing here when choosing files to send. Leave blank to choose a folder at transfer time."
    }
    for (row in rows) {
      var label = row[3][0]
      text = text + Help.option_(label, descriptions[label])
    }
    if (main) {
      text = text + "Enter edits a field or opens a submenu marked >. Right Arrow also opens a submenu. "
      text = text + (defaults ? "Esc or Left Arrow returns to SyncTERM Settings." : "Esc saves when you leave this editor.\n\n")
    } else {
      text = text + "Enter edits the selected field. Esc or Left Arrow returns to the main editor. Changes are saved when you leave the main editor."
    }
    if (main && !defaults) {
      text = text + Help.option_("Ctrl-S", "Edit the explicit numeric directory sort order") +
          Help.option_("[ / ]", "Edit the previous or next directory entry")
    }
    return text
  }

  static fieldHelp_(key, d) {
    if (key == "connType") return connectionTypeHelp_()
    if (key == "port") return tcpPortHelp_()
    if (key == "webSocketTarget") return "# WebSocket Path and Query\n\nEnter the path after the host and port, including any query string. For example, `/wss?mode=ansi`. Leave blank to request `/`."
    if (key == "stopBits") return "# Stop Bits\n\nSelect one or two stop bits per character to match the serial device."
    if (key == "dataBits") return "# Data Bits\n\nSelect seven or eight data bits per character to match the serial device."
    if (key == "passwordManager") return "# Password Manager\n\nEnter or generate a password for this entry, link a system credential, or transfer a password between stores."
    if (key == "sftpPublicKey") return "# SFTP Public Key\n\nUse SFTP to add your public key to `.ssh/authorized_keys` on the server."
    if (key == "sshAllowAes128Cbc") return "# Allow AES128-CBC\n\nOffer this legacy cipher for compatibility with older SSH servers."
    if (key == "sshAcceptEarlyData") return "# Accept Early Data\n\nAllow SSH output before the terminal and shell requests finish. Try this if the welcome banner is missing."
    if (key == "telnetNoBinary") return "# Binmode Broken\n\n" + binmodeBrokenHelp_
    if (key == "telnetForceBinary") return "# Force Binary Mode\n\nStart in binary mode in both directions, even before negotiation. Use this for servers such as Mystic that send binary data without confirming it. The server can still turn off either direction."
    if (key == "deferTelnetNegotiation") return "# Defer Negotiate\n\nWait for the server's first Telnet command before negotiating options. This helps with systems that start in a mailer."
    if (key == "tlsTrustWebPki") return "# Trust Web PKI\n\nCheck the server name and certificate against public CA roots. Enabling this clears the connection-specific trusted certificate."
    if (key == "screenMode") {
      if (skyPix_(d["graphics"])) return "# SkyPix Canvas\n\nChoose the canvas resolution, aspect ratio and cell grid. The Amiga font supplies text metrics independently. Status uses the last row inside the mode."
      return screenModeHelp_()
    }
    if (key == "encoding" && skyPix_(d["graphics"])) return "# SkyPix Encoding\n\nChoose the BBS text encoding. Amiga bitmap fonts have byte-indexed glyphs and no encoding tag. With UTF-8 input the Amiga glyph mapping defaults to Latin-1."
    if (key == "graphics") return graphicsHelp_()
    if (key == "customScreenMode") return "# Custom Screen Mode\n\nSet the dimensions, font height and aspect ratio for this profile, or choose Use Program Settings to follow the global values."
    if (key == "amigaFont") return "# Amiga Font\n\nChoose the initial and reset font for this BBS. Install or remove families in Amiga Font Management. Select the encoding separately."
    if (key == "disabledDoorDetection") return "# Door Detection\n\nChoose which door terminals start automatically when SyncTERM recognizes their startup banners."
    if (key == "protermDestructiveBackspace") return "# Destructive Backspace\n\nErase the destination cell when the BBS sends a backspace."
    if (key == "lfExpand") return "# LF Expand\n\nTreat each incoming line feed as a carriage return followed by a line feed."
    if (key == "forceLcf") return "# Force LCF Mode\n\nKeep the VT last column flag enabled. Wrapping waits for the next printable character after the last column is filled."
    if (key == "yellowIsYellow") return "# Yellow is Yellow\n\nShow low-intensity yellow as yellow instead of the traditional IBM brown."
    if (key == "noStatus") return "# Hide Status Line\n\nUse the status row as an extra row of terminal output."
    if (key == "autoDetectMultiPunter") return "# Detect Multi-Punter\n\nStart a Commodore batch download when the BBS sends 16 consecutive tabs."
    if (key == "hidePopups") return "# Hide Popups\n\nHide connection and disconnection notices for this entry."
    if (key == "appendLogFile") return "# Append Log File\n\n" + appendHelp_
    if (key == "wrenScripts") return wrenScriptsHelp_()
    if (key == "palette") return paletteHelp_()
    if (key == "localEcho") {
      if (telnet_(d["connType"])) return "Off (the default) asks the server to echo typed keys and starts with local echo disabled. On displays typed keys locally and skips the initial echo request."
      return "Off (the default) starts with local echo disabled. On displays typed keys locally as they are sent."
    }
    if (key == "commodoreBackground") return "# Background Colour\n\nChoose the background for this PETSCII connection. Incoming colour controls select the text colour."
    if (key == "noAspectCorrection") return "# Use Square Pixels\n\nDisable aspect ratio correction for this BBS, including when a door changes the screen mode."
    if (key == "name") return nameHelp_()
    if (key == "addr") return addressHelp_()
    if (key == "addressFamily") return addressFamilyHelp_()
    if (key == "flowControl") return flowControlHelp_()
    if (key == "bpsRate") return commRateHelp_(d["connType"])
    if (key == "parity") return parityHelp_()
    if (key == "user") {
      if (d["connType"] == 6) {
        return "# SSH Username\n\nEnter the username used for " +
            "passwordless SSH authentication."
      }
      if (telnet_(d["connType"])) {
        return "# Username\n\nTelnet servers can request this name automatically through NEW-ENVIRON. " +
            "Leave it blank to omit it. Alt+L skips the name if the BBS already displayed it. " +
            "If the BBS asks for a password without showing the name, use Alt+K."
      }
      return "# Username\n\nEnter the username used for auto-login. " +
          "For SSH, this must be the SSH username."
    }
    if (key == "password") {
      if (d["connType"] == 11) {
        return "# GHost Program\n\nEnter the program name to request."
      }
      if (d["connType"] == 6) {
        return "# BBS Username\n\nEnter the username sent by auto-login."
      }
      return "# Password\n\nEnter the password used for auto-login. " +
          "For SSH, this must be the SSH password when one is required. " +
          "Use Password Manager to generate a password or link a system credential. Local values use list encryption when enabled."
    }
    if (key == "syspass") {
      if (d["connType"] == 6) {
        return "# BBS Password\n\nEnter the password sent by auto-login. " +
            "Use Password Manager to generate a password or link a system credential. Local values use list encryption when enabled."
      }
      return "# System Password\n\nThis value is sent after the username " +
          "and password during auto-login. It can also serve as a third " +
          "response for non-Synchronet systems. Use Password Manager to " +
          "generate a value or link a system credential."
    }
    if (key == "dModemInit") {
      return "# D-Modem init\n\nEnter one AT command line to replace the command in Program Settings for this BBS. " +
          "Leave blank to inherit it. Keep verbose results enabled. For a compatible peer and SIP path, try ATX3+MS=CLEAR."
    }
    if (key == "voipMsRoute") {
      return "# VoIP.ms route\n\nDefault dials as entered and uses the configured rate estimate. " +
          "Premium (044) or Value (033) selects the phone route and estimated rate for this entry. " +
          "Use a full phone number. SIP addresses and service codes are unchanged. The contiguous US is Premium only."
    }
    if (key == "termName") return terminalTypeHelp_()
    if (key == "font") return fontHelp_()
    if (key == "encoding") return encodingHelp_()
    if (key == "music") return ansiMusicHelp_()
    if (key == "dlDir") return "# Download Path\n\nChoose where to save incoming files. Leave blank to pick a folder for the connection when a transfer starts. Your home directory is excluded."
    if (key == "ulDir") return "# Upload Path\n\nStart the upload browser in this folder. Leave blank to pick a folder for the connection when a transfer starts."
    if (key == "logFile") return logFileHelp_()
    if (key == "xferLogLevel") return logLevelHelp_("File Transfer", LogHelp.transfer)
    if (key == "protocolLogLevel") return logLevelHelp_("Protocol", LogHelp.protocol)
    if (key == "ctermLogLevel") return logLevelHelp_("CTerm", LogHelp.cterm)
    if (key == "tlsTrustedCert") {
      return "# Trusted TLS Certificate\n\nSelect a PEM certificate file " +
          "to trust for this connection. The certificate may be a CA or " +
          "the specific server certificate. When set, the server name is " +
          "also verified."
    }
    if (key == "tlsClientCert") {
      return "# TLS Client Certificate\n\nSelect a PEM client certificate " +
          "file. Also set the matching TLS Client Key. Leave both fields " +
          "empty to use the global client certificate."
    }
    if (key == "tlsClientKey") {
      return "# TLS Client Key\n\nSelect the unencrypted PEM private-key " +
          "file matching TLS Client Certificate. Leave both fields empty " +
          "to use the global client certificate."
    }
    if (key == "tlsPskIdentity") {
      return "# TLS PSK Identity\n\nEnter the identity sent to a TLS-PSK " +
          "server. When either PSK field is set, both are required and " +
          "TelnetS uses the selected exact TLS version without automatic " +
          "fallback."
    }
    if (key == "tlsPsk") {
      return "# TLS PSK (Text)\n\nEnter the shared secret as literal text. " +
          "SyncTERM does not decode hex or Base64. For example, `deadbeef` " +
          "is sent as eight ASCII bytes. It is protected at rest only when " +
          "list encryption is enabled. When either PSK field is set, both " +
          "are required."
    }
    if (key == "tlsPskVersion") {
      return "# TLS PSK Version\n\nTLS 1.3 is the default. Select TLS " +
          "1.2 only for a server explicitly configured with a separate " +
          "TLS 1.2 PSK. TLS 1.3 uses a SHA-256 PSK. SyncTERM will not " +
          "retry using another version."
    }
    return null
  }

  static wrenScriptsHelp_() {
    return "# Wren Scripts\n\nScripts listed here load only when this " +
        "directory entry connects. They run in order after the global " +
        "`auto/connected` scripts.\n\nSelect the blank final row or press " +
        "Insert to add an available root script module. Delete removes " +
        "the selected module. Press Enter to tag a module, use Up and " +
        "Down to move it, then press Enter to place it. Escape while " +
        "moving restores the original order. Missing modules remain " +
        "listed so their configuration is not silently discarded."
  }

  static nameHelp_() {
    return "# Directory Entry Name\n\n" +
        "Enter the unique name shown in the directory."
  }

  static addressHelp_() {
    return "# Address, Phone Number, Device, or Command\n\n" +
        "Enter the hostname, IP address, phone number, or serial device " +
        "for the system. For example: `nix.synchro.net`.\n\n" +
        "For D-Modem, enter a phone number or SIP URI such as sip:123@example.org. " +
        "Configure your SIP account in Program Settings.\n\n" +
        "For a Shell connection, enter the local command to run. Shell " +
        "connections are available on Unix-like systems."
  }

  static connectionTypeHelp_() {
    return "# Connection Type\n\n" +
        "Autodetect\n:  Test the selected port for Raw TCP, Telnet, TelnetS, WebSocket, Secure WebSocket or SSH. Check Telnet binary mode or SSH cipher requirements. Optionally log in to test SSH early data. Only available for individual entries.\n" +
        "RLogin\n:  Auto-login using the RLogin protocol\n" +
        "RLogin Reversed\n:  RLogin with reversed username and password parameters\n" +
        "Telnet\n:  Connect using Telnet\n" +
        "Raw\n:  Open an unprocessed TCP connection\n" +
        "SSH\n:  Connect using Secure Shell\n" +
        "SSH (no auth)\n:  SSH without sending a password or public key\n" +
        "Modem\n:  Dial using a modem\n" +
        "D-Modem\n:  Dial over SIP using the built-in software modem\n" +
        "Serial / 3-wire\n:  Open a serial communications port\n" +
        "Shell\n:  Run a local command in a PTY\n" +
        "MBBS GHost\n:  Use the Major BBS GHost protocol\n" +
        "TelnetS\n:  Run Telnet over TLS\n" +
        "Telnet over WebSocket\n:  Run Telnet over plain WebSocket\n" +
        "Telnet over Secure WebSocket\n:  Run Telnet over WebSocket with TLS\n" +
        "SBBS MQTT Spy\n:  Observe a Synchronet node through MQTT"
  }

  static addressFamilyHelp_() {
    return "# Address Family\n\n" +
        "As per DNS\n:  Connect only to the system resolver's preferred address\n" +
        "IPv4 only\n:  Connect only to the preferred IPv4 address\n" +
        "IPv6 only\n:  Connect only to the preferred IPv6 address\n" +
        "Happy Eyeballs\n:  Try IPv4 and IPv6 addresses with overlapping " +
        "connection attempts, staggered by 250 ms; use the first success. " +
        "This can open extra BBS connections, allocating nodes or " +
        "activating serial bridges. It is disabled by default."
  }

  static flowControlHelp_() {
    return "# Flow Control\n\nLet the receiver pause a fast sender to avoid losing data. Match the other device.\n\n" +
        "RTS/CTS uses hardware signals. XON/XOFF uses control characters and works on 3-wire connections. " +
        "Both enables both methods. None leaves the sender running even when the receiver falls behind."
  }

  static parityHelp_() {
    return "# Parity\n\nMatch the serial device. None sends no parity bit. Even or Odd adds a bit so the total number of set bits is even or odd, allowing the receiver to detect errors."
  }

  static tcpPortHelp_() {
    return "# TCP Port\n\nEnter the TCP port on which the remote server " +
        "is listening. Common defaults are Telnet `23`, RLogin `513`, " +
        "and SSH `22`."
  }

  static screenModeHelp_() {
    return "# Screen Mode\n\nMatch the columns, rows and terminal emulation expected by the BBS. For example, try 80x25 for PC ANSI art or a Commodore mode for PETSCII. The mode can also change which fonts and graphics are available."
  }

  static terminalTypeHelp_() {
    return "# Terminal Type\n\nThis value is sent to the remote to identify " +
        "the supported terminal emulation. Leave it blank to select the " +
        "correct value from the screen mode."
  }

  static fontHelp_() {
    return "# Font\n\nSelect the font for this connection. Some fonts " +
        "are incompatible with some modes; when necessary, SyncTERM " +
        "selects an appropriate mode."
  }

  static encodingHelp_() {
    return "# Encoding\n\nChoose the remote wire character set. " +
        "UTF-8 can use any font; single-byte encodings use matching " +
        "built-in fonts or a configured custom font."
  }

  static commRateHelp_(type) {
    if (type == ConnType.modem) {
      return "# Comm Rate\n\nSelect the modem's serial-port speed. " +
          "Current uses the Modem/Comm Rate in Program Settings."
    }
    if (serial_(type)) {
      return "# Comm Rate\n\nSelect the serial-port speed. Current keeps the device's baud rate."
    }
    return "# Fake Comm Rate\n\nPace the display of received characters. Unlimited disables pacing."
  }

  static rateName_(rate, zeroLabel) { rate == 0 ? zeroLabel : "%(rate)bps" }

  static rateSelection_(rates, current) {
    for (row in rates) {
      if (row[0] == 0 || (current != 0 && current <= row[0])) return row[0]
    }
    return rates.count == 0 ? null : rates[0][0]
  }

  static ansiMusicHelp_() {
    return "# ANSI Music\n\n" +
        "ESC [ | only\n:  Enable SyncTERM's `CSI |` music sequence\n" +
        "BANSI Style\n:  Also enable BANSI `CSI N` music\n" +
        "All ANSI Music\n:  Enable both `CSI M` and `CSI N`; Delete Line is disabled\n\n" +
        "So-called ANSI music historically reused the ANSI Delete Line " +
        "sequence, which full-screen editors may need. BananaCom later " +
        "used `ESC [ N`, which is actually the Erase Field sequence. " +
        "SyncTERM's `ESC [ |` form uses a legal private extension."
  }

  static graphicsHelp_() { graphicsHelp_("") }

  static graphicsHelp_(changes) {
    return "# Graphics\n\n" + changes +
        "None uses ordinary terminal emulation. RIP v1 " +
        "selects its EGA, CP437 and RIPterm preset. RIP v3 uses ANSI screen " +
        "modes. SkyPix uses the selected canvas, encoding and Amiga font. " +
        "Its initial preset is 640x200, Latin-1 and Pearl 8. Kick 1.3 and Kick 3.1 select the " +
        "original Amiga rendering differences; tested Kick 2.04 matches 3.1. " +
        "SkyPix font choices come from Amiga Font Management. " +
        "IGS 2.21 starts in Atari ST 80x25 (640x200 colour) with Atari ST encoding " +
        "and font. It hides the status line to use the full screen. You can show it " +
        "again with Hide Status Line. Leaving IGS restores the connection default. " +
        "The 320x200 colour and 640x400 monochrome modes and UTF-8 " +
        "encoding are also available. BIG 1.03 starts with EGA 640x350, " +
        "CP437 and the original IBM console font. CGA 640x200, 640x480 and UTF-8 " +
        "are also available. Commands are being implemented; see BIG conformance coverage. " +
        "DDO F/X 2.0 recognizes DDO commands within the selected terminal emulation. Turbo56K uses C64 PETSCII, bitmap graphics and sound."
  }

  static fileHelp_ {
    return "Save a copy of the session log here. Leave blank to keep messages only in memory."
  }

  static appendHelp_ {
    return "Yes keeps earlier sessions in the file. No replaces the file when a new connection opens."
  }

  static logFileHelp_() { "# Log File\n\n" + fileHelp_ + " " + appendHelp_ }

  static logLevelHelp_(kind, description) {
    return "# %(kind) Log Level\n\n" + description + "\n\n" + LogHelp.levels +
        "\n\nThis sets the initial level. Use Logs & Capture in the Online Menu to adjust it for one connection."
  }

  static logHelp_() {
    return "# Log Configuration\n\n" + LogHelp.description + "\n\n" +
        Help.option_("Log Filename", fileHelp_) +
        Help.option_("File Transfer Log Level", LogHelp.transfer) +
        Help.option_("Protocol Log Level", LogHelp.protocol) +
        Help.option_("CTerm Log Level", LogHelp.cterm) +
        Help.option_("Append Log File", appendHelp_) + LogHelp.levels
  }

  static backgroundNames_(mode) {
    if (mode == ScreenMode.c128_80) {
      return ["Black", "Dark Blue", "Dark Green", "Dark Cyan", "Dark Red",
          "Dark Purple", "Dark Yellow", "Light Gray", "Medium Gray", "Light Blue",
          "Light Green", "Light Cyan", "Light Red", "Light Purple", "Light Yellow", "White"]
    }
    var names = ["Black", "White", "Red", "Cyan", "Purple", "Green", "Blue", "Yellow"]
    if (mode == ScreenMode.vic20) {
      names.addAll(["Orange", "Light Orange", "Pink", "Light Cyan", "Light Purple",
          "Light Green", "Light Blue", "Light Yellow"])
    } else {
      names.addAll(["Orange", "Brown", "Light Red", "Dark Gray", "Medium Gray",
          "Light Green", "Light Blue", "Light Gray"])
    }
    return names
  }

  static backgroundRow_(app, d) {
    var mode = d["screenMode"]
    var names = backgroundNames_(mode)
    var current = d["commodoreBackground"]
    var row = row_("Background Colour", names[current], names, Fn.new {
      var colors = d["palette"]
      if (colors.count == 0) {
        colors = Menu.paletteDefaults(mode)[1]
        if (mode == ScreenMode.c128_80 && d["yellowIsYellow"]) colors[6] = 0xa8a800
      }
      var value = MenuUi.choice(app, "Background Colour", names, current,
          fieldHelp_("commodoreBackground", d), null, PaletteSwatchList.new(colors), 20)
      if (value != null) d["commodoreBackground"] = value
    })
    row[3][1] = "enum"
    row[3][2] = "commodoreBackground"
    return row
  }

  static paletteHelp_() {
    return "# Edit Palette\n\nReset to Default restores the entire screen mode palette. " +
        "Switching to a mode with a different default palette also resets it.\n\n" +
        "Select an existing color and press Enter or " +
        "F2 to edit it. Select the blank final row or press Insert to append " +
        "the mode's default color. Delete removes the final color above the " +
        "minimum required by the screen mode. Short palettes repeat to fill " +
        "all sixteen entries."
  }

  static paletteColorHelp_() {
    return "# Edit Palette Entry\n\nThe two preview rows show this colour " +
        "as foreground and background against every palette position. " +
        "Click one of these combinations to show it in the larger sample. " +
        "The RGB ramps accept decimal input from 0 to 255; Delete starts " +
        "a new number. The HSV ramps provide visual adjustment without " +
        "displaying rounded values, and Hex accepts a six-digit RGB value.\n\n" +
        "Left and Right adjust one unit. Page Up and Page Down make larger " +
        "changes. Click a ramp to jump to that position, or use the mouse " +
        "wheel to move one unit. Up and Down move between fields and wrap " +
        "at the ends. Home selects Red and End selects the button row. " +
        "`\%` or Default restores the mode default. Enter accepts the " +
        "colour; Escape cancels the changes."
  }

  static explicitSortHelp_() {
    return "# Explicit Sort Order\n\nThis number manually overrides normal " +
        "directory sorting and is not used for any other purpose. The " +
        "default is `0`."
  }

  static changeConnection_(d, type) {
    var old = d["connType"]
    if (old == 6 && type != 6) {
      d["user"] = d["password"]
      d["password"] = d["syspass"]
      d["syspass"] = ""
    } else if (old != 6 && type == 6) {
      d["syspass"] = d["password"]
      d["password"] = d["user"]
      d["user"] = ""
    }
    d["connType"] = type
    if (type == ConnType.dModem) {
      d["port"] = 0
    } else if (network_(type)) {
      var port = Menu.defaultPort(type)
      if (port >= 1 && port <= 65535) d["port"] = port
    }
  }

  static family_(mode) {
    if ((mode >= 17 && mode <= 19) || mode == ScreenMode.vic20) return 1
    if (mode == 20 || mode == 21) return 2
    if (mode == 25 || mode == 26) return 3
    if (mode >= 27 && mode <= 29) return 4
    if (proterm_(mode)) return 5
    return 0
  }

  static encodingFamily_(encoding) {
    if (encoding == 24 || encoding == 25) return 1
    if (encoding == 23) return 2
    if (encoding == 26) return 3
    if (encoding == 28) return 4
    return 0
  }

  static familyMode_(family) {
    if (family == 1) return 17
    if (family == 2) return 20
    if (family == 3) return 25
    if (family == 4) return 28
    return 1
  }

  static fontIndex_(name) {
    for (row in Menu.fontsCatalog) {
      if (row[1] == name) return row[0]
    }
    return null
  }

  static fixedFont_(mode, encoding) {
    if (mode == 17 || mode == ScreenMode.vic20) return encoding == 24 ? 32 : 33
    if (mode == 18 || mode == 19) return encoding == 24 ? 34 : 35
    if (mode == 20 || mode == 21) return 36
    if (mode == 25 || mode == 26) return 43
    return 44
  }

  static selectFont_(d, index) {
    var fonts = Menu.fontsCatalog
    if (d["screenMode"] == ScreenMode.vic20 && (index == 32 || index == 33)) {
      d["font"] = index == 33 ? "VIC-20 (Lower)" : "VIC-20 (UPPER)"
    } else if (index < fonts.count) d["font"] = fonts[index][1]
  }

  static proterm_(mode) { mode == ScreenMode.protermIIc || mode == ScreenMode.protermIIgs }

  static skyPix_(mode) { mode == 3 || mode == 4 }

  static changeEncoding_(d, encoding) {
    if (encoding == d["encoding"]) return
    if (d["graphics"] == GraphicsMode.turbo56k) d["graphics"] = GraphicsMode.none
    if (skyPix_(d["graphics"])) {
      d["encoding"] = encoding
      return
    }
    if (encoding == Codepage.appleIIc || encoding == Codepage.appleIIgs) {
      changeScreen_(d, encoding == Codepage.appleIIc ? ScreenMode.protermIIc : ScreenMode.protermIIgs)
      return
    }
    if (d["graphics"] == 6 && (encoding == 0 || encoding == 255)) {
      d["encoding"] = encoding
      selectFont_(d, 0)
      return
    }
    if (d["graphics"] == 6) d["graphics"] = 0
    if (d["graphics"] == 5 && (encoding == 28 || encoding == 255)) {
      d["encoding"] = encoding
      selectFont_(d, 44)
      return
    }
    d["encoding"] = encoding
    var family = encodingFamily_(encoding)
    if (family_(d["screenMode"]) != family) {
      setScreenMode_(d, familyMode_(family))
      if (family == 0) d["noStatus"] = false
    }
    if (family != 0 || d["graphics"] == 1 || d["graphics"] == GraphicsMode.igs221) {
      changeGraphics_(d, GraphicsMode.none)
    }
    if (family != 0) {
      selectFont_(d, fixedFont_(d["screenMode"], encoding))
    } else {
      var choices = Menu.fontsForEncoding(encoding)
      if (choices.count > 0) d["font"] = choices[0][1]
    }
  }

  static customGeometry_(saved) {
    if (saved != null) return saved.toList
    var s = Menu.settings
    return [s.customColumns, s.customRows, s.customFontHeight, s.customAspectWidth, s.customAspectHeight]
  }

  static customModeRow_(app, d) {
    var saved = d["customScreenMode"]
    var g = customGeometry_(saved)
    var source = saved == null ? "Program Settings" : "Profile"
    var summary = "%(g[0])x%(g[1]), 8x%(g[2]), %(g[3]):%(g[4]) (%(source))"
    return row_("Custom Screen Mode", summary, Fn.new { editCustomMode_(app, d) })
  }

  static editCustomMode_(app, d) {
    var g = customGeometry_(d["customScreenMode"])
    var labels = ["Columns", "Rows", "Font Height", "Aspect Ratio Width", "Aspect Ratio Height"]
    var source = d["customScreenMode"] == null ? "Program Settings" : "this profile"
    var help = "The current mode comes from %(source). Save Mode stores all five values in the profile. " +
        "Use Program Settings restores inheritance. Escape discards this edit."
    var selected = 0
    while (true) {
      var rows = (0...5).map {|i| [i, line_(labels[i], g[i])] }.toList
      rows.add([5, "Save Mode"])
      rows.add([6, "Use Program Settings"])
      selected = MenuUi.menu(app, "Custom Screen Mode", rows, selected, help,
          null, null, line_("", 2147483647).count + 4)
      if (selected == null) return
      if (selected >= 5) {
        if (selected == 5 && (g[0] > 255 || g[1] > 255 || g[2] > 64)) {
          Alert.show(app, "Custom Screen Mode",
              "A saved BBS mode supports up to 255 columns, 255 rows and a 64-pixel font height. Adjust the inherited values before saving.")
          continue
        }
        d["customScreenMode"] = selected == 5 ? g : null
        if (d["graphics"] == 2) setScreenMode_(d, rip3Mode_(d["screenMode"], d["customScreenMode"]))
        return
      }
      var minimum = [40, 14, 8, 1, 1]
      var maximum = [255, 255, 64, 2147483647, 2147483647]
      var units = ["columns", "rows", "pixels per character", "for the width", "for the height"]
      var fieldHelp = "# %(labels[selected])\n\nEnter %(minimum[selected]) through %(maximum[selected]) %(units[selected]). "
      if (selected >= 3) fieldHelp = fieldHelp + "The two values set the display aspect ratio, for example 4 by 3."
      var value = MenuUi.integer(app, labels[selected], labels[selected], g[selected],
          minimum[selected], maximum[selected], fieldHelp)
      if (value != null) g[selected] = value
    }
  }

  static rip3Mode_(mode, custom) {
    return Menu.rip3ScreenModeChoices(custom).any {|row| row[0] == mode } ? mode : 4
  }

  // Presets, fonts and encodings can also select a different screen mode.
  static setScreenMode_(d, mode) {
    if (mode == d["screenMode"]) return
    if (d["palette"] is List && d["palette"].count > 0) {
      var old = Menu.paletteDefaults(d["screenMode"])
      var next = Menu.paletteDefaults(mode)
      if (old == null || next == null || old[0] != next[0] ||
          !sameDefaultPalette_(old[1], next[1], 16)) {
        // Preview drafts share the original list.
        d["palette"] = []
      }
    }
    d["screenMode"] = mode
  }

  static changeScreen_(d, mode) {
    if (d["graphics"] == GraphicsMode.turbo56k) {
      if (mode == ScreenMode.c64) return
      d["graphics"] = GraphicsMode.none
    }
    if (d["graphics"] == 2 && !Menu.rip3ScreenModeChoices(d["customScreenMode"]).any {|row| row[0] == mode }) {
      d["graphics"] = 0
    }
    var old = d["screenMode"]
    setScreenMode_(d, mode)
    if (skyPix_(d["graphics"])) return
    if (d["graphics"] == 6 && (mode == 32 || mode == 23 || mode == 4)) {
      selectFont_(d, 0)
      return
    }
    if (d["graphics"] == 6) d["graphics"] = 0
    if (d["graphics"] == 5 && family_(mode) == 4) {
      selectFont_(d, 44)
      return
    }
    var leavingIgs = d["graphics"] == GraphicsMode.igs221
    if (leavingIgs) changeGraphics_(d, GraphicsMode.none)
    var family = family_(mode)
    if (proterm_(mode)) {
      if (!proterm_(old)) d["noStatus"] = true
      selectFont_(d, mode == ScreenMode.protermIIc ? Font.appleIIc : Font.appleIIgs)
      d["encoding"] = mode == ScreenMode.protermIIc ? Codepage.appleIIc : Codepage.appleIIgs
      d["graphics"] = 0
      return
    }
    if (family == 0) {
      if (family_(old) != 0) {
        d["encoding"] = 0
        selectFont_(d, 0)
        if (!leavingIgs) d["noStatus"] = false
      }
      if (d["graphics"] == 1 && mode != 5) d["graphics"] = 0
      return
    }
    if (family == 1 && encodingFamily_(d["encoding"]) != 1) {
      d["encoding"] = (mode == ScreenMode.c64 || mode == ScreenMode.vic20) ? Codepage.petsciiUpper : Codepage.petsciiLower
    } else if (family == 2) {
      d["encoding"] = 23
    } else if (family == 3) {
      d["encoding"] = 26
    } else if (family == 4) {
      d["encoding"] = 28
    }
    selectFont_(d, fixedFont_(mode, d["encoding"]))
    d["graphics"] = 0
    if (family == 1 || family == 2) d["noStatus"] = true
  }

  static changeFont_(d, name) {
    if (name == d["font"]) return
    var index = fontIndex_(name)
    if (index == Font.appleIIc || index == Font.appleIIgs) {
      changeScreen_(d, index == Font.appleIIc ? ScreenMode.protermIIc : ScreenMode.protermIIgs)
      d["font"] = name
      return
    }
    if (proterm_(d["screenMode"])) changeScreen_(d, ScreenMode.c80x25)
    var encoding = Menu.fontEncoding(name)
    if (encoding != null && d["encoding"] != 255) {
      if (encoding != d["encoding"]) changeEncoding_(d, encoding)
      if (index >= 32 && index <= 33) setScreenMode_(d, 17)
      if (index >= 34 && index <= 35 &&
          (d["screenMode"] < 18 || d["screenMode"] > 19)) {
        setScreenMode_(d, 18)
      }
      if (index == 36 && family_(d["screenMode"]) != 2) {
        setScreenMode_(d, 20)
      }
      if (index == 43 && family_(d["screenMode"]) != 3) {
        setScreenMode_(d, 25)
      }
      if (index == 44 && family_(d["screenMode"]) != 4) {
        setScreenMode_(d, 28)
      }
    }
    d["font"] = name
    if (d["graphics"] == 6 && index != 0) d["graphics"] = 0
    if (d["graphics"] == 1 && index != 45) d["graphics"] = 0
    if (family_(d["screenMode"]) != 0 && !(d["graphics"] == GraphicsMode.igs221 && index == Font.atariSt)) {
      changeGraphics_(d, GraphicsMode.none)
    }
  }

  static changeGraphics_(d, version) {
    var wasSkyPix = skyPix_(d["graphics"])
    if (version != d["graphics"]) {
      if (version == GraphicsMode.igs221) {
        d["noStatus"] = true
      } else if (d["graphics"] == GraphicsMode.igs221) {
        var defaults = Menu.defaults
        d["noStatus"] = d.containsKey("defaultNoStatus") ? d["defaultNoStatus"] : defaults != null && defaults.noStatus
      }
    }
    d["graphics"] = version
    if (skyPix_(version) && !wasSkyPix) {
      setScreenMode_(d, 30)
      d["encoding"] = 17
    }
    if (version == GraphicsMode.turbo56k) {
      setScreenMode_(d, ScreenMode.c64)
      d["encoding"] = Codepage.petsciiUpper
      selectFont_(d, Font.commodore64Upper)
      d["noStatus"] = true
    } else if (version == 6) {
      setScreenMode_(d, 23)
      d["encoding"] = 0
      selectFont_(d, 0)
    } else if (version == GraphicsMode.igs221) {
      setScreenMode_(d, ScreenMode.atariSt80x25)
      d["encoding"] = Codepage.atariSt
      selectFont_(d, Font.atariSt)
    } else if (version == 1) {
      setScreenMode_(d, 5)
      d["encoding"] = 0
      selectFont_(d, 45)
    } else if (version == 2) {
      if (!ansi_(d["screenMode"])) {
        d["encoding"] = 0
        selectFont_(d, 0)
      }
      setScreenMode_(d, rip3Mode_(d["screenMode"], d["customScreenMode"]))
    }
  }

  static copyDraft_(d) {
    var copy = {}
    for (key in d.keys) copy[key] = d[key]
    return copy
  }

  // A 40-column screen gives a 36-column popup. Its frame, list padding
  // and scrollbar take five more cells.
  static notedChoiceWidth_ { 36 }
  static notedLabelWidth_ { notedChoiceWidth_ - 5 }

  static graphicsChoices_(d, catalog) {
    var compatible = []
    var presets = []
    var changes = ""
    var screenNames = Menu.screenModes
    var encodingNames = Menu.encodings
    var wasSkyPix = skyPix_(d["graphics"])
    for (row in catalog) {
      var preview = copyDraft_(d)
      changeGraphics_(preview, row[0])
      var values = []
      var fields = []
      var details = []
      if (preview["screenMode"] != d["screenMode"]) {
        values.add(screenNames[preview["screenMode"]])
        fields.add("mode")
        details.add("Screen Mode to %(values[-1])")
      }
      if (preview["encoding"] != d["encoding"]) {
        values.add(MenuUi.rowName(encodingNames, preview["encoding"]))
        fields.add("enc")
        details.add("Encoding to %(values[-1])")
      }
      var isSkyPix = skyPix_(preview["graphics"])
      if (isSkyPix != wasSkyPix || (!isSkyPix && preview["font"] != d["font"])) {
        values.add(isSkyPix ? "%(preview["amigaFont"]) %(preview["amigaFontSize"])" : preview["font"])
        fields.add("font")
        details.add("Font to %(values[-1])")
      }
      if (preview["noStatus"] != d["noStatus"]) {
        details.add("Hide Status Line to " + yesNo_(preview["noStatus"]))
        if (values.count == 0) values.add(preview["noStatus"] ? "hide status" : "show status")
      }
      if (values.count == 0) {
        compatible.add(row)
      } else {
        var label = "%(row[1]) (%(values.join(", ")))"
        if (Screen.checked_(Screen.textWidth(label, 0)) > notedLabelWidth_) {
          label = "%(row[1]) (%(fields.join("/")))"
          if (Screen.checked_(Screen.textWidth(label, 0)) > notedLabelWidth_) label = label.replace("Kick ", "")
        }
        presets.add([row[0], label])
        changes = changes + "- %(row[1]) sets %(details.join(", ")).\n"
      }
    }
    compatible.addAll(presets)
    if (changes != "") changes = "Changes from the current profile settings\n\n" + changes + "\n"
    return [compatible, presets.count > 0 ? notedChoiceWidth_ : 0, changes]
  }

  static graphicsOffLabel_(name, graphics) {
    var width = notedLabelWidth_
    var note = " (turns off %(graphics))"
    if (Screen.checked_(Screen.textWidth(name + note, 0)) <= width) return name + note
    note = " (off %(graphics))"
    var remaining = width - Screen.checked_(Screen.textWidth(note, 0))
    if (Screen.checked_(Screen.textWidth(name, 0)) <= remaining) return name + note
    // Preserve trailing variant names such as "(thin)" where possible.
    var clusters = Text.graphemes(name)
    var tail = ""
    var tailWidth = 0
    for (i in (clusters.count - 1)..0) {
      var cells = Screen.checked_(Screen.textWidth(clusters[i], 0))
      if (tailWidth + cells > 7) break
      tail = clusters[i] + tail
      tailWidth = tailWidth + cells
    }
    var prefix = ""
    for (cluster in clusters) {
      if (Screen.checked_(Screen.textWidth(prefix + cluster, 0)) + tailWidth >= remaining) break
      prefix = prefix + cluster
    }
    return prefix + "…" + tail + note
  }

  static doorDetectionRow_(app, d) {
    var disabled = d["disabledDoorDetection"]
    var summary = "Custom"
    if (disabled == 0) summary = "All On"
    if (disabled == DoorDetection.all) summary = "All Off"
    return row_("Door Detection", summary, ["All On", "All Off", "Custom"], Fn.new {
      var doors = [[DoorDetection.ooii, "Operation Overkill"], [DoorDetection.pit, "The PIT!"],
                   [DoorDetection.mk, "Metal Knights"], [DoorDetection.lod, "Land of Devastation"]]
      var selected = DoorDetection.ooii
      var help = "# Door Detection\n\nSelect a door terminal to toggle " +
          "whether its startup banner is detected automatically. Escape returns to the entry editor."
      while (true) {
        var rows = doors.map {|door|
          var enabled = (d["disabledDoorDetection"] & door[0]) == 0
          return [door[0], line_(door[1], enabled ? "On" : "Off")]
        }.toList
        selected = MenuUi.menu(app, "Door Detection", rows, selected, help,
            null, null, line_("", "Off").count + 4)
        if (selected == null) return
        d["disabledDoorDetection"] = d["disabledDoorDetection"] ^ selected
      }
    })
  }

  static pairedFontNames_(d) {
    if (proterm_(d["screenMode"])) return [Font.name(Font.appleIIc), Font.name(Font.appleIIgs)]
    var c64 = [Font.name(Font.commodore64Upper), Font.name(Font.commodore64Lower)]
    if (c64.contains(d["font"])) return c64
    var c128 = [Font.name(Font.commodore128Upper), Font.name(Font.commodore128Lower)]
    if (c128.contains(d["font"])) return c128
    return []
  }

  static profileChoices_(d, field, catalog, change) {
    var graphics = d["graphics"]
    if (skyPix_(graphics) || (graphics == 0 && field != "font")) return [catalog, 0]
    var pair = field == "font" ? pairedFontNames_(d) : []
    var preferred = []
    var width = 0
    var mode = ["", "RIPv1", "RIPv3", "", "", "IGS", "BIG", "DDO F/X", "Turbo56K"][graphics]
    var compatible = []
    var changesEncoding = []
    var turnsOff = []
    for (row in catalog) {
      if (pair.count > 0) width = width.max(Screen.checked_(Screen.textWidth(row[1], 0)) + 5)
      var preview = copyDraft_(d)
      change.call(preview, row[0])
      if (graphics != 0 && preview["graphics"] == 0) {
        turnsOff.add([row[0], graphicsOffLabel_(row[1], mode)])
      } else if (pair.contains(row[0])) {
        preferred.insert(row[0] == d["font"] ? 0 : preferred.count, row)
      } else if (field == "font" && preview["encoding"] != d["encoding"]) {
        changesEncoding.add(row)
      } else {
        compatible.add(row)
      }
    }
    preferred.addAll(compatible)
    preferred.addAll(changesEncoding)
    preferred.addAll(turnsOff)
    if (turnsOff.count > 0) width = width.max(notedChoiceWidth_)
    return [preferred, width]
  }

  static editProfileChoice_(app, d, field, title, catalog, help, change) {
    var choices = profileChoices_(d, field, catalog, change)
    var value = MenuUi.choice(app, title, choices[0], d[field], help, null, null, choices[1])
    if (value != null) change.call(d, value)
  }

  static amigaFontRow_(app, d) {
    return row_("Font", "%(d["amigaFont"]) %(d["amigaFontSize"])", Fn.new {
      var families = Menu.amigaFonts
      if (families is Error) {
        Alert.show(app, "Amiga Fonts", families.message)
        return
      }
      var choices = []
      var strikes = []
      var current = 0
      for (family in families) {
        for (height in family.sizes) {
          if (Text.caselessKey(family.name) == Text.caselessKey(d["amigaFont"]) && height == d["amigaFontSize"]) current = strikes.count
          choices.add([strikes.count, "%(family.name) %(height)"])
          strikes.add([family.name, height])
        }
      }
      var value = MenuUi.choice(app, "Amiga Font", choices, current,
          fieldHelp_("amigaFont", d))
      if (value != null) {
        d["amigaFont"] = strikes[value][0]
        d["amigaFontSize"] = strikes[value][1]
      }
    })
  }

  static editColor_(app, color, defaultColor, colors, entry) {
    return PaletteColorPicker.choose(app, color, defaultColor, colors,
        entry, paletteColorHelp_())
  }

  static sameDefaultPalette_(left, right, count) {
    if (left.count != count) return false
    for (i in 0...left.count) {
      if (left[i] != right[i]) return false
    }
    return true
  }

  static hexColor_(value) {
    var digits = ["0", "1", "2", "3", "4", "5", "6", "7",
        "8", "9", "A", "B", "C", "D", "E", "F"]
    var result = ""
    for (shift in [20, 16, 12, 8, 4, 0]) {
      result = result + digits[(value >> shift) & 15]
    }
    return result
  }

  static editPalette_(app, d, onChange) {
    var paletteInfo = Menu.paletteDefaults(d["screenMode"])
    if (paletteInfo == null) {
      Alert.show(app, "Palette", "The screen mode has no editable palette.")
      return
    }
    var minimum = paletteInfo[0]
    var defaults = paletteInfo[1]
    var colors = d["palette"]
    var selected = 0
    var view = ChoiceViewState.new()
    while (colors.count < minimum) colors.add(defaults[colors.count])
    while (true) {
      var choices = [[-1, "Reset to Default"]]
      for (i in 0...colors.count) {
        choices.add([i, "Color %(i): #%(hexColor_(colors[i]))"])
      }
      if (colors.count < 16) choices.add([colors.count, ""])
      var commands = {}
      if (colors.count < 16) commands[Key.insert] = ["insert", true]
      if (colors.count > minimum) commands[Key.delete] = ["delete", false]
      commands[Key.f2] = ["edit", false]
      var result = MenuUi.commandChoice(app, "Edit Palette Entries", choices,
          selected, paletteHelp_(), commands, Fn.new {|value|
        var command = value[0]
        var picked = value[1]
        selected = picked
        if (picked == -1 && command != "insert") {
          if (command == "select") colors = []
        } else if (command == "delete") {
          if (colors.count > minimum) {
            colors.removeAt(-1)
            selected = selected.min(colors.count - 1).max(0)
            d["palette"] = colors
            onChange.call()
          }
        } else if (command == "insert" || picked == colors.count) {
          if (colors.count < 16) colors.add(defaults[colors.count])
          d["palette"] = colors
          onChange.call()
        } else {
          var color = editColor_(app, colors[picked], defaults[picked],
              colors, picked)
          if (color != null) {
            colors[picked] = color
            d["palette"] = colors
            onChange.call()
          }
        }
      }, view)
      if (result == null || colors.count == 0) {
        if (sameDefaultPalette_(colors, defaults, minimum)) colors = []
        d["palette"] = colors
        onChange.call()
        return
      }
    }
  }

  static editLog_(app, d, onChange) {
    var selected = 0
    var view = ChoiceViewState.new()
    var minimumWidth = logLine_("", "").count + MenuUi.choiceWidth(Menu.logLevels) + 4
    while (true) {
      var rows = [
        [0, logLine_("Log Filename", d["logFile"])],
        [1, logLine_("File Transfer Log Level",
            MenuUi.rowName(Menu.logLevels, d["xferLogLevel"]))],
        [2, logLine_("Protocol Log Level",
            MenuUi.rowName(Menu.logLevels, d["protocolLogLevel"]))],
        [3, logLine_("CTerm Log Level",
            MenuUi.rowName(Menu.logLevels, d["ctermLogLevel"]))],
        [4, logLine_("Append Log File", yesNo_(d["appendLogFile"]))]
      ]
      var picked = MenuUi.menu(app, "Log Configuration", rows, selected,
          logHelp_(), Fn.new {|value|
        selected = value
        if (value == 0) {
          var next = MenuUi.prompt(app, "Log File", "Log filename",
              d["logFile"], Menu.maxPathLength, false, logFileHelp_())
          if (next != null) d["logFile"] = next
        } else if (value == 1) {
          var next = MenuUi.choice(app, "File Transfer Log Level",
              Menu.logLevels, d["xferLogLevel"],
              logLevelHelp_("File Transfer", LogHelp.transfer))
          if (next != null) d["xferLogLevel"] = next
        } else if (value == 2) {
          var next = MenuUi.choice(app, "Protocol Log Level",
              Menu.logLevels, d["protocolLogLevel"],
              logLevelHelp_("Protocol", LogHelp.protocol))
          if (next != null) d["protocolLogLevel"] = next
        } else if (value == 3) {
          var next = MenuUi.choice(app, "CTerm Log Level",
              Menu.logLevels, d["ctermLogLevel"], logLevelHelp_("CTerm", LogHelp.cterm))
          if (next != null) d["ctermLogLevel"] = next
        } else if (value == 4) {
          d["appendLogFile"] = !d["appendLogFile"]
        }
        onChange.call()
      }, view, minimumWidth)
      if (picked == null) return
    }
  }

  // Run password actions on the current draft, including unsaved endpoint edits.
  static passwordProfile_(b, d) {
    var p = (b is DirectoryEntry ? b.profile : b).copy()
    p.addr = d["addr"]
    p.port = d["port"]
    p.connType = d["connType"]
    p.user = d["user"]
    p.password = d["password"]
    p.syspass = d["syspass"]
    p.passwordRef = d["passwordRef"]
    p.systemPasswordRef = d["systemPasswordRef"]
    return p
  }

  static passwordDraft_(app, b, d, field) {
    var p = passwordProfile_(b, d)
    var changed
    if (field == null) {
      changed = PasswordManager.manage_(app, p, false, d["name"])
    } else {
      changed = PasswordManager.enter_(app, p, field == "syspass", d["name"])
    }
    if (changed) {
      d["password"] = p.password
      d["syspass"] = p.syspass
      d["passwordRef"] = p.passwordRef
      d["systemPasswordRef"] = p.systemPasswordRef
    }
  }

  static rows_(app, b, d, defaults) { rows_(app, b, d, defaults, null) }

  static rows_(app, b, d, defaults, savedSsh) {
    // Preserve field order for the Retro tabs. Classic uses the last slot
    // to group the visible fields, omitting empty submenus.
    var rows = []
    var add = Fn.new {|group, row|
      row.add(group)
      rows.add(row)
    }
    if (!defaults) add.call(null, nameRow_(app, b, d))
    var addrLabel = "Address"
    if (d["connType"] == 7) {
      addrLabel = "Phone Number"
    } else if (d["connType"] == ConnType.dModem) {
      addrLabel = "Phone or SIP URI"
    } else if (d["connType"] == 8 || d["connType"] == 9) {
      addrLabel = "Device Name"
    } else if (d["connType"] == 10) {
      addrLabel = "Command"
    }
    if (!defaults) add.call(null, textRow_(app, d, "addr", addrLabel, 64, false))

    var settings = Menu.settings
    var types = connectionChoices_(defaults)
    var name = MenuUi.rowName(types, d["connType"])
    if (d["connType"] == ConnType.dModem && !types.any {|row| row[0] == ConnType.dModem }) {
      name = "D-Modem (unavailable)"
    }
    add.call(null, row_("Connection Type", name, types, Fn.new {
      var value = MenuUi.choice(app, "Connection Type", types, d["connType"], connectionTypeHelp_())
      if (value == ConnType.unknown) {
        autodetect(app, d, null, savedSsh)
      } else if (value != null) {
        changeConnection_(d, value)
      }
    }))
    if (!defaults && d["connType"] == ConnType.dModem) {
      var init = textRow_(app, d, "dModemInit", "D-Modem init", 63, false)
      if (d["dModemInit"] == "") init[0] = line_("D-Modem init", "<Program Settings>")
      init[2] = Fn.new { d["dModemInit"] = "" }
      add.call("Connection Options", init)
      if (settings.sipIsVoipMs) {
        var route = choiceRow_(app, d, "voipMsRoute", "VoIP.ms route",
            [[0, "Default"], [1, "Premium"], [2, "Value"]])
        route[2] = Fn.new { d["voipMsRoute"] = 0 }
        add.call("Connection Options", route)
      }
    }
    if (websocket_(d["connType"])) {
      add.call("Connection Options", textRow_(app, d, "webSocketTarget", "WebSocket Path and Query", 2048, false))
    }
    if (network_(d["connType"])) {
      add.call("Connection Options", choiceRow_(app, d, "addressFamily", "Address Family",
          Menu.addressFamilies))
    }
    if (serial_(d["connType"])) {
      add.call("Connection Options", row_("Flow Control",
          MenuUi.rowName(Menu.flowControls, d["flowControl"]),
          d["connType"] == 9 ? Menu.flowControlsNoRts : Menu.flowControls, Fn.new {
        var choices = Menu.flowControls
        if (d["connType"] == 9) choices = Menu.flowControlsNoRts
        var current = d["flowControl"]
        var found = false
        for (row in choices) {
          if (row[0] == current) found = true
        }
        if (!found) current = choices[-1][0]
        var value = MenuUi.choice(app, "Flow Control", choices, current,
            fieldHelp_("flowControl", d))
        if (value != null) d["flowControl"] = value
      }))
      add.call("Connection Options", row_("Comm Rate", rateName_(d["bpsRate"], "Current"),
          d["connType"] == 7 ? Menu.rates : Menu.serialRates(d["addr"]), Fn.new {
        var rates = Menu.rates
        if (d["connType"] != 7) rates = Menu.serialRates(d["addr"])
        var current = rateSelection_(rates, d["bpsRate"])
        var value = MenuUi.choice(app, "Comm Rate", rates, current,
            commRateHelp_(d["connType"]))
        if (value != null) d["bpsRate"] = value
      }))
      add.call("Connection Options", row_("Stop Bits", d["stopBits"], Fn.new {
        d["stopBits"] = d["stopBits"] == 1 ? 2 : 1
      }))
      add.call("Connection Options", row_("Data Bits", d["dataBits"], Fn.new {
        d["dataBits"] = d["dataBits"] == 8 ? 7 : 8
      }))
      add.call("Connection Options", choiceRow_(app, d, "parity", "Parity", Menu.parities))
    } else if (network_(d["connType"])) {
      add.call("Connection Options", row_("TCP Port", d["port"], [65535], Fn.new {
        var value = MenuUi.integer(app, "TCP Port", "TCP port",
            d["port"], 1, 65535, tcpPortHelp_())
        if (value != null) d["port"] = value
      }))
    }

    var userLabel = d["connType"] == 6 ? "SSH Username" : "Username"
    var passLabel = "Password"
    if (d["connType"] == 11) {
      passLabel = "GHost Program"
    } else if (d["connType"] == 6) {
      passLabel = "BBS Username"
    }
    var sysLabel = d["connType"] == 6 ? "BBS Password" : "System Password"
    add.call("Login & Passwords", textRow_(app, d, "user", userLabel, 30, false))
    var canStore = !defaults && d["connType"] != ConnType.mqtt && !Host.safeMode
    for (field in [["password", passLabel, "passwordRef"], ["syspass", sysLabel, "systemPasswordRef"]]) {
      var key = field[0]
      var label = field[1]
      var linked = d[field[2]] != ""
      if (key == "password" && [ConnType.sshNoAuth, ConnType.mbbsGhost].contains(d["connType"])) {
        add.call("Login & Passwords", textRow_(app, d, key, label, 128, false))
      } else if (canStore && (settings.requireSystemPasswords ||
          (settings.preferSystemPasswords && d[key] == ""))) {
        add.call("Login & Passwords", row_(label, linked ? "System store" : "<none>", Fn.new { passwordDraft_(app, b, d, key) }))
      } else if (!settings.requireSystemPasswords || Host.safeMode) {
        add.call("Login & Passwords", textRow_(app, d, key, label, 128, true, false))
      }
    }
    if (canStore) {
      var linked = d["passwordRef"] != "" || d["systemPasswordRef"] != ""
      var sources = ["Manage", "System store"]
      add.call("Login & Passwords", row_("Password Manager", sources[linked ? 1 : 0],
          sources, Fn.new { passwordDraft_(app, b, d, null) }))
    }
    if (ssh_(d["connType"])) {
      add.call("Connection Options", boolRow_(d, "sftpPublicKey", "SFTP Public Key"))
      add.call("Connection Options", boolRow_(d, "sshAllowAes128Cbc", "Allow AES128-CBC"))
      add.call("Connection Options", boolRow_(d, "sshAcceptEarlyData", "Accept Early Data"))
    }
    if (telnet_(d["connType"]) || serial_(d["connType"]) ||
        d["connType"] == ConnType.raw || d["connType"] == ConnType.dModem) {
      add.call("Connection Options", choiceRow_(app, d, "localEcho", "Initial local echo", [[2, "Off"], [1, "On"]]))
    }
    if (telnet_(d["connType"])) {
      add.call("Connection Options", boolRow_(d, "telnetNoBinary", "Binmode Broken"))
      add.call("Connection Options", boolRow_(d, "telnetForceBinary", "Force Binary Mode"))
      add.call("Connection Options", boolRow_(d, "deferTelnetNegotiation", "Defer Negotiate"))
    }
    if (tlsTelnet_(d["connType"])) {
      add.call("TLS Security", row_("Trust Web PKI", yesNo_(d["tlsTrustWebPki"]), ["Yes", "No"], Fn.new {
        d["tlsTrustWebPki"] = !d["tlsTrustWebPki"]
        if (d["tlsTrustWebPki"]) d["tlsTrustedCert"] = ""
      }))
      add.call("TLS Security", fileRow_(app, d, "tlsTrustedCert", "Trusted Certificate",
          Fn.new {|value|
        if (value.count > 0) d["tlsTrustWebPki"] = false
      }))
      add.call("TLS Security", fileRow_(app, d, "tlsClientCert", "TLS Client Cert."))
      add.call("TLS Security", fileRow_(app, d, "tlsClientKey", "TLS Client Key"))
      add.call("TLS Security", textRow_(app, d, "tlsPskIdentity", "TLS PSK Identity",
          128, false))
      add.call("TLS Security", textRow_(app, d, "tlsPsk", "TLS PSK (Text)", 256, true,
          false))
      add.call("TLS Security", choiceRow_(app, d, "tlsPskVersion", "TLS PSK Version",
          [[TLSVersion.tls13, "TLS 1.3"],
           [TLSVersion.tls12, "TLS 1.2 (compatibility)"]]))
    }

    var screenChoices = skyPix_(d["graphics"]) ? Menu.canvasModes : Menu.screenModeChoices
    var screenName = MenuUi.rowName(screenChoices, d["screenMode"])
    add.call("Display", row_("Screen Mode", screenName, screenChoices,
        Fn.new {
      var help = fieldHelp_("screenMode", d)
      editProfileChoice_(app, d, "screenMode", "Screen Mode", screenChoices, help,
          Fn.new {|draft, value| changeScreen_(draft, value) })
    }))
    if (d["screenMode"] == ScreenMode.custom) add.call("Display", customModeRow_(app, d))
    if (family_(d["screenMode"]) == 1 && d["graphics"] != GraphicsMode.turbo56k) {
      add.call("Display", backgroundRow_(app, d))
    }
    add.call("Display", boolRow_(d, "noAspectCorrection", "Use Square Pixels"))
    var encodingChoices = Menu.encodings
    add.call("Display", row_("Encoding", MenuUi.rowName(encodingChoices, d["encoding"]), encodingChoices,
        Fn.new {
      var help = fieldHelp_("encoding", d)
      editProfileChoice_(app, d, "encoding", "Encoding", encodingChoices, help,
          Fn.new {|draft, value| changeEncoding_(draft, value) })
    }))
    if (skyPix_(d["graphics"])) {
      add.call("Display", amigaFontRow_(app, d))
    } else if (d["screenMode"] == ScreenMode.vic20) {
      add.call("Display", row_("Font", d["font"], Fn.new {
        var banks = [[Codepage.petsciiUpper, "VIC-20 (UPPER)"], [Codepage.petsciiLower, "VIC-20 (Lower)"]]
        var bank = MenuUi.choice(app, "Font", banks, d["encoding"], fontHelp_())
        if (bank != null) changeEncoding_(d, bank)
      }))
    } else {
      var fontChoices = Menu.fontsCatalog.map {|row|
        return [row[1], row[1]]
      }.toList
      add.call("Display", row_("Font", d["font"], fontChoices, Fn.new {
        editProfileChoice_(app, d, "font", "Font", fontChoices, fontHelp_(),
            Fn.new {|draft, value| changeFont_(draft, value) })
      }))
    }
    if (ssh_(d["connType"]) || telnet_(d["connType"]) ||
        d["connType"] == 1 || d["connType"] == 2 ||
        d["connType"] == 10) {
      add.call("Terminal", row_("Terminal Type",
          d["termName"].count == 0 ? "<Automatic>" : d["termName"],
          Fn.new {
        var value = MenuUi.promptBytes(app, "Terminal Type", "Terminal Type",
            d["termName"], 31, false, terminalTypeHelp_())
        if (value != null) d["termName"] = value
      }))
    }
    if (proterm_(d["screenMode"])) {
      add.call("Terminal", boolRow_(d, "protermDestructiveBackspace", "Destructive Backspace"))
    } else {
      add.call("Terminal", boolRow_(d, "lfExpand", "LF Expand"))
    }
    var graphicsChoices = Menu.graphicsModes
    add.call("Display", row_("Graphics", MenuUi.rowName(graphicsChoices, d["graphics"]), graphicsChoices,
        Fn.new {
      var choices = graphicsChoices_(d, graphicsChoices)
      var value = MenuUi.choice(app, "Graphics", choices[0], d["graphics"],
          graphicsHelp_(choices[2]), null, null, choices[1])
      if (value != null) changeGraphics_(d, value)
    }))
    add.call("Terminal", doorDetectionRow_(app, d))
    if (ansi_(d["screenMode"]) || skyPix_(d["graphics"])) {
      if (d["graphics"] < 3 || d["graphics"] == GraphicsMode.ddofx20) {
        add.call("Terminal", choiceRow_(app, d, "music", "ANSI Music", Menu.musicModes))
        add.call("Terminal", boolRow_(d, "forceLcf", "Force LCF Mode"))
        add.call("Display", boolRow_(d, "yellowIsYellow", "Yellow is Yellow"))
      }
    } else if (d["screenMode"] == 19) {
      add.call("Display", boolRow_(d, "yellowIsYellow", "Yellow is Yellow"))
    }
    add.call("Display", boolRow_(d, "noStatus", "Hide Status Line"))
    if (defaults || family_(d["screenMode"]) == 1) {
      add.call("File Transfers", boolRow_(d, "autoDetectMultiPunter", "Detect Multi-Punter"))
    }
    add.call("File Transfers", textRow_(app, d, "dlDir", "Download Path",
        Menu.maxPathLength, false))
    add.call("File Transfers", textRow_(app, d, "ulDir", "Upload Path",
        Menu.maxPathLength, false))
    add.call(null, row_("Log Configuration", "", Fn.new {
      editLog_(app, d, Fn.new { update_(app, b, d, defaults) })
    }))
    if (!serial_(d["connType"])) {
      var rates = Menu.rates.map {|row| row[0] == 0 ? [0, "Unlimited"] : row }.toList
      var savedRate = d["bpsRate"]
      var nextPreset = rateSelection_(rates, savedRate)
      if (nextPreset != savedRate) {
        rates.insert(MenuUi.rowIndex(rates, nextPreset), [savedRate, savedRate.toString])
      }
      add.call("Terminal", row_("Fake Comm Rate", rateName_(savedRate, "Unlimited"), rates, Fn.new {
        var value = MenuUi.choice(app, "Fake Comm Rate", rates, savedRate,
            commRateHelp_(d["connType"]))
        if (value != null) d["bpsRate"] = value
      }))
    }
    add.call("Display", boolRow_(d, "hidePopups", "Hide Popups"))
    if (!defaults) {
      var scriptCount = d["wrenScripts"].count
      var scriptLabel = scriptCount == 0 ? "None" :
          (scriptCount == 1 ? "1 script" : "%(scriptCount) scripts")
      add.call(null, row_("Wren Scripts", scriptLabel, Fn.new {
        var pane = ScriptListPane.new(app, d["wrenScripts"], Fn.new {
          update_(app, b, d, defaults)
        })
        app.modal(pane)
      }))
    }
    var paletteCount = d["palette"].count
    var paletteLabel = "Default"
    if (paletteCount != 0) paletteLabel = "%(paletteCount) custom colors"
    var paletteRow = row_("Palette", paletteLabel, ["Default", "16 custom colors"], Fn.new {
      editPalette_(app, d, Fn.new { update_(app, b, d, defaults) })
    })
    if (paletteCount != 0) paletteRow[2] = Fn.new { d["palette"] = [] }
    add.call("Display", paletteRow)
    return rows
  }

  static apply_(app, b, d, defaults) {
    if (!validate_(app, d)) return false
    if (!update_(app, b, d, defaults)) return false
    return save_(app, b)
  }

  static sameDraft_(left, right) {
    for (key in left.keys) {
      if (left[key] is List && right[key] is List) {
        if (left[key].count != right[key].count) return false
        for (i in 0...left[key].count) {
          if (left[key][i] != right[key][i]) return false
        }
      } else if (left[key] != right[key]) {
        return false
      }
    }
    return true
  }

  static validate_(app, d) {
    if (tlsTelnet_(d["connType"])) {
      if ((d["tlsPskIdentity"].count == 0) !=
          (d["tlsPsk"].count == 0)) {
        Alert.show(app, "TLS Configuration",
            "TLS PSK Identity and TLS PSK must either both be set or both be empty.")
        return false
      }
      if ((d["tlsClientCert"].count == 0) !=
          (d["tlsClientKey"].count == 0)) {
        Alert.show(app, "TLS Configuration",
            "TLS Client Certificate and TLS Client Key must either both be set or both be empty.")
        return false
      }
      if (d["tlsTrustWebPki"] && d["tlsTrustedCert"].count > 0) {
        Alert.show(app, "TLS Configuration",
            "Web PKI and a connection-specific trusted certificate are mutually exclusive.")
        return false
      }
      if (d["tlsPskVersion"] != TLSVersion.tls12 &&
          d["tlsPskVersion"] != TLSVersion.tls13) {
        Alert.show(app, "TLS Configuration", "Invalid TLS PSK version.")
        return false
      }
    }
    return true
  }

  static credentialChoice_(app, p, d, system, changedEndpoint, changedValue) {
    var field = system ? "System Password" : "Password"
    if (system && p.connType == ConnType.sshNoAuth) field = "BBS Password"
    var kept = null
    var message = "You edited the local password for a linked field."
    if (changedEndpoint) {
      var next = passwordProfile_(p, d)
      if (!changedValue) {
        kept = Menu.rebindSecret_(p, next, system, d["name"])
        if (kept is Error) {
          Alert.show(app, "System Credential", kept.message)
          return null
        }
      }
      if (kept == null) {
        message = "This link cannot be kept for the new settings. Use Password Manager to link a credential after the change."
      } else {
        var account = PasswordManager.byEntry_(next) ? d["name"] : "%(PasswordManager.account_(next))@%(next.addr)"
        message = "Use the linked credential for %(account)?\n" +
            "%(p.connTypeName) (port %(p.port)) to %(next.connTypeName) (port %(next.port))"
      }
      if (next.connType == ConnType.telnet) message = message + "\nTelnet sends passwords unencrypted."
    }
    // SSH without authentication moves the BBS password between fields.
    var key = system ? "syspass" : "password"
    if (p.connType == ConnType.sshNoAuth && d["connType"] != ConnType.sshNoAuth) key = "password"
    if (p.connType != ConnType.sshNoAuth && d["connType"] == ConnType.sshNoAuth) key = system ? null : "syspass"
    if (!system && d["connType"] == ConnType.mbbsGhost) key = null
    var local = key != null && d[key] != ""
    var rows = []
    if (kept != null) rows.add("Keep using this credential")
    rows.add(local ? "Unlink and use local password" : "Unlink (no local password)")
    rows.add("Cancel")
    var popup = StandaloneChoice.new(message, rows)
    popup.title = "%(field) - System Credential"
    popup.keyHints = [["F1", "Help"], ["Enter", "Select"], ["Esc", "Cancel"]]
    popup.helpText = "# Linked Passwords\n\nKeeping a credential lets this entry use the same stored password " +
        "with the new protocol or port. If you later update that password, other entries using it " +
        "will see the change. A different host, account or password field requires a new selection.\n\n" +
        "Unlink removes only this entry's link. It uses the password in the personal list, " +
        "which may be different or empty. It never copies or deletes the stored password.\n\n" +
        "Choose Cancel or press Esc to abandon this change and keep all existing links."
    popup.bounds = Popup.centeredTitledBounds_(popup.title, message, rows.count + 1,
        40, false, Popup.appMessageFont_(app))
    popup.selected = rows.count - 1
    app.modal(popup)
    if (popup.result == null || popup.result == rows.count - 1) return null
    return popup.result == rows.count - 2 ? "" : kept
  }

  static update_(app, b, d, defaults) {
    var p = defaults || b is Profile ? b : b.profile
    if (sameDraft_(draft_(b), d)) return true
    if (d["webSocketTarget"] != p.webSocketTarget) {
      var edit = Fiber.new { p.webSocketTarget = d["webSocketTarget"] }
      edit.try()
      if (edit.error != null) {
        Alert.show(app, "WebSocket Path and Query",
            "Enter a path beginning with / and an optional query.")
        d["webSocketTarget"] = p.webSocketTarget
        return false
      }
      d["webSocketTarget"] = p.webSocketTarget
    }
    var tlsIdentityChanged = d["addr"] != p.addr || d["port"] != p.port ||
        d["connType"] != p.connType ||
        d["tlsTrustWebPki"] != p.tlsTrustWebPki ||
        d["tlsTrustedCert"] != p.tlsTrustedCert
    if (b is DirectoryEntry && !defaults && d["name"] != b.name) {
      var error = b.rename(d["name"])
      if (error != null) {
        Alert.show(app, "Entry Name", error.message)
        d["name"] = b.name
        return false
      }
    }
    var changedEndpoint = d["addr"] != p.addr || d["port"] != p.port ||
        d["connType"] != p.connType || d["user"] != p.user ||
        (p.connType == ConnType.sshNoAuth && p.password != d["password"])
    for (pair in [["password", "passwordRef", p.password, p.passwordRef],
                  ["syspass", "systemPasswordRef", p.syspass, p.systemPasswordRef]]) {
      if (pair[3] == "" || d[pair[1]] != pair[3]) continue
      if (changedEndpoint || d[pair[0]] != pair[2]) {
        var link = credentialChoice_(app, p, d, pair[0] == "syspass", changedEndpoint, d[pair[0]] != pair[2])
        if (link == null) {
          d["addr"] = p.addr
          d["port"] = p.port
          d["connType"] = p.connType
          d["user"] = p.user
          d["password"] = p.password
          d["syspass"] = p.syspass
          d["passwordRef"] = p.passwordRef
          d["systemPasswordRef"] = p.systemPasswordRef
          return false
        }
        d[pair[1]] = link
      }
    }
    if (!defaults && d["dModemInit"] != p.dModemInit) {
      var edit = Fiber.new { p.dModemInit = d["dModemInit"] }
      edit.try()
      if (edit.error != null) {
        Alert.show(app, "D-Modem init", "Enter one command line of up to 63 bytes.")
        d["dModemInit"] = p.dModemInit
        return false
      }
    }
    if (tlsIdentityChanged) d["tlsVersionFloor"] = TLSVersion.unknown
    p.addr = d["addr"]
    p.port = d["port"]
    p.connType = d["connType"]
    p.user = d["user"]
    p.password = d["password"]
    p.syspass = d["syspass"]
    p.passwordRef = d["passwordRef"]
    p.systemPasswordRef = d["systemPasswordRef"]
    p.addressFamily = d["addressFamily"]
    p.screenMode = d["screenMode"]
    p.customScreenMode = d["customScreenMode"]
    p.termName = d["termName"]
    p.font = d["font"]
    p.amigaFont = d["amigaFont"]
    p.amigaFontSize = d["amigaFontSize"]
    p.encoding = d["encoding"]
    p.music = d["music"]
    p.graphics = d["graphics"]
    p.comment = d["comment"]
    p.bpsRate = d["bpsRate"]
    p.noAspectCorrection = d["noAspectCorrection"]
    p.noStatus = d["noStatus"]
    p.autoDetectMultiPunter = d["autoDetectMultiPunter"]
    p.hidePopups = d["hidePopups"]
    p.disabledDoorDetection = d["disabledDoorDetection"]
    p.yellowIsYellow = d["yellowIsYellow"]
    p.forceLcf = d["forceLcf"]
    p.lfExpand = d["lfExpand"]
    p.commodoreBackground = d["commodoreBackground"]
    p.protermDestructiveBackspace = d["protermDestructiveBackspace"]
    p.dlDir = d["dlDir"]
    p.ulDir = d["ulDir"]
    p.logFile = d["logFile"]
    p.appendLogFile = d["appendLogFile"]
    p.xferLogLevel = d["xferLogLevel"]
    p.protocolLogLevel = d["protocolLogLevel"]
    p.ctermLogLevel = d["ctermLogLevel"]
    p.stopBits = d["stopBits"]
    p.dataBits = d["dataBits"]
    p.parity = d["parity"]
    p.flowControl = d["flowControl"]
    p.telnetNoBinary = d["telnetNoBinary"]
    p.telnetForceBinary = d["telnetForceBinary"]
    p.localEcho = d["localEcho"]
    p.deferTelnetNegotiation = d["deferTelnetNegotiation"]
    p.tlsTrustWebPki = d["tlsTrustWebPki"]
    p.tlsTrustedCert = d["tlsTrustedCert"]
    p.tlsClientCert = d["tlsClientCert"]
    p.tlsClientKey = d["tlsClientKey"]
    p.tlsPskIdentity = d["tlsPskIdentity"]
    p.tlsPsk = d["tlsPsk"]
    p.tlsPskVersion = d["tlsPskVersion"]
    p.tlsVersionFloor = d["tlsVersionFloor"]
    p.sftpPublicKey = d["sftpPublicKey"]
    p.sshAllowAes128Cbc = d["sshAllowAes128Cbc"]
    p.sshAcceptEarlyData = d["sshAcceptEarlyData"]
    p.sshFingerprint = d["sshFingerprint"]
    if (!defaults) {
      p.wrenScripts = d["wrenScripts"]
      p.voipMsRoute = d["voipMsRoute"]
    }
    p.palette = d["palette"]
    if (!defaults && b is DirectoryEntry) b.sortOrder = d["sortOrder"]
    return true
  }

  static save_(app, b) {
    var error = b is Profile ? Menu.saveDefaults() : b.save()
    if (error == null) return true
    Alert.show(app, "Save Failed", error.message)
    return false
  }
}
