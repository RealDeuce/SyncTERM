// Copyright (c) 2026 Stephen Hurd
// SPDX-License-Identifier: BSD-2-Clause

import "syncterm" for Conn, Screen, Input, Key, KeyEvent
import "ui_app" for App
import "ui_help" for Help

class SessionLogView {
  static description {
    return "The session log combines diagnostic messages from file transfers, " +
        "connection protocols and the CTerm terminal emulator. " +
        "You can view it without a log file."
  }

  static body_(text) {
    if (text == null || text == "") return "No session log messages yet.\n\n" + description
    // Each record is a separate wrapped line; log text is never markup.
    var lines = text.split("\n")
    if (lines[-1] == "") lines.removeAt(-1)
    return lines.map {|line|
      var escaped = line.replace("\\", "\\\\").replace("*", "\\*").replace("`", "\\`")
      return "- " + escaped
    }.join("\n")
  }

  static run() {
    Fiber.new {
      var text = Conn.sessionLog
      Screen.checked_(Screen.modalRun(Fn.new {
        var app = App.new()
        var pane = Help.new("Combined Session Log", body_(text))
        pane.bounds = Help.centeredBounds_()
        pane.handle(KeyEvent.new(Key.end))
        pane.onDismiss = Fn.new {|value| app.quit() }
        app.onLayout = Fn.new {|w, h| pane.bounds = Help.centeredBounds_() }
        app.pushModal(pane)
        app.run()
      }))
    }.call()
  }
}
