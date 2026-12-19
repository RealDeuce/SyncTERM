// SPDX-License-Identifier: BSD-2-Clause
// Only the trusted menu VM has the native store and directory bindings.
import "syncterm" for Host, Input, Key, KeyEvent, Screen, WON, ConnType, IOErr
import "syncterm_menu" for Menu, MenuError
import "menu_ui" for MenuUi
import "ui_app" for App
import "ui_popup" for Alert, Popup

class PasswordManager {
  static title { "Password Manager" }
  static note_(message) {
    MenuUi.alertStandalone(title, message)
    return null
  }

  static choose_(message, options) {
    return MenuUi.choiceStandalone(title, message, options, 0)
  }

  static rules_() {
    var r = WON.deserialize(Menu.passwordRules_)
    if (r is List && r.count == 7 && r[5] is String && r[6] is String &&
        r[5].bytes.count <= 94 && r[6].bytes.count <= 94) {
      var valid = true
      for (i in 0..4) {
        if (!(r[i] is Num) || !r[i].isInteger || r[i] > 128 ||
            r[i] < (i == 0 ? 1 : -1)) valid = false
      }
      if (valid) return r
    }
    return [16, 1, 1, 1, -1, "!@#$\%^&*-_=+", ""]
  }

  static generate_(replace, destination, offerStore) {
    var r = rules_()
    var labels = ["Length", "Uppercase", "Lowercase", "Digits", "Symbols",
        "Symbol alphabet", "Exclude"]
    var selected = 0
    while (true) {
      var rows = ["Generate"]
      for (i in 0..6) {
        var value = r[i]
        if (i >= 1 && i <= 4) value = value < 0 ? "Off" : "Minimum %(value)"
        rows.add("%(labels[i]): %(value)")
      }
      rows.add("Cancel")
      selected = MenuUi.choiceStandalone("Generate Password",
          "Use visible ASCII characters. A minimum of zero allows a class without requiring it.",
          rows, selected)
      if (selected == null || selected == 8) return null
      if (selected > 0) {
        var i = selected - 1
        if (i > 4) {
          var text = MenuUi.promptStandalone("Generate Password", labels[i], r[i], 94, false)
          if (text != null && text.bytes.count <= 94) r[i] = text
          continue
        }
        if (i > 0) {
          var mode = MenuUi.choiceStandalone(labels[i], ["Set minimum", "Disable"], 0)
          if (mode == null) continue
          if (mode == 1) {
            r[i] = -1
            continue
          }
        }
        var min = i == 0 ? 1 : 0
        var input = MenuUi.promptStandalone(labels[i], "Enter %(min) to 128",
            r[i].max(0).toString, 3, false)
        if (input == null) continue
        var n = Num.fromString(input)
        if (n is Num && n.isInteger && n >= min && n <= 128) {
          r[i] = n
        } else {
          note_("Enter a whole number from %(min) to 128.")
        }
        continue
      }
      var reveal = false
      var password = null
      while (true) {
        if (password == null) {
          password = Menu.generatePassword_(r[0], r[1], r[2], r[3], r[4], r[5], r[6])
          if (password is MenuError) {
            note_(password.message)
            break
          }
        }
        var preview = reveal ? password : "*" * r[0]
        var options = [["save", "Save " + destination], ["show", reveal ? "Hide" : "Reveal"],
            ["again", "Regenerate"], ["rules", "Requirements"], ["cancel", "Cancel"]]
        if (offerStore) options.insert(1, ["store", "Save to System Store"])
        var action = MenuUi.choiceStandalone("Generated Password", preview, options, null)
        if (action == null || action == "cancel") return null
        if (action == "rules") break
        if (action == "again") password = null
        if (action == "show") reveal = !reveal
        if (action == "save" || action == "store") {
          if (replace && !MenuUi.confirmStandalone(title, "Replace the existing password?")) continue
          var rules = WON.serialize(r)
          if (!Host.safeMode && rules != Menu.passwordRules_) {
            var error = Menu.savePasswordRules_(rules)
            if (error != null) note_(error.message)
          }
          return [password, action == "store"]
        }
      }
    }
  }

  static system_(p) { p.connType == ConnType.sshNoAuth }
  static account_(p) { system_(p) ? p.password : p.user }
  static value_(p, sys) { sys ? p.syspass : p.password }
  static ref_(p, sys) { sys ? p.systemPasswordRef : p.passwordRef }
  static assign_(p, sys, value, ref) {
    if (sys) {
      p.syspass = value
      p.systemPasswordRef = ref
    } else {
      p.password = value
      p.passwordRef = ref
    }
  }

  static context_(p, sys) {
    var field = sys && !system_(p) ? "System password" : "Password"
    return "%(field) for %(account_(p))@%(p.addr):%(p.port)"
  }

