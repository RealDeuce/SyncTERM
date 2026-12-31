// Copyright (c) 2026 Stephen Hurd
// SPDX-License-Identifier: BSD-2-Clause

import "syncterm" for Conn, ConnType, Session, CTerm, Emulation, Error, FilePickerOptions, GraphicsMode, Hook, Host, Key, KeyEvent, Screen, Emoji, Mod
import "ui_app" for App
import "ui_help" for Help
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
import "log_help" for LogHelp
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

  // Both pickers and inline cycles rebuild the parent after selection.
  width { _names.reduce(0) {|w, name| w.max(name.count) } }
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
            "# Audio Channels\n\nFlush stops playback and clears queued sounds on one channel. " +
            "Use 0 for music left playing by a door, 1 for sound effects or 16 for the entire ambient playlist. " +
            "The BBS can play new sounds immediately.\n\n" +
            "Skip advances to the next ambient track. Remove drops one track from the playlist. " +
            "Refresh checks which channels are still playing.",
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

  // Rows carry the label, shortcut, action or setting, and its F1 description.
  command_(label, key, description, action) {
    return [label, "%(Host.altKeyShort)+%(key)", action, description]
  }

  transfers_(type) {
    var rows = []
    if (!Host.safeMode && type != ConnType.mqtt) {
      rows.add(command_("Upload", "U",
          "Send local files when the BBS is ready to receive them. Match its transfer protocol.",
          Fn.new { TransferFlow.upload() }))
      rows.add(command_("Download", "D",
          "Receive files from the BBS. Use this if the transfer does not start automatically.",
          Fn.new { TransferFlow.download() }))
      rows.add(["Upload Directory...", "", Fn.new { directory_(true) },
          "Choose where to browse for uploads until you disconnect."])
      rows.add(["Download Directory...", "", Fn.new { directory_(false) },
          "Choose an existing folder for downloads until you disconnect. Your home directory is excluded."])
    }
    if (SftpApp.available) {
      rows.add(command_("SFTP Browser", "S",
          "Browse the SSH server's files. Select a file to queue a download or use F4 to upload.",
          Fn.new { SftpApp.openBrowser() }))
      rows.add(command_("SFTP Queue", "Q",
          "Check progress, review failures or cancel a queued or active transfer with Delete.",
          Fn.new { SftpApp.openQueue() }))
    }
    if (CTerm.graphicsMode == GraphicsMode.turbo56k) {
      var load = CTerm.turboLoad
      if (load != null) {
        rows.add(["Save last load as PRG", "%(load[1].bytes.count) B", Fn.new { saveTurbo_(load) },
            "Save the last Turbo56K program with its load address (%(load[0])) in a Commodore PRG file."])
      }
    }
    return rows
  }

  logLevel_(title, level, description, apply) {
    var help = description + "\n\n" + LogHelp.live + "\n\n" + LogHelp.levels
    return [title, "", OnlineSetting.new(Host.logLevelNames, level, help, apply), description]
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
    var help = "Slow down incoming text to watch ANSI animations at their intended speed. " +
        "The rate simulates bits per second. Unlimited removes the delay.\n\n" +
        "%(Host.altKeyShort)+Up and %(Host.altKeyShort)+Down step through rates."
    return OnlineSetting.new(names, rates.indexOf(speed), help,
        Fn.new {|index| CTerm.throttleSpeed = rates[index] })
  }

  terminal_(type, textTerminal) {
    var states = ["Off", "On"]
    var modes = ["Off", "OOTerm", "OOTerm1", "OOTerm2"]
    var rows = [
      command_("Font Setup", "F",
          "Change the font for new terminal output or load a 256-character font from a file.",
          Fn.new { FontApp.run() }),
      ["Doorway Mode", "", OnlineCycle.new(states, CTerm.doorwayMode ? 1 : 0,
          Fn.new {|mode| CTerm.doorwayMode = mode == 1 }),
          "Send key scan codes to DOS doors that expect a PC keyboard. Turn it off if special keys act strangely after leaving a door."],
      ["Operation Overkill ][", "", OnlineCycle.new(modes, CTerm.ooiiMode,
          Fn.new {|mode| CTerm.ooiiMode = mode }),
          "Show local artwork and play sounds for this game. Match the door's OOTerm, OOTerm1 or OOTerm2 mode. Off restores normal text handling."],
      command_("Remote Mouse", "O",
          "Let the BBS receive mouse events when it requests them. Turn this off to select text locally.",
          OnlineCycle.new(states, CTerm.mouseDisabled ? 0 : 1,
              Fn.new {|mode| CTerm.mouseDisabled = mode == 0 })),
    ]
    if (type != ConnType.serial && type != ConnType.serialNoRts) {
      rows.insert(1, ["Output Rate", "", outputRate_(),
          "Slow down text for ANSI animations. Unlimited displays it as it arrives."])
    }
    var choices = CTerm.graphicsChoices_
    if (choices.count > 1) {
      var names = ["Off", "RIP v1", "RIP v3", "SkyPix 1.3", "SkyPix 3.1", "IGS 2.21", "BIG 1.03", "DDO F/X 2.0"]
      var help = "Choose a compatible graphics mode for this connection. Changes take effect when the Online Menu closes. " +
          "To switch modes, choose Off, close the menu and reopen it to select another mode."
      var setting = OnlineSetting.new(choices.map {|id| names[id] }.toList, choices.indexOf(CTerm.graphicsMode),
          help, Fn.new {|index| _graphicsMode = choices[index] })
      rows.add(["Graphics Mode", "", setting, help])
    }
    if (!textTerminal && CTerm.emulation == Emulation.ansiBbs) {
      if (CTerm.pitActive_) {
        rows.add(["Stop The PIT! Terminal", "Ctrl+Esc", Fn.new { CTerm.stopPit_() },
            "Return to text on the same connection, even if the door has stopped responding."])
      } else {
        rows.add(["Start The PIT! Terminal", "", Fn.new { startPit_() },
            "Start the graphical game terminal if you missed the invitation and the door is still waiting."])
      }
    }
    if (CTerm.emulation == Emulation.atariVt52) {
      rows.add(["Thieves' Guild", "", OnlineCycle.new(states, CTerm.thievesGuild ? 1 : 0,
          Fn.new {|mode| _guildEnabled = mode == 1 }),
          "Enable local Atari artwork, menus and sound before entering this door. Changes take effect when the Online Menu closes."])
    }
    return rows
  }

  entries_() {
    var type = Session.current.profile.connType
    var textTerminal = Screen.checked_(Host.textTerminal)
    var rows = [command_("Scrollback", "B",
        "Review earlier terminal output and copy text that has scrolled off the screen.",
        Fn.new { ScrollbackView.run() })]
    if (Emoji.canSend) rows.add(command_("Insert Emoji...", "P",
        "Pick an emoji to send to the BBS. F2 shows available variants.", Fn.new { EmojiFlow.run() }))
    rows.add(["Paste", "Shift+Ins", Fn.new {
      if (!CTerm.keyboardLocked) Conn.paste()
    }, "Send clipboard text to the BBS as keyboard input."])
    var loginHelp = "Send the saved username, password and system password in order, skipping blank fields."
    var protocolLogin = [ConnType.ssh, ConnType.rlogin, ConnType.rloginReversed].contains(type)
    if (protocolLogin) {
      loginHelp = "Send just the system password and Return if set. The connection protocol already handled the login."
    } else if (type == ConnType.sshNoAuth) {
      loginHelp = "Send the saved BBS username and BBS password once per connection, skipping blank fields."
    } else if (type == ConnType.mbbsGhost) {
      loginHelp = "Send the saved username, GHost program and system password, skipping blank fields."
    }
    if (!protocolLogin) {
      loginHelp = loginHelp + " SyncTERM skips a displayed username and waits for the next field after each Return. Type to cancel."
      if (type != ConnType.sshNoAuth) loginHelp = loginHelp + " Later uses send only the system password, if set."
    }
    var login = command_("Send Login", "L", loginHelp, Fn.new { Connected.sendLogin() })
    if (type == ConnType.mbbsGhost || type == ConnType.mqtt) {
      rows.add(login)
    } else {
      rows.add(["Login & Passwords", ">", [
        login,
        command_("Send Password", "K",
            "Send just the password and Return once. If the password is blank, open the generator.",
            Fn.new { Connected.sendPassword() }),
        ["Generate Password", "", Fn.new { Connected.manager(true) },
            "Create or replace the saved password. Saving sends nothing. Use Send Password at each BBS prompt."],
        ["Password Manager", "", Fn.new { Connected.manager(false) },
            "Edit saved passwords or link this entry to a credential in the system store."],
      ], "Send saved login details to the BBS or manage passwords for this entry."])
    }
    var transfers = transfers_(type)
    if (!transfers.isEmpty) rows.add(["File Transfers", ">", transfers,
        "Send files to the remote system or save incoming files locally."])
    rows.add(["Terminal", ">", terminal_(type, textTerminal),
        "Adjust how SyncTERM displays output, sends keys and handles mouse input and game doors."])
    rows.add(["Audio", ">", [
      command_("ANSI Music Control", "M",
          "Choose which escape sequences play music. If an editor stops deleting lines, switch away from All ANSI Music.",
          Fn.new { MusicMenu.run() }),
      ["Start Musicomm (any key stops)", "", Fn.new { Screen.checked_(CTerm.startMusicomm()) },
          "Listen for live notes from a Musicomm sender. This replaces channel 0 music and takes over incoming data until playback ends or you press a key."],
      ["Audio Channels", "", Fn.new { OnlineMenu.audioChannels_() },
          "Stop lingering music or effects, or skip and remove tracks from the ambient playlist."],
    ], "Control music playback, stop sounds left by a door or manage ambient tracks."])
    rows.add(["Logs & Capture", ">", [
      command_("View Combined Session Log", "V",
          LogHelp.description + " Reopen the viewer to see new messages.", Fn.new { SessionLogView.run() }),
      logLevel_("Transfer Log Level", Host.logLevel, LogHelp.transfer, Fn.new {|level| Host.logLevel = level }),
      logLevel_("Protocol Log Level", Host.protocolLogLevel, LogHelp.protocol, Fn.new {|level| Host.protocolLogLevel = level }),
      logLevel_("CTerm Log Level", Host.ctermLogLevel, LogHelp.cterm, Fn.new {|level| Host.ctermLogLevel = level }),
      command_("Capture Control", "C",
          "Record terminal output to a file or save a snapshot of the current screen.",
          Fn.new { CaptureMenu.run() }),
    ], "Read diagnostic messages, adjust their detail or save terminal output to a file."])
    rows.add(["Wren Console", textTerminal ? "" : "Ctrl+`", Fn.new { WrenConsole.run() },
        "Inspect script output and errors or run Wren code in this session."])
    rows.add(command_("Edit Directory", "E",
        "Edit saved dialing entries and settings while staying connected.", Fn.new { Host.editBBSList() }))
    rows.add(command_("Connections", "J",
        "Switch to another session or dial a new connection without hanging up this one.", Fn.new { Host.showConnections() }))
    var hangup = Screen.checked_(Host.localControlKeys) ? "Ctrl+Q" : "%(Host.altKeyShort)+H"
    rows.add(["Disconnect", hangup, Fn.new { Conn.endSession(false) },
        "Hang up this connection immediately and keep SyncTERM open."])
    rows.add(command_("Exit", "X", "Disconnect and quit SyncTERM without a second prompt.",
        Fn.new { Conn.endSession(true) }))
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
      if (row[2] is OnlineSetting) cells = cells + row[2].width - row[2].toString.count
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

  help_(title, rows, selected) {
    var help = "# %(title)\n\n"
    if (rows is OnlineSetting) return help + rows.help
    // Put the highlighted command on the first page even on a narrow screen.
    var items = rows.map {|row| Help.option_(row[0], row[3]) }.toList
    if (selected != null && selected > 0) items.insert(0, items.removeAt(selected))
    help = help + items.join()
    if (title == "Logs & Capture") help = help + LogHelp.live + "\n\n" + LogHelp.levels + "\n\n"
    if (title == "Terminal") help = help + "Press Enter repeatedly to cycle a mode. The row shows the current value.\n\n"
    return help + "Enter selects an item. Right Arrow opens a submenu. Left Arrow returns to the parent menu. Esc goes back."
  }

  show_(title, rows, depth) {
    var pane = Pane.new()
    if (!(rows is OnlineSetting)) pane.menuDepth_ = depth
    pane.title = title
    pane.focused = true
    pane.shadow = true
    pane.onClose = Fn.new { back_() }
    var list = rows is OnlineSetting ? ListView.new() : OnlineMenuList.new(rows)
    pane.add(list)
    if (rows is OnlineSetting) {
      pane.helpText = help_(title, rows, null)
      list.items = rows.names
      list.selected = rows.selected
      list.onSelect = Fn.new {|i, item|
        rows.select(i)
        _app.popModal()
      }
    } else {
      list.onChange = Fn.new {|i, item| pane.helpText = help_(title, rows, i) }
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
    // Both settings can replace the displayed page. Restore the menu's
    // snapshot before applying either change.
    if (_graphicsMode != null && _graphicsMode != CTerm.graphicsMode) {
      var result = CTerm.setGraphicsMode_(_graphicsMode)
      if (result is Error && Conn.connected) {
        Screen.checked_(Screen.modalRun(Fn.new {
          Alert.runStandalone(App.new(), "Graphics Mode", result.toString)
        }))
      }
    }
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
