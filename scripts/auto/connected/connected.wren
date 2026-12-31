// Copyright (c) 2026 Stephen Hurd
// SPDX-License-Identifier: BSD-2-Clause

// Alt+L sends the credentials for the active directory entry.
import "syncterm" for Hook, Host, Screen, Key, Conn, Session, CTerm, ConnType, KeyEvent, PhysicalKeyEvent, CTermError, Text, Timer, Cleanup_

// Server prompts have no standard wording. Inspect the rendered input
// position so colour codes and cursor positioning work like plain text.
class LoginField {
  construct new() {
    _x = CTerm.x
    _y = CTerm.y
    var left = CTerm.originX
    var row = CTerm.originY + _y - 1
    var top = _y > 1 ? row - 1 : row
    var cells = Screen.checked_(Screen.readRect(left, top, left + CTerm.width - 1, row))
    _line = cells.rows[row - top].take(_x - 1).map {|cell| cell.ch }.join()
    _above = _y > 1 ? cells.rows[0].map {|cell| cell.ch }.join().trimEnd() : ""
  }

  static endsWithName_(line, name) {
    var text = Text.caselessKey(line)
    if (!text.endsWith(name)) return false
    var start = text.bytes.count - name.bytes.count
    return start == 0 || " :>=?-|]".contains(text[start - 1])
  }

  filled(name) { LoginField.endsWithName_(_line.trimEnd(), name) }
  above(name) { LoginField.endsWithName_(_above, name) }

  x { _x }
  y { _y }
  line { _line }

  follows(old, sent) {
    // A bare CR/LF, a repaint, and the echo of our own input (possibly
    // partial or masked) are not evidence of another input field.
    if (_x == 1) return _y != old.y && _y != old.y + 1
    if (_y != old.y) return true
    if (_line == old.line) return _x != old.x
    if (!_line.startsWith(old.line)) return true
    var suffix = _line[old.line.bytes.count..-1]
    return !suffix.trim("*").isEmpty && !Text.caselessStartsWith(sent, suffix)
  }
}

class Connected {
  static sendComponent_(value) {
    if (CTerm.keyboardLocked || value.count == 0) return false
    var error = Conn.sendText(value).await()
    if (error != null) Fiber.abort(error)
    // Both shortcuts use the active emulation's Return key (e.g. ATASCII 0x9b).
    var result = CTerm.sendKey(KeyEvent.new(Key.enter))
    if (result is CTermError) Fiber.abort(result)
    return result
  }

  static manager(generate) {
    Screen.checked_(Screen.modalRun(Fn.new { Host.passwordManager_(generate) }))
  }

  static sendPassword() {
    cancelLogin_()
    if (CTerm.keyboardLocked) return
    var p = Session.current.profile
    if (p.connType == ConnType.mbbsGhost || p.connType == ConnType.mqtt) return
    var password = p.connType == ConnType.sshNoAuth ? p.syspass : p.password
    if (password.count == 0) {
      manager(true)
    } else {
      sendComponent_(password)
    }
  }

  // SSH without authentication stores the BBS name and password in
  // the second and third fields. SSH and RLogin already sent credentials.
  static loginValues_(p) {
    var ct = p.connType
    if (ct == ConnType.sshNoAuth) return [p.password, p.syspass, ""]
    if ([ConnType.ssh, ConnType.rlogin, ConnType.rloginReversed].contains(ct)) {
      return ["", "", p.syspass]
    }
    return [p.user, p.password, p.syspass]
  }

  static cancelLogin_() { __login = null }

  static sendLogin() {
    if (__login != null || CTerm.keyboardLocked || CTerm.suspended || !Conn.connected) return
    var values = loginValues_(Session.current.profile)
    if (__loginAttempted) {
      sendComponent_(values[2])
      return
    }
    if (values.all {|v| v.isEmpty }) return
    var input = Hook.onWire {|byte| false }
    if (input == null) return
    // Only observe input while a login is pending. Manual typing takes
    // over without swallowing the key or interfering with terminal output.
    var typing = Hook.onKey {|key|
      if (__login == input) cancelLogin_()
      return false
    }
    if (typing == null) {
      input.remove()
      return
    }
    // Each connection owns a fresh VM. Once an attempt starts, even
    // cancellation or timeout must not replay the name and password.
    __loginAttempted = true
    __login = input
    Cleanup_.run(Fn.new { login_(values, input) }, Fn.new {
      typing.remove()
      input.remove()
      if (__login == input) cancelLogin_()
    })
  }

  static waitField_(input, old, sent) {
    var count = input.callCount
    var fresh = old == null
    var deadline = Timer.now + 10
    while (true) {
      // Only the first field can already be on screen. For later fields
      // require new remote bytes and a quiet interval, even with local echo.
      Timer.after(200).await()
      if (__login != input || Timer.now >= deadline || !Conn.connected ||
          CTerm.keyboardLocked || CTerm.suspended) return null
      if (count != input.callCount) {
        count = input.callCount
        fresh = true
        continue
      }
      if (!fresh) continue
      var field = LoginField.new()
      if (old == null || field.follows(old, sent)) return field
      fresh = false
    }
  }

  static login_(values, input) {
    var field = waitField_(input, null, "")
    if (field == null) return
    if (!values[0].isEmpty) {
      var name = Text.caselessKey(values[0])
      // The server may have printed the name before Alt+L or may still
      // be on that line. In the latter case wait for the next field.
      var filled = field.filled(name)
      if (filled || field.above(name)) {
        if (filled || field.x == 1) {
          field = waitField_(input, field, values[0])
          if (field == null) return
        }
        values[0] = ""
      }
    }
    var pending = values.where {|v| !v.isEmpty }.toList
    for (i in 0...pending.count) {
      if (!sendComponent_(pending[i])) return
      if (i + 1 == pending.count) return
      field = waitField_(input, field, pending[i])
      if (field == null) return
    }
  }
}

Hook.onCommand_(107) {|key|
  Fiber.new { Connected.sendPassword() }.call()
  return true
}

Hook.onCommand_(108) { |key|
  if (key is PhysicalKeyEvent && key.repeat) return true
  Fiber.new { Connected.sendLogin() }.call()
  return true
}
