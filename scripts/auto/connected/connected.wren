// Copyright (c) 2026 Stephen Hurd
// SPDX-License-Identifier: BSD-2-Clause

// Alt+L sends the credentials for the active directory entry.
import "syncterm" for Hook, Host, Screen, Key, Conn, Session, CTerm, ConnType, KeyEvent, CTermError

class Connected {
  static sendComponent_(value) {
    if (CTerm.keyboardLocked || value.count == 0) return
    var error = Conn.sendText(value).await()
    if (error != null) Fiber.abort(error)
    // Both shortcuts use the active emulation's Return key (e.g. ATASCII 0x9b).
    var result = CTerm.sendKey(KeyEvent.new(Key.enter))
    if (result is CTermError) Fiber.abort(result)
  }

  static manager(generate) {
    Screen.checked_(Screen.modalRun(Fn.new { Host.passwordManager_(generate) }))
  }

  static sendPassword() {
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

  static sendLogin() {
    var ct = Session.current.profile.connType
    var sendUser = ct != ConnType.rlogin &&
                   ct != ConnType.rloginReversed &&
                   ct != ConnType.ssh &&
                   ct != ConnType.sshNoAuth
    var sendPass = ct != ConnType.rlogin &&
                   ct != ConnType.rloginReversed &&
                   ct != ConnType.ssh

    if (sendUser) sendComponent_(Session.current.profile.user)
    if (sendPass) sendComponent_(Session.current.profile.password)
    sendComponent_(Session.current.profile.syspass)
  }
}

Hook.onCommand_(107) {|key|
  Fiber.new { Connected.sendPassword() }.call()
  return true
}

Hook.onCommand_(108) { |key|
  Fiber.new { Connected.sendLogin() }.call()
  return true
}
