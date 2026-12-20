// Copyright (c) 2026 Stephen Hurd
// SPDX-License-Identifier: BSD-2-Clause

import "syncterm" for Conn, ConnType, Session, CTerm, Emulation, Error, FilePickerOptions, GraphicsMode, Hook, Host, Input, Key, Screen, Emoji, Mod
import "ui_app" for App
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
import "emoji_pick" for EmojiFlow

class OnlineMenu {
  static startPit_() {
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

  static logLevel_() {
    var picked = -1
    Screen.checked_(Screen.modalRun(Fn.new {
      picked = ListPicker.pickWithSelection("Log Level",
          "# Log Level\n\nSelect the transfer diagnostic threshold for this connection.",
          Host.logLevelNames, Host.logLevel)
    }))
    if (picked >= 0) Host.logLevel = picked
  }

  static outputRate_() {
    var rates = Host.outputRates
    var names = Host.outputRateNames
    var picked = -1
    Screen.checked_(Screen.modalRun(Fn.new {
      picked = ListPicker.pick("Output Rate",
          "# Output Rate\n\nLimit the remote display rate, or use Current for no limit.",
          names)
    }))
    if (picked >= 0) CTerm.throttleSpeed = rates[picked]
  }

  static saveTurbo_(load) {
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

  static entries_() {
    var entries = [
      ["Scrollback", Fn.new { ScrollbackView.run() }],
      ["Disconnect", Fn.new { Conn.endSession(false) }],
      ["Send Login", Fn.new { Connected.sendLogin() }],
      ["Upload", Fn.new { TransferFlow.upload() }],
      ["Download", Fn.new { TransferFlow.download() }],
      ["ANSI Music Control", Fn.new { MusicMenu.run() }],
      ["Start Musicomm (any key stops)", Fn.new { Screen.checked_(CTerm.startMusicomm()) }],
      ["Audio Channels", Fn.new { audioChannels_() }],
      ["Capture Control", Fn.new { CaptureMenu.run() }],
      ["Font Setup", Fn.new { FontApp.run() }],
      ["Output Rate", Fn.new { outputRate_() }],
      ["Log Level", Fn.new { logLevel_() }],
      ["View Session Log (%(Host.altKeyShort)-V)", Fn.new { SessionLogView.run() }],
      ["Toggle Doorway Mode", Fn.new {
        CTerm.doorwayMode = !CTerm.doorwayMode
      }],
      ["Toggle Operation Overkill ][ Mode", Fn.new {
        CTerm.ooiiMode = (CTerm.ooiiMode + 1) % (Host.maxOOIIMode + 1)
      }],
      ["Toggle Remote Mouse", Fn.new {
        CTerm.mouseDisabled = !CTerm.mouseDisabled
      }],
      ["Wren Console", Fn.new { WrenConsole.run() }],
      ["Edit Dialing Directory", Fn.new { Host.editBBSList() }],
      ["Exit", Fn.new { Conn.endSession(true) }],
    ]
    var type = Session.current.profile.connType
    if (type != ConnType.mbbsGhost && type != ConnType.mqtt) {
      entries.add(["Send Password (%(Host.altKeyShort)-K)", Fn.new { Connected.sendPassword() }])
      entries.add(["Generate Password", Fn.new { Connected.manager(true) }])
      entries.add(["Password Manager", Fn.new { Connected.manager(false) }])
    }
    var textTerminal = Screen.checked_(Host.textTerminal)
    if (!textTerminal && CTerm.emulation == Emulation.ansiBbs) {
      if (CTerm.pitActive_) {
        entries.insert(6, ["Stop The PIT! Terminal", Fn.new { CTerm.stopPit_() }])
      } else {
        entries.insert(6, ["Start The PIT! Terminal", Fn.new { startPit_() }])
      }
    }
    if (CTerm.graphicsMode == GraphicsMode.turbo56k) {
      var load = CTerm.turboLoad
      if (load != null) {
        entries.insert(5, ["Save last load as PRG (address %(load[0]), %(load[1].bytes.count) bytes)",
            Fn.new { saveTurbo_(load) }])
      }
    }
    if (CTerm.emulation == Emulation.atariVt52) {
      var action = CTerm.thievesGuild ? "Disable" : "Enable"
      entries.insert(6, ["%(action) Thieves' Guild", Fn.new {
        Screen.checked_(CTerm.setThievesGuild(!CTerm.thievesGuild))
      }])
    }
    if (Emoji.canSend) entries.insert(1, ["Insert Emoji...", Fn.new { EmojiFlow.run() }])
    if (textTerminal) entries.insert(1, ["Connections", Fn.new { Host.showConnections() }])
    return entries
  }

  static run() {
    Fiber.new {
      var entries = entries_()
      var picked = -1
      Screen.checked_(Screen.modalRun(Fn.new {
        picked = ListPicker.pick("SyncTERM Online Menu",
            "# Online Menu\n\nChoose a connected-session control.",
            entries.map {|entry| entry[0] }.toList)
      }))
      if (picked >= 0) entries[picked][1].call()
    }.call()
  }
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
