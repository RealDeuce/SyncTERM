// SyncTERM Wren UI library — App.
//
// App is the runtime root: owns a root Container, an optional modal
// stack, a keymap for global hotkeys, and a single run-fiber that
// pumps the event loop.  App.run pushes an Input claim that decides
// synchronously, from App state alone, whether each event is "for
// the App" — modal up consumes everything; with a focused widget,
// keys are claimed and mouse events are claimed when they hit the
// visible widget tree (or start a drag, which the App owns for
// rectangular select); otherwise the event falls through to lower
// claims and then to registered Hook.onKey / Hook.onMouse.  Claimed
// events are delivered to the run-fiber via Wake.post; the next
// drainOnce_ iteration picks them up and dispatches into the widget
// tree.  All widget handlers run in the run-fiber and may yield
// freely (modal pumps, SFTP awaits, etc.); the claim handler does
// not.
//
// App is not itself a Widget but exposes the two methods that Widget
// tree walks call upward: `effectiveTheme` (returns App's theme) and
// `markDirty()` (no-op — App-level redraw is implicit in drainOnce_).
// Setting a Widget's parent to an App is therefore safe.
//
// Modal widgets:
//   var c = Confirm.new("Delete?")
//   var w = app.modal(c)            // blocks until c pops itself
//   if (w.result) { ... }
// Modal widgets pop themselves out of the stack via app.popModal()
// when the user dismisses them; app.modal() returns the same widget
// so callers can read whatever result it stored.
//
// Hook-callable: wrap the run() call in Fiber.new { app.run() }.call()
// per Hook.dispatch_'s contract — a hook handler must not yield
// directly, but may spawn a child fiber that runs an entire UI
// session and returns a value.

import "ui_style" for Theme
import "ui_widget" for Widget, Container, Rect
import "ui_draw"   for Painter
import "ui_popup"  for PopStatus
import "ui_help"   for Help
import "ui_input" for TextInput
import "ui_emoji_picker" for EmojiPicker
import "syncterm"  for Input, KeyEvent, PhysicalKeyEvent, MouseEvent, Mouse, Key, Timer, Mod,
                       Wake, Screen, ScreenError, Surface, CustomCursor, CTerm,
                       REPL, Host, Emoji, Cleanup_

// Sentinel passed into post() when the caller doesn't supply a value.
// Identity-comparable so the App can recognise "just wake up, nothing
// to dispatch" without confusing it for a user-supplied null payload.
class WakeOnly {
  static instance {
    if (__inst == null) __inst = WakeOnly.new()
    return __inst
  }
  construct new() {}
}

// Internal wake posted by App's one outstanding asynchronous mouse-repeat
// timer.  The generation makes a completion harmless after release/cancel.
class MouseRepeatWake {
  construct new(generation) { _generation = generation }
  generation { _generation }
}

// Tick messages retain the timer identity without reserving user post values.
class AppTickWake {
  construct new(timer) { _timer = timer }
  timer { _timer }
}

class App {
  construct new() {
    _root        = Container.new()
    _root.parent = this           // anchors tree-walks at the App
    _modalStack  = []
    _menuPanels  = false          // built-in menu presentation; Classic by default
    _keymap      = {}
    _running     = false
    _theme       = Theme.current
    _tickMs      = null
    _surface     = null           // screen-sized backbuffer; lazy alloc
    _surfaceSize = null           // [w, h] last allocated for; reallocs on resize
    _layoutSize  = null           // [w, h] last passed through layout_
    _backdrop    = null           // Screen.readRect snapshot from first paint
    _savedCursor = null           // CustomCursor snapshot from entry; restored on exit
    _savedPosition = null         // hardware cursor position in the caller's window
    _savedAttr   = null           // conio text attr also supplies bitmap cursor color
    _cursorShape = null           // mirrors last applied preset; null forces first apply
    _cursorAttr  = null           // last visible widget cursor attr
    _runMode     = null           // "async" / "sync"; modal() uses to pick pump
    _status      = null           // PopStatus overlay or null
    _runFiber    = null           // set in run(); target for post() and the claim handler's wake
    _onPost      = null           // user-supplied posted-value handler
    _onLayout    = null           // called with (width, height) on resize
    _onUnhandledMouse = null      // optional non-modal mouse fallback
    _onError       = null         // optional caught sync-handler error reporter
    _dragHandedOff = false        // see dispatchMouse_ for the belt this catches
    _claim         = null         // ClaimHandle; set by run(), popped on exit
    _tickTimer     = null
    _released      = false        // true while releaseFocus is in effect
    _releasedFocus = null         // saved focusedIndex (may be null if nothing was focused)
    _mouseRepeatOwner = null
    _mouseRepeatAction = null
    _mouseRepeatStarted = null
    _mouseRepeatDue = null
    _mouseRepeatGeneration = 0
    _mouseRepeatTimer = null
    // F1 → context help; user can rebind / unbind freely.
    bind(Key.f1, Fn.new {|k| showHelp() })
    bind(112, Mod.command, Fn.new {|k| openEmojiPicker() })
    if (Screen.checked_(Host.localControlKeys)) bind(112, Mod.control, Fn.new {|k| openEmojiPicker() })
  }

