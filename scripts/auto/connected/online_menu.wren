// Copyright (c) 2026 Stephen Hurd
// SPDX-License-Identifier: BSD-2-Clause

import "syncterm" for Conn, ConnType, Session, CTerm, Emulation, Error, FilePickerOptions, GraphicsMode, Hook, Host, Key, KeyEvent, Screen, Emoji, Mod
import "ui_app" for App
import "ui_list" for ListView
import "ui_pane" for Pane
import "ui_picker" for ListPicker
import "ui_popup" for Alert
import "connected" for Connected
import "music_menu" for MusicMenu
import "capture_menu" for CaptureMenu
import "font_pick" for FontApp
import "scrollback_view" for ScrollbackView
import "wren_console" for WrenConsole
import "session_log" for SessionLogView
import "transfer_pick" for TransferFlow
import "sftp_app" for SftpApp
import "emoji_pick" for EmojiFlow

class OnlineMenuList is ListView {
  construct new(rows) {
    super()
    _rows = rows
  }

  handleKey_(key) {
    if (key.shortcut_ == Key.right && selected != null && _rows[selected][2] is List) {
      return super.handleKey_(KeyEvent.new(Key.enter))
    }
    return super.handleKey_(key)
  }
}

// Settings stay in their parent menu so Esc cancels just the picker
// and several values can be changed on one visit.
class OnlineSetting {
  construct new(names, selected, help, apply) {
    _names = names
    _selected = selected
    _help = help
    _apply = apply
  }

  toString { _names[_selected] }

  names { _names }
  selected { _selected }
  help { _help }

  select(index) {
    _apply.call(index)
    _selected = index
  }
}

class OnlineCycle is OnlineSetting {
  construct new(names, selected, apply) {
    super(names, selected, null, apply)
  }

  advance() { select((selected + 1) % names.count) }

  // Reserve the longest value so cycling doesn't resize the pane.
  width { names.reduce(0) {|w, name| w.max(name.count) } }
}

class OnlineMenu {
  startPit_() {
    var result = CTerm.startPit()
    if (result is Error && Conn.connected) {
      Screen.checked_(Screen.modalRun(Fn.new {
        Alert.runStandalone(App.new(), "The PIT! Terminal", result.toString)
      }))
    }
  }

  static audioChannels_() {
    Screen.checked_(Screen.modalRun(Fn.new {
      while (true) {
        var channels = CTerm.audioChannels
        var tracks = CTerm.ambientPlaylist
        var labels = []
        var actions = []
        for (channel in channels) {
          var label = "Flush %(channel)"
          if (channel == 0) label = label + "  Music"
          if (channel == 1) label = label + "  Effects"
          if (channel == 16) label = label + "  Ambient playlist"
          labels.add(label)
          actions.add(Fn.new { CTerm.flushAudio(channel) })
        }
        if (tracks.count > 0) {
          if (!channels.contains(16)) {
            labels.add("Clear 16  Inactive ambient playlist")
            actions.add(Fn.new { CTerm.flushAudio(16) })
          }
          if (tracks.any {|t| t[1] }) {
            labels.add("Skip ambient track")
            actions.add(Fn.new { CTerm.skipAmbient() })
            labels.add("Remove current ambient track")
            actions.add(Fn.new { CTerm.removeAmbient(null) })
          }
          labels.add("Remove ambient track by name...")
          actions.add(Fn.new {
            var names = tracks.map {|t| (t[1] ? "* " : "  ") + t[0] }.toList
            var choice = ListPicker.pick("Remove Ambient Track",
                "# Remove Ambient Track\n\nSelect a track to remove. The current track is marked with *.", names)
            if (choice >= 0) CTerm.removeAmbient(tracks[choice][0])
          })
        }
        labels.add(channels.isEmpty ? "No active channels - Refresh" : "Refresh")
        var picked = ListPicker.pick("Audio Channels",
            "# Audio Channels\n\nFlush stops playback and clears the channel. New sounds can play immediately.",
            labels)
        if (picked < 0) break
        if (picked < actions.count) actions[picked].call()
      }
    }))
  }

