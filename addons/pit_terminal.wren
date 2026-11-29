// The PIT! 4.17 waits for PTERM after drawing its invitation and homing the cursor.
import "syncterm" for Hook, Session, Timer

var white = "\x1b[0;1;37;44m"
var border = "\x1b[0;37;44m"
var prompt = "Please activate your \x1b[0;1;36;44mGRAPHICS TERMINAL%(white) now if you wish to use it." +
    "%(border)      \xdb\x1b[3;1H\xdb       %(white)Otherwise press the \x1b[0;1;33;44m<Space Bar>" +
    "%(white) key to continue.%(border)" + (" " * 23) + "\xdb\x1b[4;1H\xdb" + ("\xdc" * 78) + "\xdb\x1b[1;1H\x1b[1;1H"
var signature = prompt.bytes
var offset = 0
var pending = false
Hook.onWire {|byte|
  if (byte == signature[offset]) {
    offset = offset + 1
  } else {
    // A mismatch may itself be the start of the next invitation.
    offset = (byte == signature[0]) ? 1 : 0
  }
  if (offset < signature.count) return false
  offset = 0
  if (!pending) {
    pending = true
    // Wire claims become available when the input callback returns.
    Timer.after(0).then {|result|
      var session = Session.current
      if (session != null) {
        var baud = session.profile.bpsRate
        if (baud < 50 || baud > 115200) baud = 9600
        var status = session.runDos("S:\\PIT417\\PTERM.EXE", "1 %(baud)")
        if (status < 0) System.print("PTERM could not start (error %(status)).")
      }
      pending = false
    }
  }
  return false
}