  openEmojiPicker() {
    var target = focusedLeaf_
    if (!(target is TextInput) || !_running) return false
    var cursor = target.cursor
    var selected = target.allSelected
    var original = target.value
    var pane = EmojiPicker.new(Fn.new { popModal() })
    while (_running) {
      modal(pane)
      pane.finish()
      if (target.value != original) return true
      var owner = target
      while (owner is Widget) owner = owner.parent
      if (owner != this) return true
      target.cursor = cursor
      if (selected) target.selectAll()
      if (pane.result == null) return true
      if (target.insertText(pane.result.text)) {
        var error = Emoji.recordUse(pane.result)
        if (error != null) System.print(error)
        return true
      }
      pane.restart("That emoji does not fit in this field.")
    }
    return true
  }

  root        { _root        }
  menuPanels { _menuPanels }
  menuPanels=(value) { _menuPanels = value }
  theme       { _theme       }
  theme=(t) {
    _theme = t
    markAllDirty_()
  }
  tickMs      { _tickMs      }
  tickMs=(ms) {
    if (_tickTimer != null) _tickTimer.cancel()
    _tickTimer = null
    _tickMs = ms
  }
  running     { _running     }
  modalStack  { _modalStack  }
  onLayout=(fn) { _onLayout = fn }
  onUnhandledMouse=(fn) { _onUnhandledMouse = fn }
  onError=(fn) { _onError = fn }

  // Apply the effective screen bounds and notify layout clients only
  // when they change.  Public-with-underscore so pure Wren tests can
  // exercise resize behavior without painting the real screen.
  layout_(w, h) {
    var changed = _layoutSize == null || _layoutSize[0] != w ||
        _layoutSize[1] != h
    _layoutSize = [w, h]
    if (_root.bounds == null || _root.bounds.w != w ||
        _root.bounds.h != h || _root.bounds.x != 1 ||
        _root.bounds.y != 1) {
      _root.bounds = Rect.new(1, 1, w, h)
    }
    if (changed && _onLayout != null) _onLayout.call(w, h)
    return changed
  }

  // The widget that owns the foreground — top of the modal stack if
  // any, else the root container.  All event dispatch starts here.
  modalTop {
    if (_modalStack.count > 0) return _modalStack[-1]
    return _root
  }

  // Pseudo-Widget surface for tree-walks.  Widget.effectiveTheme
  // walks up parent chains and stops at App; Widget.markDirty's
  // bubble terminates here too.
  effectiveTheme { _theme }
  markDirty() {}

  // Global hotkeys — consulted only when no widget consumes the key.
  // Indexed by exact logical-key/modifier pairs.
  bind(key, fn) { bind(key, 0, fn) }
  bind(key, modifiers, fn) { _keymap[Key.chord_(key, modifiers)] = fn }
  unbind(key) { unbind(key, 0) }
  unbind(key, modifiers) { _keymap.remove(Key.chord_(key, modifiers)) }
  binding(key) { binding(key, 0) }
  binding(key, modifiers) { _keymap[Key.chord_(key, modifiers)] }

  pushModal(widget) {
    stopMouseRepeat_(null)
    if (modalTop.atExit) widget.atExit = true
    widget.parent = this
    _modalStack.add(widget)
    invalidateCursorState()
    widget.markDirty()
    return widget
  }

  popModal() {
    if (_modalStack.count == 0) return null
    stopMouseRepeat_(null)
    var w = _modalStack.removeAt(-1)
    w.parent = null
    invalidateCursorState()
    return w
  }

  // Synchronous modal — push, drain events until the widget is no
  // longer on the stack.  The widget pops itself (typically from a
  // key handler that calls app.popModal()).  Returns the widget so
  // the caller can read whatever result it stored on itself.
  //
  // Picks the pump that matches the surrounding loop's mode: if the
  // App is in runSync (mode == "sync"), use drainOnceSync_ so we
  // keep blocking on Input.next() rather than yielding the fiber.
  // Yielding from inside a runSync would surface control back to the
  // hook caller (typically doterm), which causes the visible flash
  // back to the terminal.
  modal(widget) {
    if (!_running) return widget
    pushModal(widget)
    while (_running && _modalStack.indexOf(widget) >= 0) {
      if (_runMode == "sync") {
        drainOnceSync_()
      } else {
        drainOnce_()
      }
    }
    return widget
  }

  // Dismiss each modal through its normal Escape path.  This lets
  // owning editors run their close-time persistence before the App
  // stops.  A modal which refuses to close, such as an editor after a
  // failed save, leaves the App running so the user can recover.
  closeModals() {
    var escape = KeyEvent.new(Key.escape)
    while (_modalStack.count > 0) {
      var count = _modalStack.count
      modalTop.handle(escape)
      if (_modalStack.count >= count) return false
    }
    return true
  }