  directory_(upload) {
    Screen.checked_(Screen.modalRun(Fn.new {
      while (Host.pickTransferDirectory_(upload) == false) {
        var reason = "Choose an existing directory."
        if (!upload) reason = reason + "\nYour home directory cannot be used."
        Alert.runStandalone(App.new(), "Transfer Directory", reason)
      }
    }))
  }

  saveTurbo_(load) {
    var file = Host.pickSavePath(null, "*.prg", FilePickerOptions.none)
    if (file == null) return
    var result = file.open()
    if (!(result is Error)) {
      var address = load[0]
      result = file.writeBytes(String.fromByte(address & 255) + String.fromByte(address >> 8) + load[1])
      var closed = file.close()
      if (!(result is Error)) result = closed
    }
    if (result is Error) {
      Screen.checked_(Screen.modalRun(Fn.new {
        Alert.runStandalone(App.new(), "Save last load as PRG", result.toString)
      }))
    }
  }

  command_(label, key, action) { [label, "%(Host.altKeyShort)+%(key)", action] }

  transfers_(type) {
    var rows = []
    if (!Host.safeMode && type != ConnType.mqtt) {
      rows.add(command_("Upload", "U", Fn.new { TransferFlow.upload() }))
      rows.add(command_("Download", "D", Fn.new { TransferFlow.download() }))
      rows.add(["Upload Directory...", "", Fn.new { directory_(true) }])
      rows.add(["Download Directory...", "", Fn.new { directory_(false) }])
    }
    if (SftpApp.available) {
      rows.add(command_("SFTP Browser", "S", Fn.new { SftpApp.openBrowser() }))
      rows.add(command_("SFTP Queue", "Q", Fn.new { SftpApp.openQueue() }))
    }
    if (CTerm.graphicsMode == GraphicsMode.turbo56k) {
      var load = CTerm.turboLoad
      if (load != null) {
        rows.add(["Save last load as PRG", "%(load[1].bytes.count) B", Fn.new { saveTurbo_(load) }])
      }
    }
    return rows
  }

  logLevel_(title, level, apply) {
    var help = "Choose how much detail this source adds to the session log. " +
        "Debug records the most detail. Changes affect only new messages on this connection."
    return [title, "", OnlineSetting.new(Host.logLevelNames, level, help, apply)]
  }

  outputRate_() {
    var speed = CTerm.throttleSpeed
    var rates = Host.outputRates
    var names = Host.outputRateNames
    names[-1] = "Unlimited"
    if (!rates.contains(speed)) {
      rates.add(speed)
      names.add(speed.toString)
    }
    var help = "Limit the display rate in bits per second. %(Host.altKeyShort)+Up and %(Host.altKeyShort)+Down step through rates."
    return OnlineSetting.new(names, rates.indexOf(speed), help,
        Fn.new {|index| CTerm.throttleSpeed = rates[index] })
  }

  terminal_(type, textTerminal) {
    var states = ["Off", "On"]
    var modes = ["Off", "OOTerm", "OOTerm1", "OOTerm2"]
    var rows = [
      command_("Font Setup", "F", Fn.new { FontApp.run() }),
      ["Doorway Mode", "", OnlineCycle.new(states, CTerm.doorwayMode ? 1 : 0,
          Fn.new {|mode| CTerm.doorwayMode = mode == 1 })],
      ["Operation Overkill ][", "", OnlineCycle.new(modes, CTerm.ooiiMode,
          Fn.new {|mode| CTerm.ooiiMode = mode })],
      command_("Remote Mouse", "O", OnlineCycle.new(states, CTerm.mouseDisabled ? 0 : 1,
          Fn.new {|mode| CTerm.mouseDisabled = mode == 0 })),
    ]
    if (type != ConnType.serial && type != ConnType.serialNoRts) {
      rows.insert(1, ["Output Rate", "", outputRate_()])
    }
    if (!textTerminal && CTerm.emulation == Emulation.ansiBbs) {
      if (CTerm.pitActive_) {
        rows.add(["Stop The PIT! Terminal", "Ctrl+Esc", Fn.new { CTerm.stopPit_() }])
      } else {
        rows.add(["Start The PIT! Terminal", "", Fn.new { startPit_() }])
      }
    }
    if (CTerm.emulation == Emulation.atariVt52) {
      rows.add(["Thieves' Guild", "", OnlineCycle.new(states, CTerm.thievesGuild ? 1 : 0,
          Fn.new {|mode| _guildEnabled = mode == 1 })])
    }
    return rows
  }

