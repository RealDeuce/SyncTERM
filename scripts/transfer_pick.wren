// Copyright (c) 2026 Stephen Hurd
// SPDX-License-Identifier: BSD-2-Clause
import "syncterm" for Transfer, Host, Session, CTerm, Emulation, GraphicsMode, Screen, Input, Mod,
                       Key, KeyEvent, Timer, FilePickerOptions, Error, Cleanup_
import "ui_app" for App
import "ui_picker" for ListPicker
import "ui_popup" for Alert, LinePrompt, Confirm
import "transfer_app" for TransferApp

class TransferFlow {
  static busy { __busy ? true : false }
  static uploadRows {
    var rows = [["zmodem", "ZMODEM", false], ["zmodem", "ZMODEM Batch", true],
      ["ymodem", "YMODEM", false], ["ymodem", "YMODEM Batch", true],
      ["xmodem-1k", "XMODEM-1K", false], ["xmodem-128", "XMODEM-128", false],
      ["kermit", "Kermit", false], ["kermit", "Kermit Batch", true],
      ["bplus", "CompuServe B+", false], ["ascii", "ASCII", false], ["raw", "Raw", false]]
    if (Transfer.punterAvailable_) {
      rows.add(["punter", "Punter C1", false])
      rows.add(["multi-punter", "Multi-Punter", true])
    }
    return rows
  }
  static downloadRows {
    var rows = [["zmodem", "ZMODEM"], ["ymodem-g", "YMODEM-g"],
      ["ymodem", "YMODEM"], ["xmodem-g", "XMODEM-G"], ["xmodem-crc", "XMODEM-CRC"],
      ["xmodem-chksum", "XMODEM-CHKSUM"], ["kermit", "Kermit"], ["bplus", "CompuServe B+"]]
    if (Transfer.punterAvailable_) {
      rows.add(["punter", "Punter C1"])
      rows.add(["multi-punter", "Multi-Punter"])
    }
    if (CTerm.emulation == Emulation.prestel) rows.add(["cet", "CET Telesoftware"])
    return rows
  }
  static launch_(work) {
    if (busy || Host.safeMode) return
    __busy = true
    Fiber.new {
      var task = Fiber.new { work.call() }
      // Picker and App callbacks can yield before startup fails. Route each
      // registered resume through ordinary try, retaining the original error.
      Cleanup_.try_(task)
      var result = task.error
      if (Transfer.active) Transfer.endSession()
      Transfer.cancelAuto_()
      __busy = false
      if (result is String || result is Error) Screen.checked_(Screen.modalRun(Fn.new {
        Alert.runStandalone(App.new(), "File Transfer", result is Error ? (result.message || result.toString) : result)
      }))
    }.call()
  }
  // SFTP already has an App dispatching input. Protocol transfers open
  // their own modal only when the configured directory needs attention.
  static ensureDirectory(upload, title, app) {
    if (upload ? Host.uploadDirectoryReady_ : Host.downloadDir != null) return true
    if (Host.safeMode) return false
    var profile = Session.current.profile
    var path = upload ? profile.ulDir : profile.dlDir
    var label = upload ? "Upload" : "Download"
    var issue = path == "" ? "is blank." : "is unavailable.\n%(path)"
    var message = "%(title)\n\n%(label) Path %(issue)"
    var prompt = Fn.new {
      while (true) {
        var question = message + "\n\nChoose a directory for this connection only?"
        if (!upload) question = question + "\nYour home directory cannot be used."
        var accept = app == null ? Confirm.runStandalone(App.new(), question) : Confirm.show(app, question)
        if (!accept) return false
        if (app != null) app.releaseFocus()
        var picked = Cleanup_.runResult_(Fn.new { Host.pickTransferDirectory_(upload) }, Fn.new {
          if (app != null) app.restoreFocus()
        })
        if (picked == null) return false
        if (picked) return true
        message = "That directory cannot be used."
      }
    }
    if (app != null) return prompt.call()
    return Screen.checked_(Screen.modalRun(prompt))
  }
  static chooseKermit_(row, upload) {
    if (row[0] != "kermit") return true
    var rows = [["kermit-binary", "Binary"], ["kermit-resume", "Resume binary"],
      ["kermit-utf8", "UTF-8 text"], ["kermit-cp437", "CP437 text"], ["kermit-ascii", "US-ASCII text"]]
    if (!upload) rows.insert(0, ["kermit", "Automatic"])
    var labels = rows.map {|item| item[1] }.toList
    var force3 = false
    var selected = 0
    Screen.checked_(Screen.modalRun(Fn.new {
      while (true) {
        // The longest label sets the picker width. Keep both states three cells wide.
        var check = "Force-3 CRC: " + (force3 ? "On " : "Off")
        selected = ListPicker.pickWithSelection("Kermit Mode", kermitHelp, labels + [check], selected)
        if (selected != rows.count) break
        force3 = !force3
      }
    }))
    if (selected < 0) return false
    row[0] = rows[selected][0] + (force3 ? "-force3" : "")
    return true
  }
  static kermitHelp {
    return "# Kermit Mode\n\nAutomatic saves text identified by the sender as UTF-8 and other files as binary. " +
      "Binary preserves bytes even if the sender labels a file as text. " +
      "Text modes choose the local file encoding. CP437 and UTF-8 use UTF-8 on the wire.\n\n" +
      "Select Force-3 CRC to toggle it before choosing a file mode. Leave it off for normal negotiation. " +
      "When on, both ends must use CRC from the first packet.\n\n" +
      "Resume binary requires matching partial files. SyncTERM checks the last 4 KiB on download. " +
      "On upload, the remote receiver controls verification."
  }
  static upload() { upload(false, 0) }
  static upload(autoZ, lastCh) {
    launch_(Fn.new {
      var rows = uploadRows
      var selected = 0
      if (!autoZ) Screen.checked_(Screen.modalRun(Fn.new {
        selected = ListPicker.pick("Upload Protocol", uploadHelp, rows.map {|row| row[1] }.toList)
      }))
      if (selected < 0) return
      var row = rows[selected]
      if (!chooseKermit_(row, true)) return
      if (!ensureDirectory(true, row[1] + " Upload", null)) return
      var files = null
      Screen.checked_(Screen.modalRun(Fn.new {
        if (row[2]) {
          files = Host.pickFiles(Session.current.profile.ulDir, null, 0)
        } else {
          var file = Host.pickFile(Session.current.profile.ulDir, null, FilePickerOptions.allowEntry)
          if (file != null) files = [file]
        }
      }))
      if (files == null || files.count == 0) return
      var error = null
      if (row[2]) {
        error = Transfer.uploadBatch(row[0], files, lastCh)
      } else {
        error = Transfer.upload(row[0], files[0], lastCh)
      }
      if (error != null) Fiber.abort(error)
      if (Transfer.inlineUpload) {
        inline_()
      } else {
        TransferApp.new(row[1] + " Upload").run()
      }
    })
  }
  static download() {
    launch_(Fn.new {
      var rows = downloadRows
      var selected = -1
      Screen.checked_(Screen.modalRun(Fn.new {
        selected = ListPicker.pick("Download Protocol", downloadHelp, rows.map {|row| row[1] }.toList)
      }))
      if (selected < 0) return
      var row = rows[selected]
      if (!chooseKermit_(row, false)) return
      if (!ensureDirectory(false, row[1] + " Download", null)) return
      var filename = null
      if (row[0] == "punter" || row[0] == "xmodem-crc" || row[0] == "xmodem-chksum" || row[0] == "xmodem-g") {
        Screen.checked_(Screen.modalRun(Fn.new {
          filename = LinePrompt.runStandalone(App.new(), "Download Filename", "",
              "# Download Filename\n\nThis protocol needs a local filename. Enter a name for the incoming file in the download directory, or press Escape to cancel.")
        }))
        if (filename == null || filename == "") return
      }
      var error = Transfer.download(row[0], filename)
      if (error != null) Fiber.abort(error)
      showDownload_(row[1] + " Download", false)
    })
  }
  static automatic() {
    if (busy) return
    var pending = Transfer.autoPending_
    if (pending == "upload") {
      upload(true, 0)
    } else if (pending == "download") {
      launch_(Fn.new {
        var door = CTerm.graphicsMode == GraphicsMode.ddofx20
        showDownload_("ZMODEM Download", door)
      })
    } else if (pending == "multi-punter-download") {
      launch_(Fn.new { showDownload_("Multi-Punter Download", false) })
    } else if (pending == "download-unavailable" || pending == "multi-punter-unavailable") {
      launch_(Fn.new {
        var batch = pending == "multi-punter-unavailable"
        var title = batch ? "Multi-Punter Download" : "ZMODEM Download"
        if (!ensureDirectory(false, title, null)) return
        var error = Transfer.acceptDownload_()
        if (error != null) Fiber.abort(error)
        showDownload_(title, !batch && CTerm.graphicsMode == GraphicsMode.ddofx20)
      })
    } else if (pending == "skypix-download") {
      launch_(Fn.new {
        var app = TransferApp.new("SkyPix Asset Download")
        app.waitTimeoutMs = 0
        app.run()
      })
    } else if (pending == "rip-download") {
      launch_(Fn.new {
        if (Transfer.inlineProgress) {
          inline_()
        } else {
          var app = TransferApp.new("RIP Asset Download")
          app.waitTimeoutMs = 0
          app.run()
        }
      })
    } else if (pending == "rip-upload") {
      launch_(Fn.new {
        var allow = false
        Screen.checked_(Screen.modalRun(Fn.new {
          allow = Confirm.runStandalone(App.new(), "The host requests an upload of cached RIP file %(Transfer.ripUploadName_). Allow?")
        }))
        if (!allow) return
        var error = Transfer.acceptRipUpload_()
        if (error != null) Fiber.abort(error)
        var app = TransferApp.new("RIP Asset Upload")
        app.waitTimeoutMs = 0
        app.run()
      })
    }
  }
  static showDownload_(label, resumeImmediately) {
    if (Transfer.backgroundDownload_) {
      inline_(true)
    } else {
      var app = TransferApp.new(label)
      if (resumeImmediately) app.waitTimeoutMs = 0
      app.run()
    }
  }
  static inline_() { inline_(false) }
  static inline_(background) {
    var claim = Input.pushClaim(Fn.new {|event|
      if (event is KeyEvent && (event.shortcut_ == Key.escape || event.shortcut_ == Key.chord_(99, Mod.control) || event.shortcut_ == Key.chord_(120, Mod.control))) {
        Transfer.requestAbort()
        return true
      }
      return !background
    })
    while (!Transfer.done) {
      if (background && Transfer.dialogPending != 0) TransferApp.new("ZMODEM Download").runDialog()
      Transfer.drainLog()
      Timer.after(50).await()
    }
    Transfer.drainLog()
    var result = Transfer.result
    claim.pop()
    Transfer.endSession()
    if (result != null) Screen.checked_(Screen.modalRun(Fn.new {
      Alert.runStandalone(App.new(), "File Transfer", result.message)
    }))
  }
  static uploadHelp {
    return "# Upload Protocol\n\nZMODEM and YMODEM carry filenames and support batches. " +
      "XMODEM sends 128-byte or 1K blocks; the receiver selects CRC or checksum. " +
      "On Commodore connections, Punter C1 sends one file and Multi-Punter sends a named batch. " +
      "Kermit sends one file or a batch in binary or text mode. " +
      "CompuServe B+ sends the selected file when the host requests an upload. " +
      "ASCII normalizes LF to CRLF. Raw sends exact bytes. Esc cancels an upload."
  }
  static downloadHelp {
    return "# Download Protocol\n\nZMODEM supports batches and verified resume. " +
      "YMODEM carries filenames and lengths; YMODEM-g streams without retries. " +
      "XMODEM requires a filename and retains final-block padding. " +
      "XMODEM-G streams without retries. " +
      "On Commodore connections, Punter C1 requires a filename and Multi-Punter receives a named batch. " +
      "Kermit receives named files and supports binary resume. " +
      "CompuServe B+ receives one named file from the host. " +
      "CET telesoftware is available in Prestel mode. Esc cancels a transfer."
  }
}
// Historical entry points retained for scripts that invoke the selection flows.
class UploadApp {
  static run(autoZ, lastCh) { TransferFlow.upload(autoZ, lastCh) }
}
class DownloadApp {
  static run() { TransferFlow.download() }
}