  quit() {
    stopMouseRepeat_(null)
    if (_tickTimer != null) _tickTimer.cancel()
    _tickTimer = null
    _running = false
    if (_runFiber != null) Wake.post(_runFiber, WakeOnly.instance)
  }

  // ----- Held mouse-button repetition -----------------------------
  //
  // Only one button-1 gesture can own repetition in an App.  The policy is
  // intentionally fixed: immediate activation belongs to the widget, then
  // App wakes it after 400 ms at 8 Hz, accelerating to 16 Hz after two
  // seconds and 32 Hz after five.  A late wake fires once and advances the
  // deadline; it never emits a catch-up burst.
  repeatNow_ { Timer.now * 1000 }

  repeatInterval_(heldMs) {
    if (heldMs >= 5000) return 31.25
    if (heldMs >= 2000) return 62.5
    return 125
  }

  startMouseRepeat_(owner, action) {
    stopMouseRepeat_(null)
    var now = repeatNow_
    _mouseRepeatOwner = owner
    _mouseRepeatAction = action
    _mouseRepeatStarted = now
    _mouseRepeatDue = now + 400
    _mouseRepeatGeneration = _mouseRepeatGeneration + 1
    ensureMouseRepeatTimer_()
  }

  stopMouseRepeat_(owner) {
    if (owner != null && owner != _mouseRepeatOwner) return false
    if (_mouseRepeatOwner == null) return false
    if (_mouseRepeatTimer != null) _mouseRepeatTimer.cancel()
    _mouseRepeatTimer = null
    _mouseRepeatOwner = null
    _mouseRepeatAction = null
    _mouseRepeatStarted = null
    _mouseRepeatDue = null
    _mouseRepeatGeneration = _mouseRepeatGeneration + 1
    return true
  }

  mouseRepeatWait_() {
    if (_mouseRepeatOwner == null) return null
    return ((_mouseRepeatDue - repeatNow_).ceil).max(0)
  }

  serviceMouseRepeat_() {
    var owner = _mouseRepeatOwner
    if (owner == null) return false
    if (owner.app_ != this || !owner.inActiveLayer) {
      stopMouseRepeat_(owner)
      return false
    }
    var now = repeatNow_
    if (now < _mouseRepeatDue) return false
    var generation = _mouseRepeatGeneration
    var due = _mouseRepeatDue
    _mouseRepeatAction.call()
    if (generation != _mouseRepeatGeneration || _mouseRepeatOwner == null) {
      return true
    }
    var interval = repeatInterval_(now - _mouseRepeatStarted)
    var next = due + interval
    if (next <= now) next = now + interval
    _mouseRepeatDue = next
    ensureMouseRepeatTimer_()
    return true
  }

  ensureMouseRepeatTimer_() {
    if (_runMode != "async" || !_running || _mouseRepeatOwner == null ||
        _mouseRepeatTimer != null) return
    var timer = Timer.after(mouseRepeatWait_())
    _mouseRepeatTimer = timer
    timer.then(Fn.new {|result|
      if (timer.cancelled || _mouseRepeatTimer != timer) return
      _mouseRepeatTimer = null
      if (!_running || _runMode != "async" || _mouseRepeatOwner == null) return
      if (repeatNow_ < _mouseRepeatDue) {
        ensureMouseRepeatTimer_()
      } else {
        Wake.post(_runFiber, MouseRepeatWake.new(_mouseRepeatGeneration))
      }
    })
  }

  // ----- External wake-up ----------------------------------------
  //
  // post() / post(value) — wake the App's parked fiber from outside
  // the Input.nextEvent / Timer.after paths.  The canonical use
  // case is a Hook.onInput callback that mutates a widget tree
  // (chat scrollback, ticker, etc.) and needs the App to repaint
  // even though the user hasn't pressed anything.  Hooks must run
  // synchronously, but `post` only queues — the resume is delivered
  // by the next main-loop drain, so the hook contract holds.
  //
  // post() with no args sends a sentinel that the App recognises as
  // "just wake up, redraw, no further dispatch."  post(value) sends
  // the supplied value; if `onPost` is wired the App calls it with
  // that value; otherwise the value is ignored after the redraw.
  //
  // No-op when the App isn't running (no parked fiber to deliver
  // to).  Safe to call from runSync()? — no.  runSync blocks on
  // Input.next() at the C level, not on Fiber.yield, so a wake
  // through the result queue won't reach it.  Use the async run()
  // for any app that needs external wake-ups.
  post()      { post(WakeOnly.instance) }
  post(value) {
    if (_runFiber == null) return
    Wake.post(_runFiber, value)
  }

  // Optional handler for posted values.  Called from drainOnce_
  // when the resumed value isn't a KeyEvent / MouseEvent /
  // a timer operation and isn't the WakeOnly sentinel.  The App always
  // redraws on a wake-up (drawAll_ runs at the top of each
  // drainOnce_), so onPost is only needed when the caller wants to
  // do extra work with the value.
  onPost     { _onPost }
  onPost=(fn) { _onPost = fn }

