import "syncterm" for FilePickerOptions, Host
import "syncterm_menu" for PackageManager
import "menu_ui" for ChoiceViewState, MenuUi
import "ui_popup" for Alert, Confirm
import "ui_help" for Help

class PackageMenu {
  static modeHelp_ {
    return "# Package Activation\n\nManual installs the package and makes its scripts available for individual BBS entries. " +
        "Auto also runs the package's declared startup scripts. Changes take effect on the next connection for session scripts and on restart for menu and picker scripts."
  }

  static call_(command, a, b, c) { PackageManager.request(command, a, b, c) }
  static call_(command) { call_(command, null, null, null) }

  static report_(app, result) {
    if (result is String) Alert.show(app, "Package Manager", result)
    return !(result is String)
  }

  static review_(app, title, lines) {
    if (lines.count == 0) return true
    var viewer = Help.new(title, lines.join("\n"))
    viewer.preformatted = true
    viewer.fitToScreen(72, 21)
    app.modal(viewer)
    return Confirm.show(app, "Continue with these changes?")
  }

  static install_(app, urls, automatic) { install_(app, urls, automatic, null) }

  static install_(app, urls, automatic, registry) {
    var summary = call_("plan", urls, automatic, null)
    if (!report_(app, summary)) return
    if (registry != null && registry.startsWith("http://")) summary.add("Registry source uses HTTP: " + registry)
    if (review_(app, "Review Package Changes", summary)) {
      if (report_(app, call_("apply"))) Alert.show(app, "Package Manager", "Package changes applied.")
    } else {
      call_("cancel")
    }
  }

  static registryEdit_(app, entry) {
    var oldName = entry == null ? "" : entry[0]
    var oldUrl = entry == null ? "" : entry[1]
    var name = MenuUi.prompt(app, "Registry", "Name", oldName, 255, false,
        "# Registry Name\n\nEnter a display name for this package source. Renaming a registry keeps its cached list.")
    if (name == null || name == "") return
    var url = MenuUi.prompt(app, "Registry", "Registry WON URL", oldUrl, 4096, false,
        "# Registry URL\n\nEnter the address of the registry index, for example https://example.org/registry.won. Use Refresh Registries to fetch the latest list.")
    if (url == null || url == "") return
    report_(app, call_("setRegistry", entry == null ? null : oldUrl, name, url))
  }

  static browse_(app, entry) {
    var data = call_("registry", entry[1], false, null)
    if (!report_(app, data)) return
    var rows = data[0]
    if (rows.count == 0) {
      Alert.show(app, entry[0], "This registry has no releases.")
      return
    }
    var categories = []
    var groups = {}
    for (row in rows) {
      var category = row[2]
      if (!groups.containsKey(category)) {
        groups[category] = []
        categories.add(category)
      }
      groups[category].add(row)
    }
    var view = ChoiceViewState.new()
    var selected = 0
    while (selected != null) {
      selected = MenuUi.menu(app, entry[0], categories, selected,
          "Select a category to see the releases in this registry. Packages without a category appear under Uncategorized.", Fn.new {|i|
        var category = categories[i]
        browseCategory_(app, category, groups[category], entry[1])
      }, view)
    }
  }

  static browseCategory_(app, category, rows, registry) {
    MenuUi.menu(app, category, rows.map {|row| row[0] }.toList, 0,
        "Select a package to choose its activation mode and review the release and any dependencies before installation.", Fn.new {|i|
      var mode = MenuUi.choice(app, "Install " + rows[i][0], ["Manual", "Auto"], 0, modeHelp_)
      if (mode != null) install_(app, [rows[i][1]], mode == 1, registry)
    })
  }

  static registries_(app) {
    while (true) {
      var data = call_("registries")
      if (!report_(app, data)) return
      var rows = data[0]
      var choices = rows.map {|row| row[0] }.toList
      choices.add("Add Registry")
      choices.add("Refresh Registries")
      var selected = MenuUi.menu(app, "Registries", choices, 0,
          "# Registries\n\nChoose a package source to browse, edit or remove. Add Registry saves another source. Refresh Registries updates the cached lists.", Fn.new {|index|
        if (index == rows.count) {
          registryEdit_(app, null)
        } else if (index == rows.count + 1) {
          var failures = []
          for (entry in rows) {
            var result = call_("registry", entry[1], true, null)
            if (result is String || result[1] != null) failures.add(entry[0])
          }
          if (failures.count > 0) Alert.show(app, "Refresh Registries", "Could not refresh " + failures.join(", "))
        } else {
          registryMenu_(app, rows[index])
        }
      })
      if (selected == null) return
    }
  }

