// Copyright (c) 2026 Stephen Hurd
// SPDX-License-Identifier: BSD-2-Clause
import "syncterm" for Transfer, Screen, Key, Timer, Cleanup_, Mod
import "ui_app" for App
import "ui_pane" for Pane
import "ui_widget" for Widget, Rect
import "ui_draw" for Painter
import "ui_popup" for Popup
import "ui_logview" for LogView
import "menu_ui" for MenuUi

class TickStateView {
  construct new(value) { _value = value }
  line1 { _value[0] }
  line2 { _value[1] }
  line3 { _value[2] }
  line4 { _value[3] }
  bytesCur { _value[4] }
  bytesTotal { _value[5] }
}

class TransferStatusPanel is Widget {
  construct new() {
    super()
    focusable = false
    _rows = []
  }

  state=(value) {
    _state = value
    markDirty()
  }

  layoutRows(width) {
    _rows = []
    if (_state == null) return 1
    if (_state.line1 != "") _rows.add(_state.line1)
    var font = style("default").font
    if (font == null) font = 0
    for (line in [_state.line2, _state.line3, _state.line4]) {
      var row = ""
      for (field in line.split("  ")) {
        if (field == "") continue
        var joined = row == "" ? field : row + "  " + field
        if (Screen.checked_(Screen.textWidth(joined, font)) <= width) {
          row = joined
        } else {
          if (row != "") _rows.add(row)
          var parts = Popup.wrap_(field, width, font)
          row = parts.removeAt(-1)
          for (part in parts) _rows.add(part)
        }
      }
      if (row != "") _rows.add(row)
    }
    return _rows.count + (_state.bytesTotal > 0 ? 2 : 0)
  }

  onPaint_() {
    var w = bounds.w
    var h = bounds.h
    var st = style("default")
    Painter.fill(surface, Rect.new(0, 0, w, h), " ", st)
    for (y in 0..._rows.count.min(h)) Painter.text(surface, 0, y, _rows[y], st, w)
    if (_state == null || _state.bytesTotal <= 0) return
    var current = _state.bytesCur.clamp(0, _state.bytesTotal)
    var label = "%((current * 100 / _state.bytesTotal).floor)\%"
    var y = _rows.count
    if (y < h) Painter.text(surface, ((w - label.count) / 2).floor.max(0), y, label, st, w)
    if (y + 1 >= h || w < 3) return
    Painter.text(surface, 0, y + 1, "[", st, 1)
    Painter.text(surface, w - 1, y + 1, "]", st, 1)
    var filled = ((w - 2) * current / _state.bytesTotal).floor
    if (filled > 0) Painter.fill(surface, Rect.new(1, y + 1, filled, 1), "▒", style("progress.fill"))
  }
}

class TransferDivider is Widget {
  construct new() {
    super()
    focusable = false
  }
  onPaint_() {
    var st = style("frame")
    Painter.fill(surface, Rect.new(0, 0, bounds.w, 1), "─", st)
    Painter.text(surface, 0, 0, "╟", st, 1)
    Painter.text(surface, bounds.w - 1, 0, "╢", st, 1)
  }
}

class TransferApp is App {
  construct new(label) {
    super()
    _label = label
    _waitTimeoutMs = 5000
    _deadline = null
    _dialogActive = false
    _success = false
    _aborted = false
    tickMs = 50
    bind(Key.escape, Fn.new {|key| abort_() })
    bind(99, Mod.control, Fn.new {|key| abort_() })
    bind(120, Mod.control, Fn.new {|key| abort_() })
  }
  success { _success }
  aborted { _aborted }
  waitTimeoutMs { _waitTimeoutMs }
  waitTimeoutMs=(value) { _waitTimeoutMs = value }
  abort_() {
    if (Transfer.done) {
      if (_deadline != null) quit()
    } else if (Transfer.requestAbort()) {
      _log.append(LogView.LEVEL_WARNING, "Abort key pressed")
    }
  }
  dispatchKey_(event) {
    if (_deadline != null) {
      quit()
      return true
    }
    return super.dispatchKey_(event)
  }
  build_() {
    _pane = Pane.new()
    _pane.title = _label
    _pane.focused = true
    _pane.shadow = true
    _pane.onClose = Fn.new { abort_() }
    _pane.keyHints = [["Esc", "Abort"], ["Ctrl-C", "Abort"]]
    _status = TransferStatusPanel.new()
    _status.state = TickStateView.new(Transfer.snapshot())
    _divider = TransferDivider.new()
    _log = LogView.new()
    _pane.add(_status)
    _pane.add(_divider)
    _pane.add(_log)
    pushModal(_pane)
    onLayout = Fn.new {|w, h|
      var pw = w.min(66)
      var ph = h.min(18)
      _pane.bounds = Rect.new(((w - pw) / 2).floor + 1, ((h - ph) / 2).floor + 1, pw, ph)
      layoutStatus_()
    }
  }