  // ----- Run a child fiber to completion --------------------------
  //
  // Spawn `fn` in a fresh fiber, pump the App's event loop from the
  // run-fiber until the child completes, return whatever `fn`
  // returned. While the child awaits its operations, the App continues
  // dispatching input, ticks, and repaints from its run-fiber. Direct await
  // in a handler is also safe, but postpones UI events until it completes.
  //
  // Immediate and deferred failures propagate to the caller. The child is
  // cancelled when this scope exits early or the App/VM stops.
  // Caller MUST be the async run-fiber (i.e., this is sync-shaped code in
  // the App's run loop).  Modal calls (Alert.show, Confirm.show)
  // belong on the run-fiber side after this returns; the child fiber
  // shouldn't try to push modals (its drainOnce_ would yield the
  // child, not the App).
  runChild(fn) {
    if (!(fn is Fn)) Fiber.abort("App.runChild expects a function")
    if (!_running || _runMode != "async" || !Cleanup_.isCurrentScope_(_runFiber)) {
      Fiber.abort("App.runChild requires the active async App event fiber")
    }
    var result = null
    var failure = null
    var parked = false
    var target = _runFiber
    var body = Fiber.new { result = fn.call() }
    var child = Fiber.new {
      Cleanup_.try_(body)
      failure = body.error
      if (parked && _running && _runFiber == target) Wake.post(target, WakeOnly.instance)
    }
    return Cleanup_.run(Fn.new {
      child.call()
      parked = !child.isDone
      while (!child.isDone && _running) drainOnce_()
      if (!child.isDone) Fiber.abort("App stopped before child completed")
      if (failure != null) Fiber.abort(failure)
      return result
    }, Fn.new {
      parked = false
      if (!child.isDone) Cleanup_.abort_(child, "App stopped before child completed")
    })
  }

  // ----- Status overlay ------------------------------------------
  //
  // popStatus(message) — show a transient frame with the message
  // centred on screen.  Doesn't block input; the caller does
  // whatever work it wants and dismisses with popStatus(null).
  // Forces an immediate paint so the overlay shows up before the
  // caller's blocking work proceeds — runSync/run wouldn't otherwise
  // redraw until the next event arrives.
  popStatus(message) {
    if (message == null) {
      if (_status != null) _status.parent = null
      _status = null
      markAllDirty_()
    } else {
      if (_status != null) _status.parent = null
      var font = effectiveTheme.style("default").font
      _status = PopStatus.show(message, font == null ? 0 : font)
      _status.parent = this
    }
    drawAll_()
  }

  // ----- Focus hand-off ------------------------------------------
  //
  // Wrap picker calls while the picker VM owns the screen so the
  // App's foreground tree doesn't *also* draw as focused. Without
  // this, the picker's
  // pre-call save captures the App's panes in their focused colour
  // scheme, and the post-call restore re-paints them that way until
  // the next App-driven repaint — visually, two widgets are focused
  // at once.
  //
  //   app.releaseFocus()
  //   var picked = Host.pickFiles(...)
  //   app.restoreFocus()
  //
  // Idempotent on both sides — a second releaseFocus before
  // restoreFocus is a no-op, and restoreFocus without a prior
  // release is a no-op.  Operates on `modalTop` so a release while
  // a modal is up correctly defocuses the modal's leaf, not the
  // root's.  Forces an immediate paint so the unfocused state
  // lands on screen *before* the picker host's screen save.
  releaseFocus() {
    if (_released) return
    stopMouseRepeat_(null)
    _released = true
    var top = modalTop
    if (!(top is Container)) return
    _releasedFocus = top.focusedIndex
    top.focusedIndex = null
    markAllDirty_()
    drawAll_()
  }
  restoreFocus() {
    if (!_released) return
    var top = modalTop
    if (top is Container) top.focusedIndex = _releasedFocus
    _released      = false
    _releasedFocus = null
    markAllDirty_()
    drawAll_()
  }

  // Drop the applied-state cache so the next draw reasserts the cursor
  // requested by the focused widget.  Host operations can change conio's
  // cursor behind the App's back, and modal transitions are a natural point
  // to restore ownership before painting the new foreground widget.
  invalidateCursorState() {
    _cursorShape = null
    _cursorAttr = null
  }
  cursorShapeCache_ { _cursorShape }

  // ----- Context help (F1) ---------------------------------------
  //
  // Walk from the foreground widget tree's focused leaf up through
  // its parent chain until we hit a Widget with helpText set, then
  // pop a Help dialog with that text.  No-op if nothing in the
  // chain has help.
  showHelp() {
    var found = helpText
    if (found != null) Help.show(this, "Help", found)
  }

  helpText {
    var w = focusedLeaf_
    while (w is Widget) {
      var text = w.helpText
      if (text != null) return text == "" ? null : text
      w = w.parent
    }
    return null
  }

  helpAvailable { helpText != null }

