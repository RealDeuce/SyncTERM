// Start GTERM before the door's first version query when its stock banner is visible.
import "syncterm" for Hook, Session, Timer

var pending = false
var allowProbe = true
var launch = Fn.new {
  if (pending) return
  pending = true
  // LoD probes again at its menus. Let the player stay in ANSI after exiting DOS.
  allowProbe = false
  Timer.after(0).then {|result|
    var session = Session.current
    if (session != null) {
      var baud = session.profile.bpsRate
      if (baud < 50 || baud > 115200) baud = 9600
      var status = session.runDos("S:\\LOD\\GTERM.EXE", "COM 1 BAUD %(baud)")
      if (status < 0) System.print("GTERM could not start (error %(status)).")
    }
    pending = false
  }
}

var welcome = "Welcome to Land Of Devastation. (C) 1991 Scott Baker. Version 5.11."
// The streaming regex uses dots for punctuation. Check the complete literal as well.
Hook.onMatchClean(welcome.replace("(", ".").replace(")", ".")) {|m|
  if (m[0] == welcome) launch.call()
}

var probe = "\\GE\x08".bytes
var offset = 0
Hook.onWire {|byte|
  if (!allowProbe) return false
  if (byte == probe[offset]) {
    offset = offset + 1
  } else {
    offset = (byte == probe[0]) ? 1 : 0
  }
  if (offset == probe.count) {
    offset = 0
    launch.call()
  }
  return false
}
