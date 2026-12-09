// Copyright (c) 2026 Stephen Hurd
// SPDX-License-Identifier: BSD-2-Clause

import "ui_draw" for Painter
import "ui_style" for Theme
import "syncterm" for Screen, Surface, Clipboard, Hyperlinks, Input, Mouse, MouseEvent,
    Key, KeyEvent, Mod, Font, CellStyle

// Geometry and row readers address the same chronological document. Only the
// live tail needs a snapshot before the first paint replaces the terminal.
class HistoryViewport {
  construct new(count, archived, geometry, read, x, y, columns, rows) {
    _count = count
    _archived = archived
    _geometry = geometry
    _read = read
    _x = x
    _y = y
    _columns = columns
    _rows = rows
    _bitmap = Screen.supports.pixels
    var cell = _bitmap ? Screen.checked_(Screen.cellPixelSize) : [1, 1]
    _cw = cell[0]
    _ch = cell[1]
    _width = columns * _cw
    _widest = _width
    _mixed = false
    for (i in 0...count) {
      var g = geometry.call(i)
      if (g == null) {
        _count = i
        break
      }
      if (g[0] != columns || (_bitmap && g[1] > 0 && (g[1] != _cw || g[2] != _ch))) _mixed = true
      _widest = _widest.max(g[0] * rowWidth_(g))
    }
    var header = _mixed && rows > 1 ? 1 : 0
    _bodyY = (y - 1 + header) * _ch
    _height = (rows - header) * _ch
    _left = 0
    _top = _count
    var used = 0
    while (_top > 0) {
      var h = rowHeight_(_top - 1)
      if (used > 0 && used + h > _height) break
      used = used + h
      _top = _top - 1
    }
    _bottom = _top
    _live = []
    _visible = {}
    _anchor = null
    _focus = null
    _pointer = null
  }

  indicator_ {
    if (_indicator == null) {
      var label = "Scrollback"
      _indicator = Surface.new(label.count, 1)
      var x = 0
      for (ch in label) {
        var cell = _indicator.cellAt(x, 0)
        cell.font = Font.cp437English
        cell.styleFlags = _mixed ? CellStyle.bright : (CellStyle.bright | CellStyle.blink)
        cell.hyperlinkId = 0
        cell.fgRgb = 0xffff54
        cell.bgRgb = 0x0000a8
        cell.ch = ch
        x = x + 1
      }
    }
    return _indicator
  }

  drawIndicators(surface, width) {
    var label = indicator_
    surface.putRect(label, 0, 0)
    if (width > label.width) surface.putRect(label, width - label.width, 0)
  }

  mixed { _mixed && _height > 0 }
  rowHeight_(i) {
    if (!_bitmap) return 1
    var height = _geometry.call(i)[2]
    return height > 0 ? height : _ch
  }

  rowWidth_(g) { _bitmap ? (g[1] > 0 ? g[1] : _cw) : 1 }

  row_(i) {
    if (i >= _archived) return _live[i - _archived]
    if (_visible.containsKey(i)) return _visible[i]
    return Screen.checked_(_read.call(i))
  }

  // Endpoints retain document x and source row. A rectangle intersects
  // each row's own column boundaries even when the cell widths differ.
  span_(i, g) {
    if (_anchor == null || i < _anchor[0].min(_focus[0]) || i > _anchor[0].max(_focus[0])) return [0, 0]
    var cw = rowWidth_(g)
    var a = _anchor
    var b = _focus
    if (_rect) {
      return [(a[1].min(b[1]) / cw).floor.min(g[0]),
          ((a[1].max(b[1]) / cw).floor + 1).min(g[0])]
    }
    if (a[0] > b[0] || (a[0] == b[0] && a[1] > b[1])) {
      a = _focus
      b = _anchor
    }
    var first = i == a[0] ? (a[1] / cw).floor.min(g[0] - 1) : 0
    var end = i == b[0] ? ((b[1] / cw).floor + 1).min(g[0]) : g[0]
    return [first, end]
  }

  hit_(pointer) {
    var y = pointer[1].max(0).min(_height - 1)
    var i = _top
    while (i + 1 < _count && y >= rowHeight_(i)) {
      y = y - rowHeight_(i)
      i = i + 1
    }
    return [i, _left + pointer[0].max(0).min(_width - 1)]
  }