  // Key hints use the same nearest-focused-widget inheritance as help.
  // Ambient footer/status widgets query this; they do not own screen state.
  keyHints {
    var w = focusedLeaf_
    while (w is Widget) {
      if (w.keyHints != null) return w.keyHints
      w = w.parent
    }
    return null
  }

  focusedLeaf_ {
    var w = modalTop
    while (w is Container) {
      var child = w.focusedChild
      // A hidden or reparented control cannot supply this dialog's context.
      if (child == null || !child.visible || child.parent != w) break
      w = child
    }
    return w
  }

  // Synchronous claim decision — runs in the C dispatch fiber via
  // the claim handler installed by run().  No widget handlers, no
  // yields; queries App state only.  Modal up consumes everything;
  // otherwise the App claims input only when a widget is focused.
  // Mouse additionally requires a hit on the visible tree, with
  // drag-start always consumed because the App owns the rectangular-
  // select hand-off.  Falls through (returns false) for the
  // no-focused-widget case so an xeyes-style App can sit on screen
  // without intercepting events.
  shouldConsume_(ev) {
    if (ev is KeyEvent && ev.shortcut_ == Key.quit) return true
    if (_modalStack.count > 0) return true
    if (_root.focusedChild == null) return false
    if (ev is KeyEvent || ev is PhysicalKeyEvent) return true
    if (ev is MouseEvent) {
      if (ev.event == Mouse.button1DragStart) return true
      return _root.hitTest(ev.startX, ev.startY) != null
    }
    return false
  }

  // Dispatch entries — public so tests (and external pumps) can
  // drive them directly.

  // Key flow:
  //   1. modalTop.handle(ke) — focused-leaf-first via Container.
  //   2. App keymap lookup on the key/modifier pair.
  //   3. Otherwise drop.
  dispatchPhysical_(event) {
    var shortcut = Key.physicalShortcut_(event)
    if (shortcut < 0) return false
    var fn = _keymap[shortcut]
    if (fn == null) return false
    fn.call(event)
    return true
  }

  dispatchKey_(ke) {
    if (ke.shortcut_ == Key.quit) return dispatchQuit_()
    if (modalTop.handle(ke)) return true
    if (ke.shortcut_ == Key.backspace) {
      var escape = KeyEvent.new(Key.escape)
      if (modalTop.handle(escape)) return true
      var escapeFn = _keymap[Key.escape]
      if (escapeFn != null) {
        escapeFn.call(escape)
        return true
      }
      return false
    }
    var fn = _keymap[ke.shortcut_]
    if (fn != null) {
      fn.call(ke)
      return true
    }
    return false
  }

  // Key.quit is a sticky host termination request, not an ordinary
  // command.  Give the top modal its normal Escape cleanup path, then pop
  // it if it refused to close.  The next pump iteration unwinds the next
  // modal or quits the App.  Widgets explicitly marked atExit keep running
  // while the request remains latched.
  dispatchQuit_() {
    var top = modalTop
    if (top.atExit) return true
    if (_modalStack.count == 0) {
      quit()
      return true
    }
    top.handle(KeyEvent.new(Key.escape))
    if (_modalStack.count > 0 && _modalStack[-1] == top) popModal()
    return true
  }

  // Mouse flow:
  //   1. modalTop.hitTest(x, y) — deepest child covering the point.
  //      Containers descend; the last-added child wins ties.
  //   2. The hit widget gets handle(me).  No bubble — mouse events
  //      that miss the visible widget tree just drop, EXCEPT that
  //      a button-1 drag-start with no taker hands off to the C-side
  //      `mousedrag` selector so the user gets the standard SyncTERM
  //      rectangle / line-copy UI even while a Wren App is up.
  //
  //   mousedrag is synchronous — it spins on getch/getmouse until the
  //   user releases (the release event fires its `default` arm which
  //   copies the selection and returns).  conio preserves `startx/y`
  //   across drag events so we don't have to ungetmouse the start —
  //   doing so would actually feed BUTTON_1_DRAG_START to mousedrag's
  //   `default` arm and exit on iteration 1 with an empty selection.
  //
  //   `_dragHandedOff` is a defensive belt: if a stray DRAG_END or
  //   release ever leaks into Wren's queue after mousedrag returned
  //   (e.g. backend race), we silently absorb it instead of dropping
  //   it on a widget that isn't expecting it.
  dispatchMouse_(me) {
    if (_dragHandedOff &&
        (me.event == Mouse.button1DragEnd ||
         me.event == Mouse.button1Release)) {
      _dragHandedOff = false
      return true
    }
    var top = modalTop
    var outside = false
    var hit = null
    if (top is Container) {
      hit = top.hitTest(me.startX, me.startY)
      outside = hit == null
      if (hit != null && hit.handle(me)) return true
    } else if (top.hit(me.startX, me.startY)) {
      hit = top
      if (top.handle(me)) return true
    } else {
      outside = true
    }
    if (_modalStack.count == 0 && _onUnhandledMouse != null &&
        _onUnhandledMouse.call(me, hit)) return true
    if (outside && _modalStack.count > 0 &&
        top.closesOnOutsideClick(me.event)) {
      dispatchKey_(KeyEvent.new(Key.escape))
      return true
    }
    // UIFC text fields consume a right-click as paste.  Everywhere
    // else, an unconsumed right-click takes the Escape path.
    if (me.event == Mouse.button3Click) {
      dispatchKey_(KeyEvent.new(Key.escape))
      return true
    }
    if (me.event == Mouse.button1DragStart) {
      // Default to rectangular selection across widget chrome;
      // Alt at press time lets the user choose line selection.
      Input.mousedrag(true)
      _dragHandedOff = true
      return true
    }
    return false
  }