  static registryMenu_(app, entry) {
    MenuUi.menu(app, entry[0], ["Browse Packages", "Edit Registry", "Remove Registry"], 0,
        "# Registry\n\n%(entry[1])\n\nBrowse the cached list or edit the name and URL. Removing the source leaves installed packages and their updates available.", Fn.new {|action|
      if (action == 0) browse_(app, entry)
      if (action == 1) registryEdit_(app, entry)
      if (action == 2 && Confirm.show(app, "Remove %(entry[0])?")) {
        report_(app, call_("setRegistry", entry[1], null, null))
      }
    })
  }

  static installed_(app) {
    var rows = call_("installed")
    if (!report_(app, rows)) return
    if (rows.count == 0) {
      Alert.show(app, "Installed Packages", "No packages are installed.")
      return
    }
    MenuUi.menu(app, "Installed Packages", rows.map {|row| row[0] }.toList, 0,
        "# Installed Packages\n\nChoose a package to switch activation mode or uninstall it. Uninstall keeps saved package data.", Fn.new {|index|
      installedMenu_(app, rows[index])
    })
  }

  static installedMenu_(app, entry) {
    var mode = entry[2] == "Manual" ? "Auto" : "Manual"
    var action = MenuUi.menu(app, entry[0], ["Switch to " + mode, "Uninstall"], 0,
        modeHelp_ + "\n\nUninstall keeps saved data. Remove any packages that depend on this one first.\n\n%(entry[1])")
    if (action == 0) {
      var events = call_("activation", entry[1], null, null)
      if (!report_(app, events)) return
      if (events.count > 0 && !review_(app, "Package Entry Points", events)) return
      if (Confirm.show(app, "Switch to %(mode)? Entry points change when their VM is next created.")) {
        report_(app, call_("mode", entry[1], mode == "Auto", null))
      }
    }
    if (action == 1 && Confirm.show(app, "Uninstall this package and keep its saved data?")) {
      report_(app, call_("remove", entry[1], null, null))
    }
  }

  static updates_(app) {
    var data = call_("updates")
    if (!report_(app, data)) return
    var rows = data[0]
    if (data[1] > 0) Alert.show(app, "Package Updates", "Some installed releases could not be checked.")
    if (rows.count == 0) {
      if (data[1] == 0) Alert.show(app, "Package Updates", "No updates available.")
      return
    }
    var choices = rows.map {|row| row[0] }.toList
    choices.add("Review all updates")
    var index = MenuUi.menu(app, "Package Updates", choices, 0,
        "# Package Updates\n\nSelect one update or review all newer versions together. You can cancel after reviewing the proposed changes.")
    if (index == null) return
    var urls = index == rows.count ? rows.map {|row| row[1] }.toList : [rows[index][1]]
    install_(app, urls, false)
  }

  static build_(app) {
    var file = Host.pickFile(null, "package.won", FilePickerOptions.fileMustExist, "Build Package ZIP")
    if (file == null || !report_(app, file)) return
    var files = call_("preview", file, null, null)
    if (!report_(app, files)) return
    var preview = [file.path]
    preview.addAll(files)
    if (!review_(app, "Build Package ZIP", preview)) return
    var result = call_("build", file, null, null)
    Alert.show(app, "Build Package ZIP", result)
  }

  static run(app) {
    var startup = ["Check at Startup (Off)", "Check at Startup (On)"]
    while (true) {
      var data = call_("registries")
      if (!report_(app, data)) return
      var selected = MenuUi.menu(app, "Package Manager", [
        "Registries", "Installed Packages", "Check for Updates", startup[data[1] ? 1 : 0], "Build ZIP"
      ], 0, "# Package Manager\n\nBrowse registries to install add-ons. Open Installed Packages to change how scripts start or to uninstall a package.\n\n" +
          "Check for Updates looks for newer versions now. Check at Startup repeats this check when SyncTERM starts.\n\n" +
          "Choose Build ZIP to create a ZIP from a local package.won manifest.", Fn.new {|choice|
        if (choice == 0) registries_(app)
        if (choice == 1) installed_(app)
        if (choice == 2) updates_(app)
        if (choice == 3) report_(app, call_("startup", !data[1], null, null))
        if (choice == 4) build_(app)
      }, null, MenuUi.choiceWidth(startup) + 4)
      if (selected == null) return
    }
  }
}