  pointer_(event, start) {
    var x = _bitmap ? (start ? event.startPixelX : event.endPixelX) : -1
    var y = _bitmap ? (start ? event.startPixelY : event.endPixelY) : -1
    if (x < 0) x = ((start ? event.startX : event.endX) - 1) * _cw
    if (y < 0) y = ((start ? event.startY : event.endY) - 1) * _ch
    return [x - (_x - 1) * _cw, y - _bodyY]
  }

  pan_(delta) {
    _left = (_left + delta).max(0).min(_widest - _width)
    _hoverUrl = null
  }

  move_(delta) {
    _top = (_top + delta).max(0).min(_bottom)
    _hoverUrl = null
  }

  extend_() {
    if (_pointer[0] <= 0) pan_(-_cw)
    if (_pointer[0] >= _width - 1) pan_(_cw)
    if (_pointer[1] <= 0) move_(-1)
    if (_pointer[1] >= _height - 1) move_(1)
    _focus = hit_(_pointer)
  }

  select_(start, end, rectangular) {
    _anchor = hit_(start)
    _focus = hit_(end)
    _rect = rectangular
  }

  copy_() {
    var parts = []
    for (i in _anchor[0].min(_focus[0]).._anchor[0].max(_focus[0])) {
      var g = _geometry.call(i)
      var span = span_(i, g)
      var newline = _rect || span[1] == g[0]
      var part = Screen.checked_(row_(i).historyText_(span[0], span[1], newline))
      parts.add(part)
      if (newline) parts.add("\n")
    }
    Screen.optional_(Clipboard.setText(parts.join()))
  }

  // Uniform viewers keep their normal layout and paint whole cells.
  // Draw the selection over that frame using the underlying history rows.
  paintDrag_(paint) {
    Screen.checked_(Screen.update(Fn.new {
      paint.call(_top)
      var first = _anchor[0].min(_focus[0]).max(_top)
      var end = (_anchor[0].max(_focus[0]) + 1).min(_top + _rows)
      for (i in first...end) {
        var span = span_(i, _geometry.call(i))
        var left = span[0] * _cw
        var width = (span[1] - span[0]) * _cw
        Screen.checked_(row_(i).paintHistory_(left, (_x - 1) * _cw + left,
            _bodyY + (i - _top) * _ch, width, _ch, span[0], span[1]))
      }
    }))
  }

  drag(event, top, paint) {
    var start = pointer_(event, true)
    if (_count == 0 || start[0] < 0 || start[0] >= _width ||
        start[1] < 0 || start[1] >= _height) return top
    _top = top
    var pointer = pointer_(event, false)
    select_(start, pointer, (event.modifiers & Mod.alt) != 0)
    paintDrag_(paint)
    while (true) {
      var direction = 0
      if (pointer[1] < (_rows > 1 ? _ch : 0) && _top > 0) direction = -1
      if (pointer[1] >= (_rows > 1 ? _height - _ch : _height) && _top < _bottom) direction = 1
      var ev = direction == 0 ? Input.next() : Input.next(60)
      var oldTop = _top
      var oldFocus = _focus
      if (ev == null) {
        move_(direction)
      } else if (!(ev is MouseEvent)) {
        Input.unget(ev)
        break
      } else {
        if (ev.event != Mouse.button1DragMove && ev.event != Mouse.button1DragEnd) continue
        pointer = pointer_(ev, false)
        if (ev.event == Mouse.button1DragEnd) {
          _focus = hit_(pointer)
          copy_()
          break
        }
      }
      _focus = hit_(pointer)
      if (_top != oldTop || oldFocus[0] != _focus[0] ||
          (oldFocus[1] / _cw).floor != (_focus[1] / _cw).floor) paintDrag_(paint)
    }
    _anchor = null
    return _top
  }

  linkAt_(point) {
    if (point[0] < 0 || point[0] >= _width || point[1] < 0 || point[1] >= _height) return
    var hit = hit_(point)
    var col = (hit[1] / rowWidth_(_geometry.call(hit[0]))).floor
    var source = row_(hit[0])
    var cell = source.cellAt(col, 0)
    if (cell == null || (cell.conceal && !cell.reveal)) return
    var id = cell.hyperlinkId
    var url = id == 0 ? source.urlAt(col, 0) : Hyperlinks[id]
    return url == null ? null : [id, url]
  }