  // Run one event dispatch in a child fiber so an abort from a
  // synchronous UI handler does not unwind runSync() and return control
  // to the application.  The optional onError callback receives the
  // failed Fiber; without one, App records the error and trace itself.
  dispatchSync_(ev) {
    var modalsBefore = []
    for (modal in _modalStack) modalsBefore.add(modal)
    var quitTop = null
    if (ev is KeyEvent && ev.shortcut_ == Key.quit &&
        _modalStack.count > 0 && !modalTop.atExit) {
      quitTop = modalTop
    }
    var f = Fiber.new {
      if (ev is KeyEvent) dispatchKey_(ev)
      if (ev is PhysicalKeyEvent) dispatchPhysical_(ev)
      if (ev is MouseEvent) dispatchMouse_(ev)
    }
    f.try()
    // An abort in the modal's Escape cleanup prevents dispatchQuit_ from
    // reaching its forced pop.  Complete that one-frame unwind here so the
    // sticky request cannot retry the same broken handler forever.
    if (quitTop != null && _modalStack.count > 0 &&
        _modalStack[-1] == quitTop) popModal()
    if (f.error == null) return true
    discardFailedModalFrames_(modalsBefore)
    if (_onError != null) {
      _onError.call(f)
    } else {
      if (f.error is ScreenError) Fiber.abort(f.error)
      System.print("UI handler error: " + f.error)
      REPL.printTrace_(f)
    }
    markAllDirty_()
    return false
  }

  // A failed handler can abort out of app.modal() after pushing its pane,
  // leaving no live call frame to remove it.  Keep the common pre-dispatch
  // stack prefix and discard only newer/replacement frames.  Modals which
  // the handler successfully dismissed before aborting stay dismissed.
  discardFailedModalFrames_(before) {
    var common = 0
    var limit = before.count.min(_modalStack.count)
    while (common < limit && before[common] == _modalStack[common]) {
      common = common + 1
    }
    while (_modalStack.count > common) popModal()
  }

