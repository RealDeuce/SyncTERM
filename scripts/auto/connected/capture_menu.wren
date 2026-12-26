// Copyright (c) 2026 Stephen Hurd
// SPDX-License-Identifier: BSD-2-Clause

import "syncterm" for Capture, CTerm, FileError, FilePickerOptions, Host, Input, Screen
import "ui_app" for App
import "ui_help" for Help
import "ui_picker" for ListPicker
import "ui_popup" for Alert

class CaptureMenu {
  static run() {
    Fiber.new {
      var picked = -1
      var active = Capture.active
      var paused = Capture.paused
      var options
      var help = "# Capture Control\n\n"
      if (active) {
        help = help + (paused ? "Resume Capture continues writing to the same file." : "Pause Capture leaves the file open but skips incoming output until you resume.") +
            "\n\nStop Capture closes the file. You can then start a new recording or save a screen snapshot."
        options = [paused ? "Resume Capture" : "Pause Capture", "Stop Capture"]
      } else {
        options = ["Capture Plain Text", "Capture with ANSI",
            "Save Screen Binary", "Save Screen Binary with SAUCE"]
        help = help + Help.option_(options[0], "Record decoded text in UTF-8 for reading in an editor.") +
            Help.option_(options[1], "Keep the original bytes, including colour and cursor commands, for replay.") +
            Help.option_(options[2], "Save the current screen as BinaryText with character and colour data. The status bar is excluded.") +
            Help.option_(options[3], "Add BBS metadata to the snapshot for art viewers.") +
            "Return here to pause or stop a recording."
      }
      Screen.checked_(Screen.modalRun(Fn.new {
        picked = ListPicker.pick("Capture Control", help, options)
      }))
      if (picked < 0) return
      if (active) {
        if (picked == 0) {
          if (paused) {
            Capture.resume()
          } else {
            Capture.pause()
          }
        } else if (picked == 1) {
          Capture.stop()
        }
        return
      }
      var mask = picked >= 2 ? "*.bin" : "*"
      var saveOptions = picked >= 2 ? FilePickerOptions.none : FilePickerOptions.allowAppend
      var file = Host.pickSavePath(null, mask, saveOptions)
      if (file == null) return
      var result = null
      if (picked >= 2) {
        result = CTerm.saveScreenshot(file, picked == 3)
      } else {
        result = Capture.start(file, picked == 1)
      }
      if (result is FileError) {
        Screen.checked_(Screen.modalRun(Fn.new {
          Alert.runStandalone(App.new(), "Capture Control", result.toString)
        }))
      }
    }.call()
  }
}