  entries_() {
    var type = Session.current.profile.connType
    var textTerminal = Screen.checked_(Host.textTerminal)
    var rows = [command_("Scrollback", "B", Fn.new { ScrollbackView.run() })]
    if (Emoji.canSend) rows.add(command_("Insert Emoji...", "P", Fn.new { EmojiFlow.run() }))
    rows.add(["Paste", "Shift+Ins", Fn.new {
      if (!CTerm.keyboardLocked) Conn.paste()
    }])
    var login = command_("Send Login", "L", Fn.new { Connected.sendLogin() })
    if (type == ConnType.mbbsGhost || type == ConnType.mqtt) {
      rows.add(login)
    } else {
      rows.add(["Login & Passwords", ">", [
        login,
        command_("Send Password", "K", Fn.new { Connected.sendPassword() }),
        ["Generate Password", "", Fn.new { Connected.manager(true) }],
        ["Password Manager", "", Fn.new { Connected.manager(false) }],
      ]])
    }
    var transfers = transfers_(type)
    if (!transfers.isEmpty) rows.add(["File Transfers", ">", transfers])
    rows.add(["Terminal", ">", terminal_(type, textTerminal)])
    rows.add(["Audio", ">", [
      command_("ANSI Music Control", "M", Fn.new { MusicMenu.run() }),
      ["Start Musicomm (any key stops)", "", Fn.new { Screen.checked_(CTerm.startMusicomm()) }],
      ["Audio Channels", "", Fn.new { OnlineMenu.audioChannels_() }],
    ]])
    rows.add(["Logs & Capture", ">", [
      command_("View Combined Session Log", "V", Fn.new { SessionLogView.run() }),
      logLevel_("Transfer Log Level", Host.logLevel, Fn.new {|level| Host.logLevel = level }),
      logLevel_("Protocol Log Level", Host.protocolLogLevel, Fn.new {|level| Host.protocolLogLevel = level }),
      logLevel_("CTerm Log Level", Host.ctermLogLevel, Fn.new {|level| Host.ctermLogLevel = level }),
      command_("Capture Control", "C", Fn.new { CaptureMenu.run() }),
    ]])
    rows.add(["Wren Console", textTerminal ? "" : "Ctrl+`", Fn.new { WrenConsole.run() }])
    rows.add(command_("Edit Directory", "E", Fn.new { Host.editBBSList() }))
    rows.add(command_("Connections", "J", Fn.new { Host.showConnections() }))
    var hangup = Screen.checked_(Host.localControlKeys) ? "Ctrl+Q" : "%(Host.altKeyShort)+H"
    rows.add(["Disconnect", hangup, Fn.new { Conn.endSession(false) }])
    rows.add(command_("Exit", "X", Fn.new { Conn.endSession(true) }))
    return rows
  }