  // Internal: ensure a screen-sized backbuffer Surface, draw widgets
  // into their own Surfaces, composite each into the App's Surface,
  // then blit the App's Surface to the screen with a single putRect.
  // Order: root first, then modals top-down so the foreground wins
  // the final paint.
  drawAll_() {
    // Effective height excludes the SyncTERM status row when one is
    // present (statusDisplay > 0 = either the indicator bar or a
    // host-owned status_sub).  Without this, the App's surface and
    // its periodic blit would paint over the status row's contents
    // on every repaint, fighting with the C-side update_status path
    // and producing visible flicker on the transfer arrows / log
    // indicators.
    var sw      = Screen.checked_(Screen.size)[0]
    var sh      = Screen.checked_(Screen.size)[1]
    var hideRow = CTerm.statusDisplay > 0
    if (hideRow) sh = sh - 1
    var resized = _surface == null || _surfaceSize == null ||
        _surfaceSize[0] != sw || _surfaceSize[1] != sh
    if (resized) {
      _surface     = Surface.new(sw, sh)
      _surfaceSize = [sw, sh]
      _backdrop    = null
    }
    // Snapshot whatever was on screen before our first paint and use
    // it as the canvas behind every subsequent frame.  Areas not
    // covered by widgets show that snapshot rather than a styled
    // fill — UIFC convention: dialogs sit "on top of" the screen
    // they came from.
    if (_backdrop == null) {
      _backdrop = Screen.checked_(Screen.readRect(1, 1, sw, sh))
    }
    if (_backdrop != null) _surface.putRect(_backdrop, 0, 0)

    layout_(sw, sh)
    // Composite root's children straight onto the App surface.  Root
    // has no chrome of its own — it's a passthrough container — so
    // skipping its draw() lets the backdrop show through the gaps
    // between children.
    for (c in _root.children) {
      if (!c.visible) continue
      var cs = c.draw()
      if (cs == null || c.bounds == null) continue
      var dx = c.bounds.x - 1
      var dy = c.bounds.y - 1
      _surface.putRect(cs, dx, dy)
      if (c.shadow) {
        Painter.shadow(_surface, dx, dy, c.bounds.w, c.bounds.h,
            c.effectiveTheme.style("shadow"))
      }
    }
    // Status overlay sits above the foreground widget tree but
    // *below* the modal stack — a "Working..." indicator is fine to
    // hide behind a dialog the user is actively working with.
    // popStatus(null) clears it.
    if (_status != null) {
      var ss = _status.draw()
      if (ss != null && _status.bounds != null) {
        var dx = _status.bounds.x - 1
        var dy = _status.bounds.y - 1
        _surface.putRect(ss, dx, dy)
        if (_status.shadow) {
          Painter.shadow(_surface, dx, dy, _status.bounds.w, _status.bounds.h,
              _status.effectiveTheme.style("shadow"))
        }
      }
    }
    for (m in _modalStack) {
      var ms = m.draw()
      if (ms != null && m.bounds != null) {
        var dx = m.bounds.x - 1
        var dy = m.bounds.y - 1
        _surface.putRect(ms, dx, dy)
        if (m.shadow) {
          Painter.shadow(_surface, dx, dy, m.bounds.w, m.bounds.h,
              m.effectiveTheme.style("shadow"))
        }
      }
    }
    Screen.checked_(Screen.putRect(_surface, 1, 1))
    // Park the hardware cursor wherever the foreground widget tree
    // wants it.  Putting this *after* the blit means the cursor lands
    // on top of the just-painted frame instead of where putRect last
    // happened to leave it.  Widgets that aren't text-input also flip
    // CustomCursor to "none" so backends that *can* hide it do — and
    // the position is still set so backends that can't show a sensible
    // cell instead of a stale one.
    var top = modalTop
    var cp  = top.cursorPos
    if (cp != null) Screen.checked_(Screen.window.setPosition(cp))
    var visible = top.cursorVisible
    var want = visible ? top.cursorShape : "none"
    if (want == null) want = "normal"
    var cursorAttr = visible ? top.cursorAttr : null
    var attrChanged = cursorAttr != _cursorAttr
    if (attrChanged && cursorAttr != null) Screen.checked_(Screen.setAttr(cursorAttr))
    if (want != _cursorShape || attrChanged) {
      // The saved state is for restoring on exit; using it here would
      // inherit whatever the parent app left the cursor at, which could
      // itself be hidden or have unrelated geometry.
      if (want == "solid") {
        Screen.checked_(Screen.checked_(CustomCursor.solid).apply())
      } else if (want == "normal") {
        Screen.checked_(Screen.checked_(CustomCursor.normal).apply())
      } else {
        Screen.checked_(Screen.checked_(CustomCursor.none).apply())
      }
      _cursorShape = want
    }
    _cursorAttr = cursorAttr
  }

  markAllDirty_() {
    _root.markTreeDirty_()
    if (_status != null) _status.markTreeDirty_()
    for (m in _modalStack) m.markTreeDirty_()
  }

  // One iteration of the event loop: paint, park, dispatch.  All
  // event handling lives in this fiber — the claim handler only
  // decides consumption and posts a wake; KeyEvent / MouseEvent
  // dispatch into the widget tree happens here, where handlers may
  // yield freely.  Used by run()'s outer loop and by modal()'s
  // nested pump.
  drainOnce_() {
    drawAll_()
    if (!_running) return
    if (_tickMs != null && _tickTimer == null) {
      var target = _runFiber
      var timer = Timer.after(_tickMs)
      _tickTimer = timer
      timer.then(Fn.new {|result|
        if (!timer.cancelled && _tickTimer == timer &&
            _runFiber == target && _running) Wake.post(target, AppTickWake.new(timer))
      })
    }
    var ev = Fiber.yield()
    if (ev is AppTickWake) {
      if (ev.timer == _tickTimer) {
        _tickTimer = null
        onTick_()
      }
      return
    }
    if (ev is PhysicalKeyEvent) {
      dispatchPhysical_(ev)
      return
    }
    if (ev is KeyEvent) {
      dispatchKey_(ev)
      return
    }
    if (ev is MouseEvent) {
      dispatchMouse_(ev)
      return
    }
    if (ev is MouseRepeatWake) {
      if (ev.generation == _mouseRepeatGeneration) serviceMouseRepeat_()
      return
    }
    // Posted via app.post() with a non-event value.  WakeOnly is
    // the no-payload "just repaint" signal (redraw is automatic at
    // the top of the next iteration); other values flow through
    // the optional onPost handler.
    if (ev != WakeOnly.instance && _onPost != null) _onPost.call(ev)
  }

  // Synchronous-mode drain: paint, block on Input.next(), dispatch.
  // No Fiber.yield — used by runSync and by modal() when invoked
  // inside a runSync context.
  drainOnceSync_() {
    drawAll_()
    if (!_running) return
    var wait = mouseRepeatWait_()
    var ev
    if (wait == null) {
      ev = Input.nextForWidget_(modalTop.atExit)
    } else {
      ev = Input.nextForWidget_(modalTop.atExit, wait)
    }
    if (ev == null) {
      dispatchMouseRepeatSync_()
    } else {
      dispatchSync_(ev)
    }
  }