  paint_() {
    Screen.checked_(Screen.update(Fn.new {
      Screen.checked_(Screen.putRect(_blank, _x, _y))
      if (_rows > 1) {
        var header = Surface.new(_columns, 1)
        if (_hoverUrl == null) {
          header.putRect(indicator_, 0, 0)
        } else {
          Painter.text(header, 0, 0, _hoverUrl, Theme.current.style("title"), _columns)
        }
        Screen.checked_(Screen.putRect(header, _x, _y))
      }
      var next = {}
      var y = 0
      var i = _top
      while (i < _count && y < _height) {
        var g = _geometry.call(i)
        var row = row_(i)
        var span = span_(i, g)
        var h = rowHeight_(i)
        Screen.checked_(row.paintHistory_(_left, (_x - 1) * _cw, _bodyY + y,
            _width, h.min(_height - y), span[0], span[1]))
        if (i < _archived) next[i] = row
        y = y + h
        i = i + 1
      }
      _visibleCount = (i - _top).max(1)
      _visible = next
    }))
  }

  snapshotLive_() {
    for (i in _archived..._count) _live.add(Screen.checked_(_read.call(i)))
  }

  prepare_() {
    snapshotLive_()
    var size = Screen.checked_(Screen.size)
    Screen.checked_(Screen.window.setBounds([1, 1, size[0], size[1]]))
    Screen.checked_(Screen.setAttr(7))
    _blank = Surface.new(_columns, _rows)
  }

  run(help, activate, hover) {
    prepare_()
    for (m in [Mouse.button1DragStart, Mouse.button1DragMove, Mouse.button1DragEnd,
        Mouse.button1Click, Mouse.move, Mouse.wheelUpPress, Mouse.wheelDownPress]) Input.enableMouseEvent(m)
    var hoverId = 0
    paint_()
    while (true) {
      var oldTop = _top
      var oldLeft = _left
      var oldUrl = _hoverUrl
      var oldAnchor = _anchor
      var oldFocus = _focus
      var ev = _anchor == null ? Input.next() : Input.next(60)
      if (ev == null && _anchor != null) {
        extend_()
      } else if (ev is KeyEvent) {
        var k = ev.shortcut_
        if (k == Key.escape || k == Key.quit || k == 81 || k == 113) return
        if (k == Key.left) pan_(-_cw)
        if (k == Key.right) pan_(_cw)
        if (k == Key.up || k == 75 || k == 107) move_(-1)
        if (k == Key.down || k == 74 || k == 106) move_(1)
        if (k == Key.pageUp || k == 72 || k == 104) move_(-_visibleCount)
        if (k == Key.pageDown || k == 76 || k == 108) move_(_visibleCount)
        if (k == Key.home) _top = 0
        if (k == Key.end) _top = _bottom
        if (k == Key.f1 && help != null) {
          help.call()
          paint_()
        }
      } else if (ev is MouseEvent) {
        var m = ev.event
        var p = pointer_(ev, false)
        if (m == Mouse.wheelUpPress) move_(-ev.wheelY.abs.max(1))
        if (m == Mouse.wheelDownPress) move_(ev.wheelY.abs.max(1))
        if (m == Mouse.button1Click || m == Mouse.move) {
          var link = linkAt_(p)
          if (m == Mouse.button1Click) {
            if (link != null) {
              _hoverUrl = link[1]
              if (activate != null) activate.call(link[0], link[1])
            }
          } else {
            var id = link == null ? 0 : link[0]
            _hoverUrl = link == null ? null : link[1]
            if (id != hoverId && hover != null) hover.call(id, _hoverUrl)
            hoverId = id
          }
        }
        if (m == Mouse.button1DragStart) {
          select_(pointer_(ev, true), p, (ev.modifiers & Mod.alt) != 0)
        }
        if (_anchor != null) {
          _pointer = p
          _focus = hit_(p)
          if (m == Mouse.button1DragEnd) {
            copy_()
            _anchor = null
          }
        }
      }
      var changed = oldTop != _top || oldLeft != _left || oldUrl != _hoverUrl || oldAnchor != _anchor
      if (!changed && _anchor != null) {
        changed = oldFocus[0] != _focus[0]
        if (!changed) {
          // A rectangle can cross narrower cells in intervening rows.
          var unit = _rect ? 1 : rowWidth_(_geometry.call(_focus[0]))
          changed = (oldFocus[1] / unit).floor != (_focus[1] / unit).floor
        }
      }
      if (changed) paint_()
    }
  }
}