  // Wait in the menu console's timed input path so other sessions can run.
  static request_(action, p, sys, ref, password) {
    var error = Menu.secretStart_(action, p, sys, ref, password)
    if (error != null) return error
    var result = Menu.secretPoll_(false)
    if (result != null) return result
    var app = App.new()
    var message = "Waiting for the system password store. Escape cancels."
    var pane = Alert.new(title, message)
    pane.bounds = Popup.centeredTitledBounds_(title, message, 1, 24, false,
        Popup.appMessageFont_(app))
    app.pushModal(pane)
    app.drawAll_()
    while (result == null) {
      var ev = Input.nextForWidget_(false, 40)
      result = Menu.secretPoll_(Host.exitRequested_ || (ev is KeyEvent && ev.key == Key.escape))
    }
    return result
  }

  static select_(p, sys, create) {
    var matches = request_(0, p, sys, "", "")
    if (matches is MenuError) return note_(matches.message)
    var rows = []
    for (i in 1...matches.count) rows.add([matches[i][0], matches[i][1]])
    if (create) rows.add(["", "Create a new credential"])
    if (rows.count == 0) return note_("No matching system credentials.")
    return MenuUi.choiceStandalone(title, context_(p, sys), rows, null)
  }

  static transfer_(p, sys, action) {
    var value = value_(p, sys)
    var ref = ref_(p, sys)
    if (action == "unlink") {
      if (ref == "" || !MenuUi.confirmStandalone(title,
          "Use the local value and leave the system credential untouched?")) return false
      assign_(p, sys, value, "")
      return true
    }
    if (action == "generate") {
      var destination = ref == "" ? "to Personal List" : "to System Store"
      if (ref == "" && Menu.encryptionInfo.algorithm == 0) destination = destination + " (unencrypted)"
      var generated = generate_(value != "" || ref != "", destination,
          ref == "" && account_(p) != "" && ![7, 8, 9, 10].contains(p.connType))
      if (generated == null) return false
      value = generated[0]
      if (ref == "" && !generated[1]) {
        assign_(p, sys, value, "")
        return true
      }
    }
    var write = action == "export" || action == "generate"
    if (write && value == "") {
      note_("There is no local password to export.")
      return false
    }
    if (action == "link" || ref == "") ref = select_(p, sys, write)
    if (ref == null) return false
    if (write && ref != "" && !MenuUi.confirmStandalone(title,
        "Update this system credential? Other applications or entries may share it.\n" +
        context_(p, sys))) return false
    if (action == "import") {
      var warning = Menu.encryptionInfo.algorithm == 0 ? " The list is unencrypted." : ""
      if (!MenuUi.confirmStandalone(title, "Copy this password to the personal list?%(warning) " +
          "This replaces any local value.\n" + context_(p, sys))) return false
    }
    var result = request_(write ? 2 : 1, p, sys, ref, write ? value : "")
    if (result is MenuError) {
      note_(result.message)
      return false
    }
    if (write) ref = result[1][0]
    if (action == "import") {
      assign_(p, sys, result[0], "")
    } else {
      assign_(p, sys, action == "generate" ? "" : value_(p, sys), ref)
    }
    return true
  }

  static manage_(p, generate) {
    if (p.connType == ConnType.mqtt) return false
    var sys = system_(p)
    if (generate) return transfer_(p, sys, "generate")
    if (p.connType == ConnType.mbbsGhost) {
      sys = true
    } else if (!sys) {
      var which = choose_(p.addr, ["Password", "System Password"])
      if (which == null) return false
      sys = which == 1
    }
    var ref = ref_(p, sys)
    var local = value_(p, sys) != ""
    var source = ref != "" ? "System store" : local ? "Personal list" : "None"
    var rows = [["generate", "Generate Password"], ["link", "Link System Credential"],
        ["import", "Import to Personal List"]]
    if (local) rows.add(["export", "Export to System Store"])
    if (ref != "") rows.add(["unlink", "Unlink System Credential"])
    var action = MenuUi.choiceStandalone(title, context_(p, sys) + "\nSource: " + source, rows, null)
    if (action == null) return false
    return transfer_(p, sys, action)
  }

  static resolve_(p) {
    for (sys in [false, true]) {
      var ref = ref_(p, sys)
      if (ref == "") continue
      while (true) {
        var result = request_(1, p, sys, ref, "")
        if (!(result is MenuError)) {
          assign_(p, sys, result[0], ref)
          break
        }
        var choice = choose_(context_(p, sys) + "\n" + result.message,
            ["Cancel", "Retry", "Enter for this session"])
        if (choice == null || choice == 0) return null
        if (choice == 2) {
          var text = MenuUi.promptStandalone(title, context_(p, sys), "", 128, true)
          if (text == null || text == "" || text.bytes.count > 128) return null
          assign_(p, sys, text, ref)
          break
        }
      }
    }
    return [p, ""]
  }

  static overMenu(fn) {
    var saved = Screen.checked_(Screen.save())
    var child = Fiber.new(fn)
    var result = child.try()
    Screen.checked_(Screen.restore(saved))
    if (child.error != null) Fiber.abort(child.error)
    return result
  }

  static roles_(p) {
    if (p.connType == ConnType.mqtt) return []
    return system_(p) || p.connType == ConnType.mbbsGhost ? [true] : [false, true]
  }

