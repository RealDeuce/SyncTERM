// Copyright (c) 2026 Stephen Hurd
// SPDX-License-Identifier: BSD-2-Clause

import "syncterm" for Input, Key, Screen
import "ui_app" for App
import "ui_list" for ListView
import "ui_pane" for Pane

class ConnectionPicker is App {
  foreign static rows

  static pick(initial) {
    var picker = ConnectionPicker.new(initial)
    picker.runSync()
    return picker.choice
  }

  construct new(initial) {
    super()
    _pane = Pane.new()
    _pane.title = "Connections"
    _pane.helpText = "Choose a connection to return to it, or New connection... to dial. " +
        "An asterisk marks a connection whose status has changed."
    _pane.focused = true
    _pane.shadow = true
    _pane.onClose = Fn.new { quit() }
    root.add(_pane)
    _list = ListView.new()
    _pane.add(_list)
    _list.onSelect = Fn.new {|index, label|
      _choice = _rows[index][0]
      quit()
    }
    bind(Key.escape, Fn.new {|key| quit() })
    onLayout = Fn.new {|w, h| _pane.fitContentToScreen() }
    refresh_(initial)
  }

  choice { _choice }

  refresh_(selected) {
    var rows = ConnectionPicker.rows
    rows.insert(0, ["0", "New connection...", null, false])
    if (_rows != null && _rows.count == rows.count &&
        (0...rows.count).all {|i| (0...4).all {|j| rows[i][j] == _rows[i][j] } }) return false
    if (_rows != null) selected = _rows[_list.selected][0]
    _rows = rows
    var counts = {}
    for (row in rows.skip(1)) counts[row[1]] = (counts[row[1]] || 0) + 1
    _list.items = rows.map {|row|
      if (row[0] == "0") return row[1]
      var name = row[1]
      if (counts[name] > 1) name = "%(name) #%(row[0])"
      var mark = row[3] ? "* " : ""
      return "%(mark)%(name) (%(row[2]))"
    }.toList
    for (i in 0...rows.count) {
      if (rows[i][0] == selected) _list.selected = i
    }
    _pane.fitContentToScreen()
    return true
  }

  // The connection owner may receive EOF while its terminal is in a dialog.
  // Poll for that change without repainting an idle popup.
  drainOnceSync_() {
    drawAll_()
    var size = Screen.checked_(Screen.size)
    while (running) {
      var repeat = mouseRepeatWait_()
      var wait = repeat == null ? 200 : repeat.min(200)
      var event = Input.nextForWidget_(modalTop.atExit, wait)
      if (event != null) {
        dispatchSync_(event)
        refresh_(null)
        return
      }
      if (repeat != null) dispatchMouseRepeatSync_()
      var now = Screen.checked_(Screen.size)
      if (refresh_(null) || repeat != null || size[0] != now[0] || size[1] != now[1]) return
    }
  }
}