  // Align the right edge, allowing long labels without a shortcut to
  // use the full row. A 40-column screen has 32 cells inside the picker.
  static labels_(rows) {
    var width = 0
    var hints = []
    for (row in rows) {
      var hint = row[1]
      if (row[2] is OnlineSetting) {
        hint = row[2].toString + (hint == "" ? "" : "  " + hint)
      }
      hints.add(hint)
      var cells = hint.count
      if (row[2] is OnlineCycle) cells = cells + row[2].width - row[2].toString.count
      width = width.max(row[0].count + (cells == 0 ? 0 : cells + 2))
    }
    var labels = []
    for (i in 0...rows.count) {
      var label = rows[i][0]
      while (label.count + hints[i].count < width) label = label + " "
      labels.add(label + hints[i])
    }
    return labels
  }

  construct new() {
    _app = App.new()
    _app.bind(Key.escape, Fn.new {|key| back_() })
  }

  back_() {
    if (_app.modalTop == _app.root) {
      _app.quit()
    } else {
      _app.popModal()
    }
  }

  help_(title, rows) {
    var help = "# %(title)\n\n"
    if (rows is OnlineSetting) return help + rows.help
    if (title == "Logs & Capture") {
      return help + SessionLogView.description +
          "\n\nEach level controls how much detail its source adds to the log. " +
          "Changes affect only new messages on this connection." +
          "\n\nUse Capture Control to save terminal output to a file."
    }
    help = help + "Enter selects an item. Right Arrow opens a submenu. Esc goes back."
    if (title == "File Transfers") {
      help = help + "\n\nDirectory changes apply to this connection only."
      if (CTerm.graphicsMode == GraphicsMode.turbo56k && CTerm.turboLoad != null) {
        help = help + "\n\nLast load address: %(CTerm.turboLoad[0])"
      }
    }
    if (title == "Terminal") help = help + "\n\nPress Enter repeatedly to cycle a mode. The row shows the current value."
    return help
  }

  show_(title, rows, depth) {
    var pane = Pane.new()
    if (!(rows is OnlineSetting)) pane.menuDepth_ = depth
    pane.title = title
    pane.helpText = help_(title, rows)
    pane.focused = true
    pane.shadow = true
    pane.onClose = Fn.new { back_() }
    var list = rows is OnlineSetting ? ListView.new() : OnlineMenuList.new(rows)
    pane.add(list)
    if (rows is OnlineSetting) {
      list.items = rows.names
      list.selected = rows.selected
      list.onSelect = Fn.new {|i, item|
        rows.select(i)
        _app.popModal()
      }
    } else {
      list.items = OnlineMenu.labels_(rows)
      list.onSelect = Fn.new {|i, item|
        var row = rows[i]
        if (row[2] is Fn) {
          _action = row[2]
          _app.quit()
        } else {
          if (row[2] is OnlineCycle) {
            row[2].advance()
          } else {
            show_(row[0], row[2], depth + 1)
          }
          if (row[2] is OnlineSetting) {
            list.items = OnlineMenu.labels_(rows)
            pane.fitContentToScreen()
          }
        }
      }
    }
    pane.fitContentToScreen()
    if (depth == 0) {
      _app.root.add(pane)
      _app.run()
    } else {
      // App paints the parent in its inactive theme and routes input
      // only to the child until it closes.
      _app.modal(pane)
    }
  }

  run_() {
    Screen.checked_(Screen.modalRun(Fn.new {
      show_("SyncTERM Online Menu", entries_(), 0)
    }))
    // Disabling Thieves' Guild can restore the BBS text screen. Do this
    // after the menu restores its snapshot of the door graphics.
    if (_guildEnabled != null && _guildEnabled != CTerm.thievesGuild) {
      Screen.checked_(CTerm.setThievesGuild(_guildEnabled))
    }
    if (_action != null) _action.call()
  }

  static run() { Fiber.new { OnlineMenu.new().run_() }.call() }
}

Hook.onCommand_(122) {|key|
  OnlineMenu.run()
  return true
}
if (Screen.checked_(Host.textTerminal)) {
  Hook.onKey(115, Mod.control) {|key|
    OnlineMenu.run()
    return true
  }
}
