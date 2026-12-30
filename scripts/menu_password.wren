// SPDX-License-Identifier: BSD-2-Clause
// Only the trusted menu VM has the native store and directory bindings.
import "syncterm" for Host, Input, Key, KeyEvent, Screen, Text, WON, ConnType, IOErr
import "syncterm_menu" for Menu, MenuError
import "menu_ui" for MenuUi, ChoiceViewState
import "ui_app" for App
import "ui_popup" for Alert, Confirm, Popup

class PasswordManager {
  static title { "Password Manager" }
  static note_(app, message) {
    Alert.show(app, title, message)
    return null
  }

  static generatorHelp_ {
    return "# Generate Password\n\nChoose a length from 1 to 128 visible ASCII characters. The minimum counts must fit within that length. " +
        "Set a minimum to zero to allow a character group without requiring it. Disable excludes the entire group.\n\n" +
        "Symbol alphabet controls which punctuation marks can appear. Exclude removes individual characters from all groups.\n\n" +
        "Choose Generate to review a password before saving."
  }

  static storageHelp_ {
    return "# Password Storage\n\nPersonal List stores the password in the dialing directory. List encryption must be enabled to encrypt it there.\n\n" +
        "System Store keeps the password in the operating system's credential store. The entry saves a link to that credential."
  }

  static sessionHelp_ {
    return "# Session Password\n\nA session password lasts until you disconnect. Choose a personal entry to keep the password for future connections."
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
    return [16, 1, 1, 1, 1, "!@#$\%^&*-_=+", ""]
  }

  static generate_(app, p, sys, name, temporary) {
    if (!temporary && Menu.settings.requireSystemPasswords && ref_(p, sys) == "" &&
        byEntry_(p) && name == "") return note_(app, "Name the entry before saving a password.")
    var r = rules_()
    var labels = ["Length", "Uppercase", "Lowercase", "Digits", "Symbols",
        "Symbol alphabet", "Exclude"]
    var selected = 0
    var view = ChoiceViewState.new()
    while (!Host.exitRequested_) {
      var rows = ["Generate"]
      for (i in 0..6) {
        var value = r[i]
        if (i >= 1 && i <= 4) value = value < 0 ? "Off" : "Minimum %(value)"
        rows.add(MenuUi.settingsLine(labels[i], value))
      }
      var saved = null
      selected = MenuUi.menu(app, "Generate Password", rows, selected, generatorHelp_, Fn.new {|index|
        if (index == 0) {
          saved = preview_(app, p, sys, name, temporary, r)
        } else {
          editRule_(app, r, index - 1, labels[index - 1])
        }
      }, view, MenuUi.settingsWidth(["Minimum 128"]))
      if (selected == null || saved != null) return saved
    }
  }

  static editRule_(app, r, i, label) {
    if (i > 4) {
      var text = MenuUi.prompt(app, "Generate Password", label, r[i], 94, false, generatorHelp_)
      if (text != null && text.bytes.count <= 94) r[i] = text
      return
    }
    var minimum = i == 0 ? 1 : 0
    while (!Host.exitRequested_) {
      if (i > 0) {
        var mode = MenuUi.choice(app, label, ["Set minimum", "Disable"], 0, generatorHelp_)
        if (mode == null) return
        if (mode == 1) {
          r[i] = -1
          return
        }
      }
      var value = MenuUi.integer(app, label, "Enter %(minimum) to 128",
          r[i].max(0), minimum, 128, generatorHelp_)
      if (value != null) r[i] = value
      if (value != null || i == 0) return
    }
  }