  place_(widget, rect) {
    var visible = rect.w > 0 && rect.h > 0
    if (widget.visible != visible) widget.visible = visible
    if (widget.bounds != rect) widget.bounds = rect
  }

  layoutStatus_() {
    var inner = _pane.innerBounds
    if (inner == null) return
    var rows = _status.layoutRows(inner.w.max(1)).min(inner.h).max(0)
    place_(_status, Rect.new(inner.x, inner.y, inner.w, rows))
    var y = inner.y + rows
    var remaining = inner.h - rows
    place_(_divider, Rect.new(_pane.bounds.x, y, _pane.bounds.w, remaining > 1 ? 1 : 0))
    place_(_log, Rect.new(inner.x, y + 1, inner.w, (remaining - 1).max(0)))
  }

  onTick_() {
    var done = Transfer.done
    for (entry in Transfer.drainLog()) {
      if (entry[0] < LogView.LEVEL_DEBUG) _log.append(entry[0], entry[1])
    }
    if (Transfer.tickDirty) {
      _status.state = TickStateView.new(Transfer.snapshot())
      layoutStatus_()
    }
    if (!_dialogActive && Transfer.dialogPending != 0) {
      _dialogActive = true
      Cleanup_.run(Fn.new { dialog_(Transfer.dialogPending) },
          Fn.new { _dialogActive = false })
      if (_dialogOnly) quit()
    }
    if (done && _deadline == null) {
      _success = Transfer.result == null
      _aborted = Transfer.aborted
      if (_waitTimeoutMs > 0) {
        _log.goLive()
        _log.append(LogView.LEVEL_NOTICE, "Hit any key or wait %(_waitTimeoutMs / 1000) seconds to continue...")
      }
      _deadline = Timer.now * 1000 + _waitTimeoutMs
    }
    if (_deadline != null && Timer.now * 1000 >= _deadline) quit()
  }
  dialog_(kind) {
    var filename = Transfer.dialogFilename
    if (kind == 1) {
      var choice = MenuUi.choice(this, "File Already Exists", [
        [0, "Overwrite"], [1, "Skip"], [2, "Rename"]
      ], 1, "# File Already Exists\n\nOverwrite replaces the local file. Skip leaves it unchanged. Rename saves the incoming file under a different name.\n\n%(filename)")
      var name = ""
      if (choice == 2) {
        name = MenuUi.promptBytes(this, "New Filename", "Filename", "", 1023, false,
            "# New Filename\n\nChoose a different name in the download directory. Escape or an empty name skips this file.")
        if (name == null || name == "") choice = 1
      }
      Transfer.dialogRespond(choice == null ? 1 : choice, name)
    } else if (kind == 2) {
      var name = MenuUi.promptBytes(this, filename, "Filename", "", 1023, false,
          "# XMODEM Filename\n\nThe sender switched to XMODEM without supplying a filename. Enter a name for the incoming file or press Escape to cancel.")
      Transfer.dialogRespond(name == null || name == "" ? 1 : 0, name)
    } else {
      Transfer.dialogRespond(1, "")
    }
  }
  runDialog() {
    _dialogOnly = true
    _waitTimeoutMs = 0
    run()
  }
  run() {
    Screen.checked_(Screen.modalRun(Fn.new {
      build_()
      super.run()
    }))
  }
}