  dispatchMouseRepeatSync_() {
    var modalsBefore = []
    for (modal in _modalStack) modalsBefore.add(modal)
    var f = Fiber.new { serviceMouseRepeat_() }
    f.try()
    if (f.error == null) return true
    stopMouseRepeat_(null)
    discardFailedModalFrames_(modalsBefore)
    if (_onError != null) {
      _onError.call(f)
    } else {
      if (f.error is ScreenError) Fiber.abort(f.error)
      System.print("UI handler error: " + f.error)
      REPL.printTrace_(f)
    }
    markAllDirty_()
    return false
  }

  // The run scope saves/restores the previous mouse mask. Replace it here
  // with exactly the events the UI uses (click, drag, paste, cancel, wheel).
  // Replacing rather than ORing matters: any events the
  // terminal had enabled for its own tracking would otherwise also
  // get queued during the App's run, which both adds dispatch noise
  // and changes how the terminal-side mouse-protocol parser sees
  // sequences (some events drive escape-sequence assembly).
  setupMouse_() {
    Input.mouseEvents = 0
    Input.enableMouseEvent(Mouse.button1Press)
    Input.enableMouseEvent(Mouse.button1Click)
    Input.enableMouseEvent(Mouse.button1DragStart)
    Input.enableMouseEvent(Mouse.button1DragMove)
    Input.enableMouseEvent(Mouse.button1DragEnd)
    Input.enableMouseEvent(Mouse.button2Click)
    Input.enableMouseEvent(Mouse.button3Click)
    Input.enableMouseEvent(Mouse.wheelUp)
    Input.enableMouseEvent(Mouse.wheelDown)
  }

  // Snapshot the cursor and text attribute on entry so both geometry
  // and bitmap-backend cursor color can be restored on exit.
  // _cursorShape is null so the first drawAll_ comparison always trips,
  // regardless of what the parent app or terminal had the cursor doing.
  setupCursor_() {
    _savedCursor = Screen.checked_(CustomCursor.current)
    _savedAttr = Screen.checked_(Screen.attr)
    _savedPosition = Screen.checked_(Screen.window.position)
    _cursorShape = null
    _cursorAttr = null
  }
  teardownCursor_() {
    var attr = _savedAttr
    var cursor = _savedCursor
    var position = _savedPosition
    _savedAttr = null
    _savedCursor = null
    _savedPosition = null
    _cursorAttr = null
    Screen.cleanup_([
      Fn.new {
        if (attr != null) Screen.checked_(Screen.setAttr(attr))
      },
      Fn.new {
        if (cursor != null) Screen.checked_(cursor.apply())
      },
      Fn.new {
        if (position != null) Screen.checked_(Screen.window.setPosition(position))
      }
    ])
  }

  run() { run_("async", null) }

  run_(mode, body) {
    if (_running || _runMode != null) Fiber.abort("App is already running")
    var savedMouse = Input.mouseEvents
    return Cleanup_.run(Fn.new {
      setupMouse_()
      setupCursor_()
      _runMode = mode
      _running = true
      _backdrop = null
      _tickTimer = null
      if (mode == "async") {
        _runFiber = Fiber.current
        // Claims only decide consumption and queue wakes. Widget work runs
        // here, inside the scope that restores state after an abort.
        _claim = Input.pushClaim(Fn.new {|ev|
          if (!shouldConsume_(ev)) return false
          Wake.post(_runFiber, ev)
          return true
        })
      }
      if (body != null) return body.call()
      while (_running) {
        if (mode == "sync") { drainOnceSync_() } else { drainOnce_() }
      }
    }, Fn.new { finishRun_(savedMouse) })
  }

  finishRun_(savedMouse) {
    _running = false
    stopMouseRepeat_(null)
    if (_tickTimer != null) _tickTimer.cancel()
    _tickTimer = null
    if (_claim != null) _claim.pop()
    _claim = null
    _runMode = null
    _backdrop = null
    _runFiber = null
    Screen.cleanup_([
      Fn.new { teardownCursor_() },
      Fn.new { Input.mouseEvents = savedMouse }
    ])
  }

  // Synchronous variant: blocks the VM on Input.next() instead of
  // parking a fiber.  Use when calling from a context where doterm
  // can't dispatch back to the App (e.g. the Wren console's REPL,
  // which itself runs inside a Hook.onKey handler that blocks the
  // main loop until it returns).  Trade-off: Timer.after and
  // Hook.every don't fire while runSync is in its inner loop, so
  // dynamic widgets that depend on ticks won't refresh.  Use the
  // async run() for long-lived UI sessions where doterm needs to
  // keep flowing.  App's internal held-mouse repeat uses the input
  // wait deadline directly and therefore remains available here.
  runSync() { run_("sync", null) }

  // A terminal shortcut can open a sequence of ordinary modal dialogs
  // without a root menu. The dialogs drive the event loop until body returns.
  runModalSync_(body) { run_("sync", body) }

  // Default tick is a no-op.  Subclasses or App users override to
  // refresh dynamic content (transfer progress, blinking cursor, …).
  onTick_() {}
}