  static clear_() {
    var missing = []
    var defaults = Menu.defaults
    if (defaults.password != "" || defaults.syspass != "") missing.add("Connection defaults")
    var total = 0
    for (entry in Menu.entries) {
      if (entry.readOnly) continue
      var p = entry.profile
      if (p.connType == ConnType.mqtt && (p.password != "" || p.syspass != "")) missing.add(entry.name + " (MQTT)")
      for (sys in roles_(p)) {
        if (value_(p, sys) == "") continue
        total = total + 1
        var ref = ref_(p, sys)
        var result = ref == "" ? null : request_(1, p, sys, ref, "")
        if (result is MenuError && result.code == IOErr.cancelled) return false
        if (!(result is List) || result[0] != value_(p, sys)) {
          missing.add(entry.name + (sys ? " (system)" : ""))
        }
      }
    }
    var warning = "Clear all local passwords, including defaults, MQTT passwords and hidden duplicates? " +
        "System credentials and links will remain. This cannot be undone.\n" +
        "Checked %(total) visible BBS passwords. Unverified entries or fields: %(missing.count)."
    if (missing.count > 0) warning = warning + "\n" + missing.take(10).join(", ")
    if (!MenuUi.confirmStandalone("Delete All Personal Passwords", warning)) return false
    var error = Menu.clearPasswords_()
    if (error != null) note_(error.message)
    return error == null
  }

  static settings() {
    if (Host.safeMode) return note_("The directory is read-only in safe mode.")
    var operation = choose_("Personal dialing list",
        ["Manage Entry", "Import from System Store", "Export to System Store",
         "Delete All Passwords from Personal List"])
    if (operation == null) return false
    if (operation == 3) return clear_()
    var entries = Menu.entries.where {|e| !e.readOnly && e.id >= 0 && e.profile.connType != ConnType.mqtt }.toList
    if (entries.count == 0) return note_("No saved personal entries.")
    var choices = entries.map {|e| [e, e.name] }.toList
    if (operation != 0) choices.insert(0, ["all", "All Personal Entries"])
    var selected = MenuUi.choiceStandalone(title, "Select entries", choices, null)
    if (selected == null) return false
    if (selected != "all") entries = [selected]
    var action = operation == 1 ? "import" : "export"
    var report = []
    var saved = 0
    for (entry in entries) {
      if (Host.exitRequested_) break
      var p = entry.profile.copy()
      var changed = false
      if (operation == 0) {
        changed = manage_(p, false)
      } else {
        for (sys in roles_(p)) {
          if (action == "export" && value_(p, sys) == "") continue
          if (action == "import" && ref_(p, sys) == "" && sys && !system_(p)) continue
          if (transfer_(p, sys, action)) changed = true
        }
      }
      var result = "Skipped"
      if (changed) {
        var error = entry.saveDraft(p, entry.name, entry.sortOrder)
        if (error == null) {
          saved = saved + 1
          result = "Saved"
        } else {
          result = error.message
        }
      }
      report.add(entry.name + ": " + result)
    }
    if (operation != 0 || saved == 0) {
      MenuUi.choiceStandalone(title, "%(saved) of %(entries.count) entries saved.", report, 0)
    }
    return saved > 0
  }

  static current(p, name, source, generate) {
    var entry = null
    var temporary = Host.safeMode
    if (!temporary && source == "copy") {
      var choice = choose_("This read-only listing has a personal copy.",
          ["Save to personal copy", "Session only", "Cancel"])
      if (choice == null || choice == 2) return null
      temporary = choice == 1
    }
    if (!temporary && source != "temporary") {
      for (candidate in Menu.entries) {
        if (!candidate.readOnly && candidate.name == name) entry = candidate
      }
      if (entry == null || entry.profile.connType != p.connType ||
          entry.profile.addr != p.addr || entry.profile.port != p.port ||
          account_(entry.profile) != account_(p)) {
        return note_("The entry changed. Reconnect before changing this password.")
      }
    } else if (!temporary) {
      var choice = choose_("This connection has no editable personal entry.",
          ["Save a personal entry", "Session only", "Cancel"])
      if (choice == null || choice == 2) return null
      temporary = choice == 1
      if (!temporary) {
        name = MenuUi.promptStandalone(title, "Personal entry name", name, 30, false)
        if (name == null) return null
        if (!Menu.nameAvailable(name)) return note_("Choose a unique personal entry name.")
      }
    }
    if (temporary) {
      var sys = system_(p)
      var generated = generate_(value_(p, sys) != "", "for This Session", false)
      if (generated == null) return null
      assign_(p, sys, generated[0], "")
      return [p, ""]
    }
    var draft = entry == null ? p.copy() : entry.profile.copy()
    if (!manage_(draft, generate)) return null
    var error = null
    if (entry == null) {
      error = Menu.createFromProfile(name, draft, 2147483647)
    } else {
      error = entry.saveDraft(draft, name, entry.sortOrder)
    }
    if (error is MenuError) return note_(error.message)
    var result = resolve_(draft)
    if (result != null) result[1] = name
    return result
  }
}