  // Null returns to the requirements, false cancels the generator.
  static preview_(app, p, sys, name, temporary, r) {
    var ref = temporary ? "" : ref_(p, sys)
    var replace = value_(p, sys) != "" || ref != ""
    var destination = ref == "" ? "to Personal List" : "to System Store"
    if (temporary) {
      destination = "for This Session"
    } else if (ref == "" && Menu.encryptionInfo.algorithm == 0) {
      destination = destination + " (unencrypted)"
    }
    var settings = Menu.settings
    var requireStore = !temporary && settings.requireSystemPasswords
    var offerStore = !temporary && ref == "" && (!byEntry_(p) || name != "")
    var reveal = false
    var password = null
    var action = null
    while (!Host.exitRequested_) {
      if (password == null) {
        password = Menu.generatePassword_(r[0], r[1], r[2], r[3], r[4], r[5], r[6])
        if (password is MenuError) {
          note_(app, password.message)
          break
        }
      }
      var preview = reveal ? password : "*" * r[0]
      var options = [["save", "Save " + destination], ["show", reveal ? "Hide" : "Reveal"],
          ["again", "Regenerate"], ["rules", "Requirements"], ["cancel", "Cancel"]]
      if (offerStore) {
        if (requireStore) options.removeAt(0)
        options.insert(requireStore || settings.preferSystemPasswords ? 0 : 1, ["store", "Save to System Store"])
      }
      action = MenuUi.messageChoice(app, "Generated Password", preview, options, action,
          "# Generated Password\n\nReveal shows the password on screen. Regenerate replaces this preview. Requirements returns to the generator settings. Only Save accepts the password.")
      if (action == "cancel") return false
      if (action == null || action == "rules") break
      if (action == "again") password = null
      if (action == "show") reveal = !reveal
      if (action == "save" || action == "store") {
        if (replace && !Confirm.show(app, "Replace the existing password?")) continue
        if (action == "store" || ref != "") {
          if (!store_(app, p, sys, "save", name, password)) continue
        } else {
          assign_(p, sys, password, "")
        }
        var rules = WON.serialize(r)
        if (!Host.safeMode && rules != Menu.passwordRules_) {
          var error = Menu.savePasswordRules_(rules)
          if (error != null) note_(app, error.message)
        }
        return true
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

  static byEntry_(p) {
    return p.addr == "" || account_(p) == "" ||
        [ConnType.modem, ConnType.dModem, ConnType.serial, ConnType.serialNoRts, ConnType.shell].contains(p.connType)
  }

  static context_(p, sys, name) {
    var field = sys && !system_(p) ? "System password" : "Password"
    if (byEntry_(p)) return "%(field) for SyncTERM entry %(name)"
    return "%(field) for %(account_(p))@%(p.addr):%(p.port)"
  }

  // Yield to other sessions without painting over the caller's screen.
  static request_(action, p, sys, ref, password, name) {
    return waitForSecret_(Menu.secretStart_(action, p, sys, ref, password, name))
  }

  static waitForSecret_(error) {
    if (error != null) return error
    var result = Menu.secretPoll_(false)
    while (result == null) {
      var ev = Input.nextForWidget_(false, 40)
      result = Menu.secretPoll_(Host.exitRequested_ || (ev is KeyEvent && ev.key == Key.escape))
    }
    return result
  }

  static select_(app, p, sys, create, name) {
    var matches = request_(0, p, sys, "", "", name)
    if (matches is MenuError) {
      if (matches.code == IOErr.cancelled) return null
      return note_(app, matches.message)
    }
    var rows = []
    for (i in 1...matches.count) rows.add([matches[i][0], matches[i][1]])
    if (create) rows.add(["", "Create a new credential"])
    if (rows.count == 0) return note_(app, "No matching system credentials.")
    var account = context_(p, sys, name)
    return MenuUi.choice(app, account, rows, null,
        "# System Credentials\n\n%(account)\n\nChoose a matching credential. Other entries or applications may share it. Escape leaves the current link unchanged.")
  }

  static enter_(app, p, sys, name) {
    var settings = Menu.settings
    var linked = ref_(p, sys) != ""
    var system = linked || settings.requireSystemPasswords
    if (!system) {
      var local = Menu.encryptionInfo.algorithm == 0 ? "Personal List (unencrypted)" : "Personal List"
      var choice = MenuUi.choice(app, "Save password to", [local, "System Store"],
          settings.preferSystemPasswords ? 1 : 0, storageHelp_)
      if (choice == null) return false
      system = choice == 1
    }
    var target = system ? "System Store" : "Personal List"
    var label = sys && !system_(p) ? "System Password" : "Password"
    var password = MenuUi.prompt(app, "Enter Password - " + target, label,
        "", 128, true, context_(p, sys, name) + "\n\n" + storageHelp_)
    if (password == null || password == "") return false
    if (password.bytes.count > 128) return note_(app, "Passwords can use at most 128 bytes.")
    if (system) return store_(app, p, sys, "save", name, password)
    assign_(p, sys, password, "")
    return true
  }

  static transfer_(app, p, sys, action, name) {
    var value = value_(p, sys)
    var ref = ref_(p, sys)
    if (action == "import" && Menu.settings.requireSystemPasswords) return false
    if (action == "unlink") {
      if (ref == "" || !Confirm.show(app,
          "Use the local value and leave the system credential untouched?")) return false
      assign_(p, sys, value, "")
      return true
    }
    if (action == "generate") return generate_(app, p, sys, name, false)
    if (action == "enter") return enter_(app, p, sys, name)
    if (action == "export" && value == "") {
      note_(app, "There is no local password to export.")
      return false
    }
    return store_(app, p, sys, action, name, value)
  }

  static store_(app, p, sys, action, name, value) {
    var write = action == "export" || action == "save"
    var ref = ref_(p, sys)
    var choose = action == "link" || ref == ""
    while (!Host.exitRequested_) {
      if (choose) ref = select_(app, p, sys, write, name)
      if (ref == null) return false
      if (write && ref != "") {
        if (Confirm.show(app,
            "Update this system credential? Other applications or entries may share it.\n" +
            context_(p, sys, name))) break
      } else if (action == "import") {
        var warning = Menu.encryptionInfo.algorithm == 0 ? " The list is unencrypted." : ""
        if (Confirm.show(app, "Copy this password to the personal list?%(warning) " +
            "This replaces any local value.\n" + context_(p, sys, name))) break
      } else {
        break
      }
      if (!choose) return false
    }
    if (Host.exitRequested_) return false
    var result = request_(write ? 2 : 1, p, sys, ref, write ? value : "", name)
    if (result is MenuError) {
      if (result.code != IOErr.cancelled) note_(app, result.message)
      return false
    }
    if (write) ref = result[1][0]
    if (action == "import") {
      assign_(p, sys, result[0], "")
    } else {
      assign_(p, sys, action == "save" ? "" : value_(p, sys), ref)
    }
    return true
  }

  static show_(app, p, sys, name) {
    var value = value_(p, sys)
    var ref = ref_(p, sys)
    if (ref == "" && value == "") {
      ref = select_(app, p, sys, false, name)
      if (ref == null) return
    }
    if (ref != "") {
      var result = request_(1, p, sys, ref, "", name)
      if (result is MenuError) {
        if (result.code != IOErr.cancelled) note_(app, result.message)
        return
      }
      value = result[0]
    }
    reveal_(app, value)
  }

  static reveal_(app, value) {
    // Break long passwords at cell boundaries before the popup's word
    // wrapper can discard spaces. Restore the covered screen on dismissal.
    var font = Popup.appMessageFont_(app)
    var width = (Screen.checked_(Screen.size)[0] - 8).max(1)
    var lines = []
    var line = ""
    for (cluster in Text.graphemes(value)) {
      if (Screen.checked_(Screen.textWidth(line + cluster, font)) > width) {
        lines.add(line)
        line = ""
      }
      line = line + cluster
    }
    lines.add(line)
    MenuUi.messageChoice(app, "Current Password", lines.join("\n"), ["Hide"], 0, null)
    app.drawAll_()
  }

  static manage_(app, p, generate, name) {
    if (p.connType == ConnType.mqtt) return false
    var sys = system_(p)
    if (generate) return transfer_(app, p, sys, "generate", name)
    var fields = roles_(p)
    if (fields.count == 1) return manageField_(app, p, fields[0], name)
    var which = 0
    while (!Host.exitRequested_) {
      var saved = false
      which = MenuUi.menu(app, byEntry_(p) ? name : p.addr,
          ["Password", "System Password"], which,
          "# Password Fields\n\nPassword is the login password. System Password is the extra response sent after it during auto-login.", Fn.new {|index|
        saved = manageField_(app, p, fields[index], name)
      })
      if (saved || which == null) return saved
    }
    return false
  }

  static manageField_(app, p, sys, name) {
    var ref = ref_(p, sys)
    var local = value_(p, sys) != ""
    var source = ref != "" ? "System store" : local ? "Personal list" : "None"
    var rows = [["generate", "Generate Password"], ["show", "Show Current Password"],
        ["link", "Link System Credential"]]
    if (!Menu.settings.requireSystemPasswords) rows.add(["import", "Import to Personal List"])
    if (local) rows.add(["export", "Export to System Store"])
    if (ref != "") rows.add(["unlink", "Unlink System Credential"])
    rows.add(["enter", "Enter Password"])
    var action = null
    var view = ChoiceViewState.new()
    var heading = context_(p, sys, name) + " (Source: %(source))"
    while (!Host.exitRequested_) {
      var changed = false
      action = MenuUi.menu(app, heading, rows, action,
          "# Manage Entry\n\n%(heading)\n\nEnter or generate a password, or show the current value on screen.\n\n" +
          "Link uses a system credential. Unlink keeps the credential and returns to the local value. " +
          "Import copies a value to the personal list. Export stores a copy in the system store and links it.", Fn.new {|picked|
        if (picked == "show") {
          show_(app, p, sys, name)
        } else {
          changed = transfer_(app, p, sys, picked, name)
        }
      }, view)
      if (changed) return true
      if (action == null) break
    }
    return false
  }

  static resolve_(p, name) {
    for (sys in [false, true]) {
      var ref = ref_(p, sys)
      if (ref == "") continue
      while (true) {
        var result = request_(1, p, sys, ref, "", name)
        if (!(result is MenuError)) {
          assign_(p, sys, result[0], ref)
          break
        }
        var choice = MenuUi.choiceStandalone(title, context_(p, sys, name) + "\n" + result.message,
            ["Cancel", "Retry", "Enter for this session"], 0,
            "# Password Unavailable\n\nRetry reads the linked credential again. Enter for this session uses a temporary password and keeps the saved link.")
        if (choice == null || choice == 0) return null
        if (choice == 2) {
          var text = MenuUi.promptStandalone(title, context_(p, sys, name), "", 128, true, sessionHelp_)
          if (text == null || text == "" || text.bytes.count > 128) return null
          assign_(p, sys, text, ref)
          break
        }
      }
    }
    return [p, ""]
  }

  static roles_(p) {
    if (p.connType == ConnType.mqtt) return []
    return system_(p) || p.connType == ConnType.mbbsGhost ? [true] : [false, true]
  }

  static clear_(app, store) {
    if (!Confirm.show(app, "Delete only local copies that match their linked system credentials? " +
        "Unverified passwords, defaults, links and system credentials will remain.")) return false
    var verified = []
    var skipped = []
    var defaults = Menu.defaults
    if (defaults.syspass != "" || (defaults.password != "" &&
        ![ConnType.sshNoAuth, ConnType.mbbsGhost].contains(defaults.connType))) skipped.add("Connection defaults")
    for (entry in Menu.entries) {
      if (Host.exitRequested_) return false
      if (entry.readOnly || entry.id < 0) continue
      var p = entry.profile
      if (p.connType == ConnType.mqtt && (p.password != "" || p.syspass != "")) skipped.add(entry.name + " (MQTT)")
      for (sys in roles_(p)) {
        var value = value_(p, sys)
        if (value == "") continue
        var ref = ref_(p, sys)
        var result = ref == "" ? null : store.request_(1, p, sys, ref, "", entry.name)
        if (result is MenuError && result.code == IOErr.cancelled) return false
        if (result is List && result[0] == value) {
          verified.add([entry, sys, result[0]])
        } else {
          var reason = ref == "" ? "No link" : result is MenuError ? "Unavailable" : "Password differs"
          skipped.add(entry.name + (sys && !system_(p) ? " (system)" : "") + " - " + reason)
        }
      }
    }
    if (Host.exitRequested_) return false
    if (verified.count > 0) {
      var error = Menu.clearPasswords_(verified)
      if (error != null) return note_(app, error.message)
    }
    var message = verified.count == 1 ? "Deleted 1 verified local copy." : "Deleted %(verified.count) verified local copies."
    if (skipped.count == 0) {
      note_(app, message)
    } else {
      MenuUi.choice(app, message + " Kept the following items.", skipped, 0)
    }
    return verified.count > 0
  }

  // Only individual exports can select or overwrite a shared credential.
  static exportAll_(app, entries, store) {
    if (!Confirm.show(app, "Export all local passwords to the system store? " +
        "Keep local copies and leave existing credentials unchanged.")) return null
    var report = []
    var exported = 0
    var stopped = false
    for (entry in entries) {
      if (Host.exitRequested_) return exported > 0
      var p = entry.profile.copy()
      var pending = []
      for (sys in roles_(p)) {
        var value = value_(p, sys)
        if (value == "") continue
        var label = entry.name + (sys && !system_(p) ? " (system)" : "")
        var ref = ref_(p, sys)
        var result = store.request_(ref == "" ? 0 : 1, p, sys, ref, "", entry.name)
        if (!(result is MenuError)) {
          if (ref != "") {
            report.add(label + (result[0] == value ? ": Already exported" : ": Linked password differs"))
            continue
          }
          if (result.count > 1) {
            report.add(label + ": Existing match, export individually")
            continue
          }
          result = store.request_(2, p, sys, "", value, entry.name)
        }
        if (result is MenuError) {
          report.add(label + ": " + result.message)
          if ([IOErr.cancelled, IOErr.notSupported, IOErr.notConnected].contains(result.code)) {
            stopped = true
            break
          }
          continue
        }
        assign_(p, sys, value, result[1][0])
        pending.add(label)
      }
      if (pending.count > 0) {
        var error = entry.saveDraft(p, entry.name, entry.sortOrder)
        if (error == null) exported = exported + pending.count
        for (label in pending) {
          report.add(label + (error == null ? ": Exported" : ": Stored, link failed. " + error.message))
        }
      }
      if (stopped) break
    }
    if (report.count == 0) return note_(app, "No local passwords to export.")
    var summary = exported == 1 ? "1 password exported." : "%(exported) passwords exported."
    if (stopped) summary = "Export stopped. " + summary
    if (!Host.exitRequested_ && MenuUi.choice(app, summary, report, 0) == null) return null
    return exported > 0
  }

  static settings(app) {
    if (Host.safeMode) return note_(app, "The directory is read-only in safe mode.")
    var operations = [[0, "Manage Entry"], [2, "Export to System Store"],
        [3, "Delete Verified Personal Passwords"]]
    if (!Menu.settings.requireSystemPasswords) operations.insert(1, [1, "Import from System Store"])
    var operation = 0
    var view = ChoiceViewState.new()
    while (!Host.exitRequested_) {
      var result = null
      operation = MenuUi.menu(app, title, operations, operation,
          "# Password Manager\n\nManage Entry changes one entry at a time. Import and Export can copy passwords for one entry or the whole list.\n\n" +
          "Export keeps local copies. Delete Verified Personal Passwords removes a local copy only when it matches its linked system credential.", Fn.new {|picked|
        if (picked == 3) {
          if (clear_(app, PasswordManager)) result = true
        } else {
          result = selectEntries_(app, picked)
        }
      }, view)
      if (result != null) return result
      if (operation == null) break
    }
    return false
  }

  static selectEntries_(app, operation) {
    var entries = Menu.entries.where {|e| !e.readOnly && e.id >= 0 && e.profile.connType != ConnType.mqtt }.toList
    if (entries.count == 0) return note_(app, "No saved personal entries.")
    var choices = entries.map {|e| [e, e.name] }.toList
    if (operation != 0) choices.insert(0, ["all", "All Personal Entries"])
    var selected = null
    var view = ChoiceViewState.new()
    while (!Host.exitRequested_) {
      var result = null
      selected = MenuUi.menu(app, "Select entries", choices, selected,
          "# Select Entries\n\nChoose a personal directory entry. For transfers, All Personal Entries applies the selected operation to every eligible entry.", Fn.new {|entry|
        if (operation == 0) {
          var p = entry.profile.copy()
          if (!manage_(app, p, false, entry.name)) return
          var error = entry.saveDraft(p, entry.name, entry.sortOrder)
          if (error == null) {
            result = true
          } else {
            note_(app, error.message)
          }
        } else if (operation == 2 && entry == "all") {
          result = exportAll_(app, entries, PasswordManager)
        } else {
          result = transferEntries_(app, entry == "all" ? entries : [entry], operation == 1 ? "import" : "export")
        }
      }, view)
      if (result != null || selected == null) return result
    }
  }

  static transferEntries_(app, entries, action) {
    var report = []
    var saved = 0
    for (entry in entries) {
      if (Host.exitRequested_) return saved > 0
      var p = entry.profile.copy()
      var changed = false
      for (sys in roles_(p)) {
        if (action == "export" && value_(p, sys) == "") continue
        if (action == "import" && ref_(p, sys) == "" && sys && !system_(p)) continue
        if (transfer_(app, p, sys, action, entry.name)) {
          changed = true
        } else if (entries.count == 1) {
          break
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
      } else if (entries.count == 1) {
        return null
      }
      report.add(entry.name + ": " + result)
    }
    if (MenuUi.choice(app, "%(saved) of %(entries.count) entries saved.", report, 0) == null) return null
    return saved > 0
  }

  static current(p, name, source, generate) {
    var app = App.new()
    return app.runModalSync_(Fn.new { current_(app, p, name, source, generate) })
  }

  static current_(app, p, name, source, generate) {
    var entry = null
    var temporary = Host.safeMode
    if (!temporary && source == "copy") {
      var choice = MenuUi.choice(app, "This read-only listing has a personal copy.",
          ["Save to personal copy", "Session only", "Cancel"], 0, sessionHelp_)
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
        return note_(app, "The entry changed. Reconnect before changing this password.")
      }
    } else if (!temporary) {
      var choice = MenuUi.choice(app, "This connection has no editable personal entry.",
          ["Save a personal entry", "Session only", "Cancel"], 0, sessionHelp_)
      if (choice == null || choice == 2) return null
      temporary = choice == 1
      if (!temporary) {
        name = MenuUi.prompt(app, title, "Personal entry name", name, 30, false,
            "# Personal Entry Name\n\nChoose a unique name for the new connection in your personal dialing directory.")
        if (name == null) return null
        if (!Menu.nameAvailable(name)) return note_(app, "Choose a unique personal entry name.")
      }
    }
    if (temporary) {
      var sys = system_(p)
      if (!generate && value_(p, sys) != "") {
        while (!Host.exitRequested_) {
          var choice = MenuUi.menu(app, "This session only", ["Generate Password", "Show Current Password"], 0, sessionHelp_)
          if (choice == null) return null
          if (choice == 0) break
          reveal_(app, value_(p, sys))
        }
      }
      if (!generate_(app, p, sys, name, true)) return null
      return [p, ""]
    }
    var draft = entry == null ? p.copy() : entry.profile.copy()
    if (!manage_(app, draft, generate, name)) return null
    var error = null
    if (entry == null) {
      error = Menu.createFromProfile(name, draft, 2147483647)
    } else {
      error = entry.saveDraft(draft, name, entry.sortOrder)
    }
    if (error is MenuError) return note_(app, error.message)
    var result = resolve_(draft, name)
    if (result != null) result[1] = name
    return result
  }
}
