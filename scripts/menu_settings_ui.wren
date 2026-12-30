import "syncterm" for Error, ConnType, IOErr
import "syncterm" for Screen
import "syncterm" for FilePickerOptions, Host, Key, KeyEvent, Input
import "menu_password" for PasswordManager
import "syncterm_menu" for Menu, MenuError, MenuEncryption, MenuFontSlot
import "menu_ui" for CascadingMenuList, ChoiceViewState, MenuUi
import "ui_style" for Theme
import "menu_bbs_editor" for BbsEditor
import "menu_theme_editor" for ThemeEditor
import "menu_packages" for PackageMenu
import "ui_popup" for Alert, Confirm, PopStatus, Popup
import "ui_help" for Help

class SettingsMenu {
  static directoryPassword { __directoryPassword }
  static passwordChanged { __passwordChanged }

  static itemHelp(value) {
    if (value == 0) return "Configure dialing directories downloaded from the web. Add a list URL, edit an existing source, or remove one."
    if (value == 1) return "Set the connection, terminal, and file defaults used when creating new directory entries."
    if (value == 2) return "Resize the directory display now. Startup Screen Mode sets the size for future launches."
    if (value == 3) return "Load custom character shapes into font slots so you can select them for individual BBS entries."
    if (value == 13) return "Generate passwords, link system credentials and manage local copies."
    if (value == 12) return "Browse registries, install and update packages, or build a release ZIP."
    if (value == 11) return "Run DOS programs. Type EXIT to return to Settings."
    if (value == 10) return "Install and remove Amiga font families for SkyPix. Select the initial font in the BBS entry."
    if (value == 4) return "Configure application behaviour, display, sound, hardware, web lists and directory settings."
    if (value == 17) return "Change borders, text, backgrounds and the selection highlight in the built-in Classic theme."
    if (value == 21) return "Show emoji in their own colours on graphical displays. Turning this off hides colour-only emoji from the picker and uses a box for missing glyphs."
    if (value == 5) return "Preview and select the user-interface theme. You can also create, edit, or browse themes online. Escape cancels the preview."
    if (value == 6) return "View the locations of SyncTERM's configuration files, dialing directories, fonts, and other data."
    if (value == 7) return "Check whether this build includes a feature or library before troubleshooting it."
    if (value == 9) return "Read the bundled software and font license notices."
    if (value == 8) return "Protect the personal dialing directory with a password, or change its encryption settings."
    return "Choose a settings category and press Enter to open it."
  }

  static groupRows_(title, connected) {
    if (title == "Appearance") {
      var rows = [[5, "Themes"], [17, "Classic Theme Colours"]]
      if (!Host.safeMode) rows.add([3, "Font Management"])
      if (!connected) rows.add([10, "Amiga Font Management"])
      rows.add([21, "Colour Emoji"])
      return rows
    }
    if (title == "Information") return [[6, "File Locations"], [7, "Build Options"], [9, "Licenses"]]
    return []
  }

  static groups { ["Appearance", "Information"] }

  // [action, label, opens a navigation menu]. The last field controls
  // both the marker and Right Arrow in the docked and modal lists.
  static rows(connected) {
    var rows = [[1, "Default Connection Settings", true], [4, "Program Settings", true]]
    if (!connected) rows.add([2, "Current Screen Mode", false])
    if (!groupRows_("Appearance", connected).isEmpty) rows.add(["Appearance", "Appearance", true])
    if (!connected) {
      rows.add([13, "Password Manager", !Host.safeMode])
      rows.add([12, "Package Manager", true])
      if (Menu.dosShellAvailable) rows.add([11, "DOS Shell", false])
    }
    if (!groupRows_("Information", connected).isEmpty) rows.add(["Information", "Information", true])
    return rows
  }

  static helpText(connected) {
    var text = "# SyncTERM Settings\n\n"
    for (row in rows(connected)) {
      var description = itemHelp(row[0])
      if (row[0] is String) {
        description = groupRows_(row[0], connected).map {|item| item[1] }.join(", ")
      }
      text = text + Help.option_(row[1], description)
    }
    if (!connected) text = text + Help.option_("Alt-B", "View scrollback of the last session")
    return text + "Enter opens an item. Right Arrow opens a submenu marked >. Left Arrow returns from a submenu."
  }

  static group_(app, title, connected, onComment) {
    var rows = groupRows_(title, connected)
    var help = "# %(title)\n\n"
    var view = CascadingMenuList.new()
    // The main screen's Settings pane is docked outside the modal stack.
    if (app.modalStack.isEmpty) view.menuDepth = 1
    var minimumWidth = 0
    for (row in rows) {
      help = help + Help.option_(row[1], itemHelp(row[0]))
      if (row[0] == 21) minimumWidth = MenuUi.settingsWidth([yesNo_(true), yesNo_(false)])
      if ([3, 5, 9, 10, 17].contains(row[0])) view.submenus.add(row[1])
    }
    help = help + "Esc or Left Arrow returns to SyncTERM Settings."
    var changed = false
    var selected = null
    while (true) {
      var choices = rows.map {|row|
        if (row[0] != 21) return row
        return [21, settingsLine_(row[1], yesNo_(Menu.settings.colorEmoji))]
      }.toList
      selected = MenuUi.menu(app, title, choices, selected, help, Fn.new {|value|
        if (value == 21) {
          var s = Menu.settings
          s.colorEmoji = !s.colorEmoji
          if (applySettings_(app, s)) changed = true
        } else if (value == 17) {
          if (colors_(app, Menu.settings)) changed = true
        } else {
          runAction(app, value, connected, onComment)
          if (value == 5 && onComment != null) onComment.call(null)
        }
      }, view, minimumWidth)
      if (selected != null) continue
      if (!changed || Host.safeMode) return
      // Theme selection can invalidate a snapshot held across menus.
      var error = Menu.settings.save()
      if (error == null) return
      Alert.show(app, title, error.message)
    }
  }

  static begin() {
    __passwordChanged = false
  }

  static run(app, connected) {
    begin()
    var changed = false
    var selected = 0
    var view = CascadingMenuList.new()
    var options = rows(connected)
    for (row in options) if (row[2]) view.submenus.add(row[1])
    while (true) {
      var picked = MenuUi.menu(app, "SyncTERM Settings",
          options, selected, helpText(connected), Fn.new {|value|
        selected = value
        if (runAction(app, value, connected)) changed = true
      }, view)
      if (picked == null) return changed
    }
  }

  static runAction(app, picked) { runAction(app, picked, false) }

  static runAction(app, picked, connected) {
    return runAction(app, picked, connected, null)
  }

  static runAction(app, picked, connected, onComment) {
    if (groups.contains(picked)) {
      group_(app, picked, connected, onComment)
      return false
    }
    if (picked == 13 && !connected) return PasswordManager.settings(app) == true
    if (picked == 0) return webLists_(app)
    if (picked == 8 && !connected && Menu.encryptionAvailable) return encryption_(app)
    if (picked == 12 && !connected) {
      PackageMenu.run(app)
      return false
    }
    if (picked == 1) {
      var changed = BbsEditor.edit(app, Menu.defaults, true, false)
      // Reloading the model would discard defaults accepted for this
      // process when safe mode suppresses their file write.
      return Host.safeMode ? false : changed
    }
    if (picked == 2) {
      screenMode_(app)
      return false
    }
    if (picked == 3) {
      if (!Host.safeMode) fonts_(app)
      return false
    }
    if (picked == 11 && !connected) {
      var result = Menu.dosShell()
      if (result != 0) Alert.show(app, "DOS Shell", "Unable to start DOS (error %(result)).")
      return false
    }
    if (picked == 10 && !connected) {
      amigaFonts_(app)
      return false
    }
    if (picked == 4) return program_(app, connected)
    if (picked == 5) {
      themes_(app, onComment)
      return false
    }
    if (picked == 6) {
      locations_(app)
      return false
    }
    if (picked == 7) {
      buildOptions_(app)
      return false
    }
    if (picked == 9) {
      licenses_(app)
      return false
    }
    return false
  }

  static installedThemeEntries_(localEntries, cloudEntries) {
    var entries = []
    for (entry in localEntries) {
      var source = entry[0]
      var kind = source.count == 0 ? "classic" : "file"
      var identity = kind == "classic" ? "classic" : "file:%(source)"
      entries.add([identity, entry[1], entry[2], entry[3], entry[4],
          entry[5], kind, source, false])
    }
    for (entry in cloudEntries) {
      if (!entry.cached) continue
      var fields = [entry.package, entry.name, entry.author, entry.description,
          entry.version, entry.error]
      for (value in fields) if (value is MenuError) return value
      entries.add(["package:%(fields[0])", fields[1], fields[2], fields[3],
          fields[4], fields[5], "package", fields[0], entry.updateAvailable])
    }
    return entries
  }

  static onlineThemeEntries_(cloudEntries) {
    var entries = []
    for (entry in cloudEntries) {
      if (!entry.cached) entries.add(entry)
    }
    return entries
  }

  static selectedThemeIdentity_(filename, package) {
    if (package.count > 0) return "package:%(package)"
    if (filename.count > 0) return "file:%(filename)"
    return "classic"
  }

  static themeComment_(entry) {
    if (entry == null || entry[3] == null) return ""
    return entry[3]
  }

  static themeDeleteHelp_(entry) {
    if (Host.safeMode || entry == null || entry[6] == "classic") return ""
    return "\nDelete\n:  Delete this theme"
  }

  static themeEntry_(entries, identity) {
    for (entry in entries) {
      if (entry[0] == identity) return entry
    }
    return null
  }

  static themeRows_(entries) {
    var counts = {}
    for (entry in entries) {
      var name = entry[1]
      counts[name] = counts.containsKey(name) ? counts[name] + 1 : 1
    }
    var rows = []
    for (entry in entries) {
      var label = entry[1]
      if (counts[label] > 1 && entry[6] != "classic") {
        label = "%(label) (%(entry[7]))"
      }
      if (entry[5] != null) {
        label = entry[8] ? "[Update failed] %(label)" : "[Invalid] %(label)"
      } else if (entry[8]) {
        label = "[Update] %(label)"
      }
      rows.add([entry[0], label])
    }
    return rows
  }

  static themeHelp_(entry) {
    var text = "# Themes\n\nMoving the highlight previews a theme without " +
        "selecting it. Enter installs the highlighted theme. Insert creates " +
        "a new theme, F2 opens the highlighted theme in the editor, and F6 " +
        "browses themes available online. Escape restores the installed " +
        "theme.\n\n" +
        "## Highlighted Theme\n\n"
    if (entry == null) return text + "The selected theme is unavailable."
    text = text + "Name\n:  %(entry[1])\n"
    if (entry[6] == "classic") {
      text = text + "File\n:  Built-in Classic Theme\n"
    } else if (entry[6] == "package") {
      text = text + "Package\n:  `%(entry[7])`\n"
    } else {
      text = text + "File\n:  `%(entry[7])`\n"
    }
    if (entry[2] != null) text = text + "Author\n:  %(entry[2])\n"
    if (entry[4] != null) text = text + "Version\n:  %(entry[4])\n"
    if (entry[8]) text = text + "Update\n:  Available\n"
    if (entry[3] != null) text = text + "\n%(entry[3])\n"
    if (entry[5] != null) {
      if (entry[6] == "package") {
        return text + "\nError\n:  %(entry[5])\n\nEnter retries the download " +
            "and selects the theme. F2 retries the download and creates an " +
            "editable local copy.\n\nF6\n:  Browse online themes\n" +
            "Esc\n:  Keep the current theme" + themeDeleteHelp_(entry)
      }
      return text + "\nError\n:  %(entry[5])\n\nThis theme cannot be " +
          "selected or edited.\n\nInsert\n:  Create a new theme\n" +
          "F6\n:  Browse online themes\nEsc\n:  Keep the current theme" +
          themeDeleteHelp_(entry)
    }
    if (entry[6] == "package") {
      return text + "\nEnter\n:  Select this theme\nInsert\n:  Create a " +
          "new theme\nF2\n:  Create an editable local copy\nF6\n:  Browse " +
          "online themes\nEsc\n:  Keep the current theme" +
          themeDeleteHelp_(entry)
    }
    return text + "\nEnter\n:  Select this theme\nInsert\n:  Create a " +
        "new theme\nF2\n:  Edit this theme\nF6\n:  Browse online " +
        "themes\nEsc\n:  Keep the current theme" + themeDeleteHelp_(entry)
  }

  static themes_(app, onComment) {
    while (true) {
      var localEntries = Menu.themes
      if (localEntries is MenuError) {
        Menu.cancelThemePreview()
        app.theme = Theme.current
        Alert.show(app, "Themes", localEntries.message)
        return
      }
      var entries = installedThemeEntries_(localEntries, Menu.cloudThemes)
      if (entries is MenuError) {
        Menu.cancelThemePreview()
        app.theme = Theme.current
        Alert.show(app, "Themes", entries.message)
        return
      }
      var rows = themeRows_(entries)
      var current = selectedThemeIdentity_(Menu.selectedThemeFile,
          Menu.selectedThemePackage)
      var commands = {}
      commands[Key.insert] = ["new", true]
      commands[Key.f2] = ["edit", false]
      if (!Host.safeMode) commands[Key.delete] = ["delete", false]
      commands[Key.f6] = ["Online", true]
      var result = MenuUi.browserCommandChoice(app, "Themes", rows, current,
          Fn.new {|identity|
            return themeHelp_(themeEntry_(entries, identity))
          }, Fn.new {|identity|
            var entry = themeEntry_(entries, identity)
            if (onComment != null) onComment.call(themeComment_(entry))
            if (entry == null || entry[5] != null) {
              Menu.cancelThemePreview()
            } else if (entry[6] == "package") {
              if (entry[8]) {
                Menu.cancelThemePreview()
              } else {
                var error = Menu.previewCloudTheme(entry[7])
                if (error != null) Menu.cancelThemePreview()
              }
            } else {
              var error = Menu.previewTheme(entry[7])
              if (error != null) Menu.cancelThemePreview()
            }
            app.theme = Theme.current
          }, Fn.new {|identity|
            var entry = themeEntry_(entries, identity)
            if (entry == null) return false
            if (entry[6] != "package" && entry[5] != null) return false
            var error = null
            if (entry[6] == "package") {
              error = Menu.selectCloudTheme(entry[7])
            } else {
              error = Menu.selectTheme(entry[7])
            }
            if (error != null) {
              Alert.show(app, "Themes", error.message)
              return false
            }
            app.theme = Theme.current
            return true
          }, Fn.new {
            Menu.cancelThemePreview()
            app.theme = Theme.current
          }, commands, 1)
      if (result == null || result[0] == "select") return
      if (result[0] == "Online") {
        cloudThemes_(app, onComment)
        continue
      }
      if (result[0] == "delete") {
        var entry = themeEntry_(entries, result[1])
        if (entry == null) continue
        if (entry[6] == "classic") {
          Alert.show(app, "Themes", "The built-in Classic Theme cannot be deleted.")
          continue
        }
        if (!Confirm.show(app, "Delete theme '%(entry[1])'?")) continue
        var error = null
        if (entry[6] == "package") {
          error = Menu.deleteCloudTheme(entry[7])
        } else {
          error = Menu.deleteTheme(entry[7])
        }
        app.theme = Theme.current
        if (error != null) {
          Alert.show(app, "Delete Theme", error.message)
        }
        continue
      }

      var document = null
      if (result[0] == "new") {
        document = Menu.newThemeDocument()
      } else {
        var entry = themeEntry_(entries, result[1])
        if (entry == null || (entry[6] != "package" && entry[5] != null)) {
          Alert.show(app, "Themes", entry == null ?
              "The selected theme is unavailable." : entry[5])
          continue
        }
        if (entry[6] == "classic") {
          document = Menu.newThemeDocument()
          if (document is MenuError) {
            Alert.show(app, "Themes", document.message)
            continue
          }
          var error = document.importTheme("")
          if (error != null) {
            Alert.show(app, "Themes", error.message)
            continue
          }
          error = document.setMetadata(0, "Classic Theme Copy")
          if (error != null) {
            Alert.show(app, "Themes", error.message)
            continue
          }
        } else if (entry[6] == "file") {
          document = Menu.openThemeDocument(entry[7])
        } else {
          app.popStatus("Downloading theme")
          var error = Menu.cacheCloudTheme(entry[7])
          app.popStatus(null)
          if (error != null) {
            Alert.show(app, "Themes", error.message)
            continue
          }
          document = Menu.copyCloudTheme(entry[7])
        }
      }
      if (document is MenuError) {
        Alert.show(app, "Themes", document.message)
        continue
      }
      ThemeEditor.run(app, document)
      app.theme = Theme.current
    }
  }

  static cloudThemeEntry_(entries, package) {
    for (entry in entries) {
      var id = entry.package
      if (id is MenuError) return id
      if (id == package) return entry
    }
    return null
  }

  static cloudThemeRows_(entries) {
    var counts = {}
    var values = []
    for (entry in entries) {
      var row = [entry.package, entry.name, entry.error]
      for (value in row) if (value is MenuError) return value
      values.add(row)
      counts[row[1]] = counts.containsKey(row[1]) ? counts[row[1]] + 1 : 1
    }
    var rows = []
    for (row in values) {
      var label = row[1]
      if (counts[label] > 1) label = "%(label) (%(row[0]))"
      if (row[2] != null) label = "[Unavailable] %(label)"
      rows.add([row[0], label])
    }
    return rows
  }

  static cloudThemeComment_(entry) {
    if (entry is MenuError) return entry
    if (entry == null) return ""
    var description = entry.description
    return description == null ? "" : description
  }

  static cloudThemeHelp_(entry) {
    var text = "# Online Themes\n\nEnter downloads and selects the " +
        "highlighted theme. F2 opens it as a new local theme document. " +
        "F5 refreshes the manifest and updates downloaded themes.\n\n" +
        "## Highlighted Theme\n\n"
    if (entry is MenuError) return entry
    if (entry == null) return text + "The selected package is unavailable."
    var fields = [entry.package, entry.name, entry.author, entry.description,
        entry.version, entry.error]
    for (value in fields) if (value is MenuError) return value
    text = text + "Name\n:  %(fields[1])\nPackage\n:  `%(fields[0])`\n"
    if (fields[2] != null) text = text + "Author\n:  %(fields[2])\n"
    if (fields[4] != null) text = text + "Version\n:  %(fields[4])\n"
    if (fields[3] != null) text = text + "\n%(fields[3])\n"
    if (fields[5] != null) text = text + "\nError\n:  %(fields[5])\n"
    return text + "\nEnter\n:  Download and select\nF2\n:  Create " +
        "an editable local copy\nF5\n:  Check for updates\nEsc\n:  Return to local themes"
  }

  static cloudThemes_(app, onComment) {
    var refresh = true
    while (true) {
      if (refresh) {
        app.popStatus("Updating theme manifest")
        var warning = Menu.refreshCloudThemes()
        app.popStatus(null)
        app.theme = Theme.current
        if (warning != null) Alert.show(app, "Online Themes",
            warning is MenuError ? warning.message : warning)
        refresh = false
      }
      var entries = onlineThemeEntries_(Menu.cloudThemes)
      if (entries.count == 0) return
      var rows = cloudThemeRows_(entries)
      if (rows is MenuError) {
        Menu.cancelThemePreview()
        app.theme = Theme.current
        Alert.show(app, "Online Themes", rows.message)
        return
      }
      var commands = {}
      commands[Key.f2] = ["copy", false]
      commands[Key.f5] = ["refresh", true]
      var result = MenuUi.browserCommandChoice(app, "Online Themes", rows,
          Menu.selectedThemePackage, Fn.new {|package|
            var help = cloudThemeHelp_(cloudThemeEntry_(entries, package))
            if (help is MenuError) {
              Alert.show(app, "Online Themes", help.message)
              return ""
            }
            return help
          }, Fn.new {|package|
            var entry = cloudThemeEntry_(entries, package)
            var comment = cloudThemeComment_(entry)
            var error = entry == null || entry is MenuError ? null : entry.error
            if (comment is MenuError || error is MenuError) {
              var failure = comment is MenuError ? comment : error
              Menu.cancelThemePreview()
              app.theme = Theme.current
              Alert.show(app, "Online Themes", failure.message)
              return
            }
            if (onComment != null) onComment.call(comment)
            if (entry == null || !entry.cached || entry.updateAvailable || error != null) {
              Menu.cancelThemePreview()
            } else {
              var error = Menu.previewCloudTheme(package)
              if (error != null) Menu.cancelThemePreview()
            }
            app.theme = Theme.current
          }, Fn.new {|package|
            app.popStatus("Downloading theme")
            var error = Menu.selectCloudTheme(package)
            app.popStatus(null)
            if (error != null) {
              Alert.show(app, "Online Themes", error.message)
              return false
            }
            app.theme = Theme.current
            return true
          }, Fn.new {
            Menu.cancelThemePreview()
            app.theme = Theme.current
          }, commands, 1)
      if (result == null || result[0] == "select") return
      if (result[0] == "refresh") {
        refresh = true
        continue
      }
      app.popStatus("Downloading theme")
      var error = Menu.cacheCloudTheme(result[1])
      app.popStatus(null)
      if (error != null) {
        Alert.show(app, "Online Themes", error.message)
        continue
      }
      var document = Menu.copyCloudTheme(result[1])
      if (document is MenuError) {
        Alert.show(app, "Themes", document.message)
        continue
      }
      ThemeEditor.run(app, document)
      app.theme = Theme.current
    }
  }

  static screenMode_(app) {
    var rows = Menu.screenModeChoices.where {|row| row[0] != 0 }.toList
    var mode = MenuUi.choice(app, "Screen Mode", rows,
        Menu.currentScreenMode, screenModeHelp_())
    if (mode != null) {
      var result = Menu.setScreenMode(mode)
      if (result is Error) {
        Alert.show(app, "Screen Mode", result.message)
      } else {
        app.invalidateCursorState()
      }
    }
  }

  static settingsLine_(label, value) { MenuUi.settingsLine(label, value) }

  static yesNo_(value) { value ? "Yes" : "No" }

  static audioSummary_(s) {
    var names = []
    for (row in Menu.audioModes) {
      if ((s.audioModes & row[0]) != 0) names.add(row[1])
    }
    return names.count == 0 ? "<None>" : names.join(", ")
  }

  static midiSummary_(s) {
    var names = []
    for (row in Menu.midiModes) {
      if ((s.midiModes & row[0]) != 0) names.add(row[1])
    }
    return names.count == 0 ? "<None>" : names.join(", ")
  }

  static screenModeHelp_() {
    return "# Current Screen Mode\n\nChange the current screen size and " +
        "mode.\n\nTo change the initial screen mode, select Startup " +
        "Screen Mode under Program Settings → Display."
  }

  static passwordStores { ["Personal List", "System Store"] }

  static settingHelp_(title) {
    if (title == "Confirm Program Exit") return "# Confirm Program Exit\n\nAsk for confirmation before quitting SyncTERM."
    if (title == "Prompt to Save") return "# Prompt to Save\n\nOffer to add a temporary connection to the personal directory after disconnecting."
    if (title == "Colour Emoji") return "# Colour Emoji\n\n" + itemHelp(21)
    if (title == "Invert Mouse Wheel") return "# Invert Mouse Wheel\n\nReverse the scrolling direction of the mouse wheel."
    if (title == "Atari ST Key Clicks") return "# Atari ST Key Clicks\n\nPlay a click when typing in an Atari ST session."
    if (title == "Scrollback Buffer Lines") return scrollbackHelp_()
    if (title == "Scaling") {
      return "# Scaling\n\nChoose how the terminal image fits the window.\n\n" +
          "- Blocky keeps rectangular pixels.\n" +
          "- Pointy smooths diagonal edges.\n" +
          "- External uses the window backend's scaler.\n" +
          "- OpenGL lets you choose a scaler or a shader preset."
    }
    if (title == "Custom Columns") return customColumnsHelp_()
    if (title == "Custom Rows") return customRowsHelp_()
    if (title == "Custom Aspect Width") return customAspectHelp_(true)
    if (title == "Custom Aspect Height") return customAspectHelp_(false)
    if (title == "List Path") return listPathHelp_()
    if (title == "TERM For Shell") return shellTermHelp_()
    if (title == "TLS Client Certificate") return "# TLS Client Certificate\n\nEnter the path to the default PEM client certificate for TelnetS. Set the matching TLS Client Key or leave both paths blank."
    if (title == "TLS Client Key") return "# TLS Client Key\n\nEnter the path to the unencrypted PEM private key matching the default TLS Client Certificate."
    if (title == "Modem/Comm Device") return modemDeviceHelp_()
    if (title == "Modem Init String") return modemInitHelp_()
    if (title == "Modem Dial String") return modemDialHelp_()
    if (title == "Key Derivation Shift") return kdfHelp_()
    if (title == "Frame Colour") return "# Frame Colour\n\nChoose the Classic theme colour for borders, titles and hotkeys."
    if (title == "Text Colour") return "# Text Colour\n\nChoose the normal text colour for the Classic theme."
    if (title == "Background Colour") return "# Background Colour\n\nChoose the background behind normal text in the Classic theme."
    if (title == "Inverse Colour") return "# Inverse Colour\n\nChoose the Classic theme background for inactive controls and the status bar."
    if (title == "Lightbar Colour") return "# Lightbar Colour\n\nChoose the text colour of the selected item in the Classic theme."
    if (title == "Lightbar Background") return "# Lightbar Background\n\nChoose the background behind the selected item in the Classic theme."
    if (title == "Require System Storage") return "# Require System Storage\n\nExport local passwords and delete verified copies in Password Manager before enabling. Clear password defaults and resolve skipped entries. When enabled, only the system store can save passwords. Session-only entry remains available."
    if (title == "Default Password Store") return "# Default Password Store\n\nChoose the first destination offered for new passwords. Require System Storage overrides this preference."
    if (title == "Main Interface") {
      return "# Main Interface\n\nClassic keeps the original directory and settings panes. Retro uses a wide table and full-page forms. The choice applies when Settings closes and is remembered for subsequent launches. Custom main-menu script overrides take precedence."
    }
    if (title == "Startup Screen Mode") {
      return "# Startup Screen Mode\n\nChoose the directory display for future launches. To resize it now, use Current Screen Mode. Each BBS entry has its own screen mode."
    }
    if (title == "Video Output Mode") return outputHelp_()
    if (title == "Default Cursor Style") {
      return "# Default Cursor Style\n\nDefault follows the video mode. Choose a block for a larger cursor or an underline to keep more of the character visible. Solid stops blinking. The BBS can override this setting."
    }
    if (title == "Modem/Comm Rate") return modemRateHelp_()
    if (title == "Custom Font Height") {
      return "# Custom Font Height\n\nSet the height of each character in pixels. Taller characters increase the height of the unscaled screen while keeping the same number of rows."
    }
    return null
  }

  static outputHelp_() {
    return "# Video Output Mode\n\n" +
        "The selected output mode is used the next time SyncTERM starts.\n\n" +
        "Autodetect\n:  Try the available backends in preferred order\n" +
        "Curses\n:  Text output through the Curses library\n" +
        "Curses CP437\n:  Curses with a terminal configured for Code Page 437\n" +
        "ANSI\n:  Write CP437 ANSI to standard output; useful for BBS-door operation\n" +
        "X11\n:  Graphical output through Xlib\n" +
        "SDL\n:  Graphical output through SDL\n" +
        "GDI\n:  Native Windows graphical output\n" +
        "Console\n:  Native text-console output\n\n" +
        "Fullscreen variants start the corresponding graphical backend " +
        "in full-screen mode. Only backends present in this build are listed."
  }

  static scrollbackHelp_() {
    return "# Scrollback Buffer Lines\n\nKeep this many rows of earlier terminal output for review in Scrollback. " +
        "When the buffer fills, new rows replace the oldest. Enter at least one row."
  }

  static listPathHelp_() {
    return "# List Path\n\nEnter the complete path or URI of the personal BBS directory."
  }

  static shellTermHelp_() {
    return "# TERM For Shell\n\nEnter the value assigned to the `TERM` " +
        "environment variable for local shell connections. For example, " +
        "`ansi` selects basic ANSI behavior."
  }

  static modemDeviceHelp_() {
    return "# Modem/Comm Device\n\nEnter the serial port connected to the modem, such as COM1 on Windows or /dev/ttyS0 on Linux."
  }

  static modemRateHelp_() {
    return "# Modem/Comm Rate\n\nSelect the default DTE rate for modem entries " +
        "whose Comm Rate is Current. Use " +
        "the highest rate supported by the communications port and modem, " +
        "such as `38400`, `57600`, or `115200`. This is sometimes " +
        "incorrectly called the baud rate. Select `Current` to use the current " +
        "or default communications-port rate."
  }

  static modemInitHelp_() {
    return "# Modem Initialization\n\nEnter the command used to initialize " +
        "the modem. `AT&F` loads a Hayes-compatible modem's factory " +
        "defaults.\n\n" +
        "## Expected Hayes Settings\n\n" +
        "Echo on\n:  `E1`\n" +
        "Verbal result codes\n:  `Q0V1`\n" +
        "Normal carrier detect\n:  `&C1`\n" +
        "Normal DTR\n:  `&D2`\n\n" +
        "## Expected USRobotics Settings\n\n" +
        "Include connection speed\n:  `&X4`\n" +
        "Locked speed\n:  `&B1`\n" +
        "CTS/RTS flow control\n:  `&H1&R2`\n" +
        "Disable software flow control\n:  `&I0`"
  }

  static modemDialHelp_() {
    return "# Modem Dial String\n\nEnter the modem command used before " +
        "the phone number. For example, `ATDT` selects touch-tone dialing " +
        "on a Hayes-compatible modem."
  }

  static kdfHelp_() {
    return "# Key Derivation Work Factor\n\nThis is the base-2 logarithm " +
        "of scrypt's N parameter: `N = 2^value`. Higher values make " +
        "offline dictionary attacks more expensive, but also increase " +
        "the time and memory needed to unlock the list.\n\n" +
        "The default `15` uses N=32768 and about 32 MiB. The supported " +
        "range is 8 through 20; each step doubles CPU and memory cost. " +
        "The upper bound uses about 1 GiB, the per-derivation limit.\n\n" +
        "This setting controls encryption rewrites. Applying a changed " +
        "value rewrites an encrypted list with its current password. " +
        "It does not report the work factor of the loaded file. " +
        "Unsupported older settings use the effective default of 15."
  }

  static customColumnsHelp_() {
    return "# Custom Columns\n\nEnter 40 through 255 columns. Values " +
        "other than 40, 80, and 132 may not be supported by every backend."
  }

  static customRowsHelp_() {
    return "# Custom Rows\n\nEnter 14 through 255 rows for the custom screen mode."
  }

  static customModeHelp_() {
    return "# Custom Screen Mode\n\nRows and Columns set how many characters fit on screen. " +
        "Font Size sets the pixel dimensions of each character. Aspect Ratio Width and Height set the " +
        "display proportions, for example 4 and 3. Choose Custom as the screen mode to use these values."
  }

  static customAspectHelp_(width) {
    var dimension = "height"
    var defaultValue = "3"
    if (width) {
      dimension = "width"
      defaultValue = "4"
    }
    return "# Custom Aspect %(dimension)\n\nEnter the %(dimension) part " +
        "of the aspect ratio. The default value is `%(defaultValue)`."
  }

  static colorsHelp_() {
    return "# Classic Theme Colours\n\nFrame Colour sets borders, titles and hotkeys. Text Colour and Background Colour apply to ordinary text. " +
        "Inverse Colour is the background of inactive controls and the status bar.\n\n" +
        "Lightbar Colour and Lightbar Background are the text and background of the selected row. Choose contrasting colours so the selection stays readable."
  }

  static audioHelp_() {
    return "# Audio Output Mode\n\nToggle the audio backends SyncTERM may " +
        "use. Enabled backends are attempted in the order shown. Changes " +
        "apply the next time SyncTERM opens audio output. Disconnecting " +
        "closes the current output device."
  }

  static webListsHelp_() {
    return "# Web Lists\n\nSelect the blank final row to add a dialing " +
        "directory available through HTTP or HTTPS. Each entry needs a " +
        "unique name, used as its cache filename, and the URI from which " +
        "the directory is downloaded. Insert adds before the highlighted " +
        "row, Delete removes it, and Enter edits its URI.\n\n" + webListUriHelp_()
  }

  static webListUriHelp_() {
    return "# Web List URI\n\nEnter the HTTP or HTTPS address of the dialing directory. " +
        "The SyncTERM project provides these lists:\n\n" +
        "- `http://syncterm.bbsdev.net/syncterm.lst`\n" +
        "- `http://syncterm.bbsdev.net/telnetbbsguide.lst`"
  }

  static fontManagementHelp_() {
    return "# Font Management\n\nSelect the blank final row to add a font " +
        "set used by connection profiles. Insert adds before the highlight, " +
        "Delete removes it, and Enter opens its details. Changes are stored " +
        "when you leave this screen.\n\n" +
        "8 x 8\n:  Modes with at least 35 lines and C64/C128 modes\n" +
        "8 x 14\n:  Modes with 28 through 34 lines\n" +
        "8 x 16\n:  Modes with fewer than 28 lines or exactly 30 lines\n" +
        "12 x 20\n:  Prestel mode"
  }

  static fontDetailsHelp_() {
    return "# Font Details\n\nSelect Name to rename the font. Select " +
        "a cell size to choose its file. Insert or the blank final row " +
        "adds a font before this one, and Delete removes this font. `[` " +
        "and `]` move to the previous or next font.\n\n" +
        "8 x 8\n:  Modes with at least 35 lines and C64/C128 modes\n" +
        "8 x 14\n:  Modes with 28 through 34 lines\n" +
        "8 x 16\n:  Modes with fewer than 28 lines or exactly 30 lines\n" +
        "12 x 20\n:  Prestel mode"
  }

  static fontNameHelp_() {
    return "# Font Name\n\nEnter the name that will identify this font in menus."
  }

  static fontNameError_(fonts, name, except) {
    var bytes = name.bytes
    if (name.count == 0 || name.count > 50 || bytes.count > 100) {
      return "The font name must contain 1 through 50 Unicode characters " +
          "and at most 100 UTF-8 bytes."
    }
    if (bytes[0] == 0x20 || bytes[bytes.count - 1] == 0x20) {
      return "The font name cannot begin or end with a space."
    }
    for (byte in bytes) {
      if (byte < 0x20 || byte == 0x7F || byte == 0x5B || byte == 0x5D) {
        return "The font name cannot contain controls or brackets."
      }
    }
    for (i in 0...fonts.count) {
      if (i != except && MenuUi.namesEqual(fonts[i].name, name)) {
        return "A font with that name is already configured."
      }
    }
    return null
  }

  static fontMask_(slot) {
    if (slot == MenuFontSlot.eightByEight) return "*.f8"
    if (slot == MenuFontSlot.eightByFourteen) return "*.f14"
    if (slot == MenuFontSlot.eightBySixteen) return "*.f16"
    return "*.f20"
  }

  static fontSizeName_(slot) {
    if (slot == MenuFontSlot.eightByEight) return "8x8"
    if (slot == MenuFontSlot.eightByFourteen) return "8x14"
    if (slot == MenuFontSlot.eightBySixteen) return "8x16"
    return "12x20"
  }

  static encryptionHelp_() {
    return "# List Encryption\n\nChange Password rewrites the directory " +
        "with a new password while retaining its current encryption. The " +
        "encryption choices reuse the current password, prompting only when " +
        "the list is not yet encrypted. Decrypt removes password protection."
  }

  static pickSetting_(app, title, rows, current) {
    return MenuUi.choice(app, title, rows, current, settingHelp_(title))
  }

  static scalerLabel(s) { s.openGLPreset == "" ? "SyncTERM Blocky" : s.openGLPreset }

  static retroScalers { ["CRT Hyllian Fast", "CRT Lottes", "LCD3x", "Green phosphor", "Amber phosphor"] }

  static hasSlangPreset(s) { s.openGLPreset.endsWith(".slangp") || retroScalers.contains(s.openGLPreset) }

  static bezelHelp {
    return "Draw a monitor around the picture. The screen mode selects the monitor. " +
        "Green and amber select monochrome monitors. LCD3x uses a laptop with square pixels."
  }

  static parameterHelp {
    return "# Scaler parameters\n\nLeft and Right adjust by one step. " +
        "Enter lets you type a value within the displayed range. " +
        "Delete restores one preset value. F5 restores them all.\n\n" +
        "An asterisk marks a changed value. Each preset keeps its own settings. " +
        "The shader files stay unchanged."
  }

  static parameterInput_(app, param) {
    var title = param[1] == "" ? param[0] : param[1]
    var hint = "%(param[4]) to %(param[5])   Default %(param[3])"
    if (param[6] > 0) hint = hint + "   Step %(param[6])"
    while (true) {
      var text = MenuUi.prompt(app, title, hint, param[2].toString, 24, false, parameterHelp)
      if (text == null) return null
      var value = Num.fromString(text)
      if (value != null && value >= param[4] && value <= param[5]) return value
      Alert.show(app, title, "Enter a number from %(param[4]) through %(param[5]).")
    }
  }

  static parameterLine_(p, width) {
    var label = p[1] == "" ? p[0] : p[1]
    var value = p[2].toString + (p[2] == p[3] ? "  " : " *")
    var available = (width - value.count).max(2)
    if (Screen.checked_(Screen.textWidth(label, 0)) >= available) {
      label = Popup.fitPrefix_(label, available - 2, 0) + "…"
    }
    var gap = available - Screen.checked_(Screen.textWidth(label, 0))
    return label + (" " * gap.max(1)) + value
  }

  static storeParameters_(s, params) {
    var prefix = s.openGLPreset + ":"
    var lines = s.openGLOverrides_.split("\n").where {|line|
      return line != "" && !line.startsWith(prefix)
    }.toList
    var values = []
    for (p in params) if (p[2] != p[3]) values.add("%(p[0])=%(p[2])")
    if (values.count > 0) lines.add(prefix + values.join(" "))
    var next = lines.join("\n")
    if (next != s.openGLOverrides_) s.openGLOverrides_ = next
  }

  static scalerParameters(app, s, live) {
    var params = s.openGLParameters
    var title = "Scaler parameters"
    if (params is MenuError || params.count == 0) {
      Alert.show(app, title, params is MenuError ? params.message : "This preset has no adjustable parameters.")
      return false
    }
    var commands = {}
    commands[Key.left] = ["decrease", false]
    commands[Key.right] = ["increase", false]
    commands[Key.delete] = ["Reset", false]
    commands[Key.f5] = ["Reset all", false]
    var selected = 0
    var view = ChoiceViewState.new()
    var changed = false
    while (true) {
      var rows = []
      var width = (Screen.checked_(Screen.size)[0] - 11).min(60)
      for (i in 0...params.count) rows.add([i, parameterLine_(params[i], width)])
      var picked = MenuUi.commandChoice(app, title, rows, selected, parameterHelp,
          commands, Fn.new {|result|
        var command = result[0]
        selected = result[1]
        var p = params[selected]
        if (command == "Reset all") {
          for (item in params) item[2] = item[3]
        } else {
          var next = p[3]
          if (command == "select") {
            next = parameterInput_(app, p)
          } else if (command == "decrease" || command == "increase") {
            var step = p[6] > 0 ? p[6] : (p[5] - p[4]) / 100
            next = (p[2] + (command == "increase" ? step : -step)).clamp(p[4], p[5])
            // Cancel decimal roundoff when stepping back through zero or the default.
            if (next.abs < step * 1e-8 && p[4] <= 0 && p[5] >= 0) next = 0
            if ((next - p[3]).abs < step * 1e-8) next = p[3]
          }
          if (next == null || next == p[2]) return
          p[2] = next
        }
        storeParameters_(s, params)
        if (live && s.dirty) {
          if (applySettings_(app, s)) {
            changed = true
          } else {
            params = null
          }
        }
      }, view, 54)
      if (picked == null || params == null) return changed
    }
  }

  static builtinScalers_ { ["SyncTERM Blocky", "Pointy", "Nearest"] + retroScalers }

  static pickScaler(app, s) {
    var root = Menu.fileLocations["scalers"].replace("\\", "/")
    var choices = builtinScalers_ + ["Browse Slang presets…"]
    var initial = s.openGLPreset == "" ? 0 : choices.indexOf(s.openGLPreset)
    if (initial < 0) initial = choices.count - 1
    var pick = MenuUi.choice(app, "OpenGL scaler", choices, initial,
        "Retro scalers require librashader. LCD3x uses square pixels. " +
        "Install additional .slangp packs with all their shader and texture directories under %(root).")
    if (pick == null) return
    if (pick < choices.count - 1) {
      s.openGLPreset = pick == 0 ? "" : choices[pick]
      return
    }
    app.releaseFocus()
    var file = Host.pickFile(root + "/", "*.slangp",
        FilePickerOptions.fileMustExist | FilePickerOptions.maskLocked, "OpenGL presets — %(root)")
    app.restoreFocus()
    if (file == null) return
    var path = file.path.replace("\\", "/")
    if (!path.startsWith(root + "/")) {
      Alert.show(app, "OpenGL scaler", "Select a preset inside %(root).")
      return
    }
    s.openGLPreset = path[(root.bytes.count + 1)..-1]
  }

  static pickTlsFile_(app, title, current) {
    var initial = current.count > 0 ? current :
        Menu.fileLocations["configuration"]
    app.releaseFocus()
    var file = Host.pickFile(initial, "*",
        FilePickerOptions.allowEntry | FilePickerOptions.fileMustExist |
            FilePickerOptions.maskLocked, title)
    app.restoreFocus()
    return file == null ? null : file.path
  }

  static controllerHelp() {
    var saving = Host.safeMode ? "Safe mode keeps these changes in memory." : "Each assignment is saved immediately."
    return "# Controller Mapping\n\n" +
        "Choose what a BBS receives when you use your controller. " +
        "Each row shows a BBS input and the physical control assigned to it. An unassigned input sends nothing.\n\n" +
        "Action pad south is the lowest button in the four-button diamond. Select that row and press the button you want to use. " +
        "Its device name (such as Button 7) appears next to Action pad south.\n\n" +
        "To start with the controller, select Press a control to assign, move it, then choose its BBS input. " +
        "Browse physical controls lets you select it by name instead.\n\n" +
        "For a D-pad button, select its row and push the hat in one direction. Map each direction you want to send. " +
        "The Hat rows send both axes of the whole hat.\n\n" +
        "Select an assigned input to test it, change the control, clear it, or reverse an axis. " + saving +
        " Identical controller models with the same report layout share their assignments."
  }

  static captureHelp_() {
    return "# Detect a physical control\n\n" +
        "Release held buttons and let the sticks rest. Press one button, push the directional hat, pull a trigger, or move a stick along one axis. " +
        "For a horizontal axis, move left or right. For a vertical axis, move up or down. " +
        "For a trigger axis, the controller must report how far you pull it. For an on/off trigger, choose a trigger button row. " +
        "If a control was already held, release it and try again. Esc cancels this step."
  }

  static controllerMapping(app) {
    var device = null
    while (true) {
      var devices = Menu.controllers
      if (devices == null || devices.count == 0) {
        var message = devices == null ? "Native controller support is unavailable." : "No USB joystick or gamepad was detected."
        var help = "Connect a USB joystick or gamepad, then reopen Controller Mapping."
        if (devices == null) help = "No native controller provider is available in this build."
        Alert.show(app, "Controller Mapping", message, help)
        return
      }
      if (devices.count == 1) {
        controllerInputs_(app, devices[0][0], devices[0][1])
        return
      }
      device = MenuUi.menu(app, "Choose a controller", devices, device,
          controllerHelp(), Fn.new {|id|
        controllerInputs_(app, id, MenuUi.rowName(devices, id))
      })
      if (device == null) return
    }
  }

  static controllerInputs_(app, device, name) {
    var targets = Menu.controllerTargets(device, -1)
    if (targets == null) return
    var selected = -1
    var view = ChoiceViewState.new()
    while (true) {
      var fields = Menu.controllerFields(device)
      if (fields == null) return
      if (fields.count == 0) {
        Alert.show(app, "Controller Mapping", "Configure this RetroPad in the libretro frontend.",
            "Open the frontend's input settings for this controller port. SyncTERM uses the RetroPad assignments supplied by the frontend.")
        return
      }
      var bindings = {}
      for (i in 0...fields.count) {
        if (fields[i][1] >= 0) bindings[fields[i][1]] = i
      }
      var rows = [[-1, "Press a control to assign..."], [-2, "Browse physical controls..."]]
      for (target in targets) {
        var index = bindings[target[0]]
        var source = index == null ? "Unassigned" : fields[index][0]
        if (index != null && fields[index][2]) source = "%(source) (inverted)"
        rows.add([target[0], settingsLine_(target[1].split(" (")[0], source)])
      }
      var sources = fields.map {|field| field[0] + " (inverted)" }.toList
      sources.add("Unassigned")
      var assigned = null
      selected = MenuUi.menu(app, "BBS inputs - %(name)", rows, selected, controllerHelp(), Fn.new {|target|
        assigned = editControllerInput_(app, device, fields, targets, bindings, target)
      }, view, MenuUi.settingsWidth(sources))
      if (selected == null) return
      if (assigned != null && assigned >= 0) selected = assigned
    }
  }

  static editControllerInput_(app, device, fields, targets, bindings, target) {
    var field = bindings[target]
    var inverted = false
    if (target < 0) {
      var motion = null
      if (target == -1) {
        motion = detectController_(app, device, -1, "Identify a physical control", "Press a button or move a hat, stick or trigger.")
        if (motion == null) return null
        field = motion[0]
      } else {
        var physical = []
        for (i in 0...fields.count) physical.add([i, fields[i][0]])
        field = MenuUi.choice(app, "Choose a physical control", physical, null, controllerHelp())
        if (field == null) return null
      }
      var allowed = Menu.controllerTargets(device, field)
      if (allowed == null) return null
      var label = fields[field][0]
      if (motion != null && allowed.count > 0 && allowed[0][2] != 0) {
        label = "%(label) (%(movementValue_(allowed[0][2], motion[1])))"
      }
      var options = allowed.toList
      var hatButton = -1
      if (motion != null && allowed.count > 0 && allowed[0][2] == 3) {
        hatButton = Menu.controllerHatButton(device, field, motion[1])
        if (hatButton == null) return null
        if (hatButton >= 0) {
          var buttons = Menu.controllerTargets(device, hatButton)
          if (buttons == null) return null
          options.addAll(buttons)
        }
      }
      options.add([-1, "Preview this physical control..."])
      var current = fields[field][1] < 0 ? null : fields[field][1]
      target = MenuUi.choice(app, "Send %(label) to the BBS as", options, current,
          "Choose the BBS input this control should send. Choosing a new input replaces its previous assignment. The name in parentheses is the evdev code. Esc cancels.")
      if (target == null) return null
      if (target == -1) {
        previewController_(app, device, field)
        return null
      }
      if (hatButton >= 0 && targets[target][2] == 0) field = hatButton
      inverted = target == fields[field][1] && fields[field][2]
    } else {
      var label = targets[target][1].split(" (")[0]
      if (field != null) {
        var actions = [[0, "Use a different physical control..."], [1, "Preview current control..."], [2, "Clear assignment"]]
        if ([1, 2].contains(targets[target][2])) {
          actions.add([3, fields[field][2] ? "Restore axis direction" : "Invert axis direction"])
        }
        var action = MenuUi.menu(app, "%(label) uses %(fields[field][0])", actions, 0,
            "Preview shows the value this control sends. Clear stops sending this input. Invert reverses the direction of an axis.")
        if (action == null) return null
        if (action == 1) {
          previewController_(app, device, field)
          return null
        }
        if (action == 0) field = null
        if (action == 2) target = -1
        if (action == 3) inverted = !fields[field][2]
      }
      var gestures = ["Press a button or push one direction on the hat.", "Move the stick or axis you want to use.",
          "Pull an analog trigger or move an axis.", "Push the directional hat in any direction."]
      if (field == null) {
        var gesture = gestures[targets[target][2]]
        var motion = detectController_(app, device, target, "Choose control for %(label)", gesture)
        if (motion == null) return null
        field = motion[0]
      }
    }

    var previous = bindings[target]
    if (previous != null && previous != field) {
      var msg = "Move %(targets[target][1]) from %(fields[previous][0]) to %(fields[field][0])?"
      if (!Confirm.show(app, msg, controllerHelp())) return null
    }
    var saved = Menu.bindController(device, field, target, inverted)
    if (saved is MenuError) Alert.show(app, "Controller Mapping", saved.message)
    return saved == true ? target : null
  }

  static detectController_(app, device, target, title, gesture) {
    Menu.armController(device, target)
    var pane = PopStatus.show("%(gesture) F1 help  Esc cancels")
    pane.title = title
    app.pushModal(pane)
    app.drawAll_()
    var selected = null
    while (true) {
      var ev = Input.next(20)
      if (ev is KeyEvent && (ev.key == Key.escape || ev.key == Key.quit)) break
      if (ev is KeyEvent && ev.key == Key.f1) {
        Help.show(app, "Controller help", captureHelp_())
        Menu.armController(device, target)
        app.drawAll_()
        continue
      }
      var motion = Menu.controllerMotion(device)
      if (motion == null) break
      if (motion[0] >= 0) {
        selected = motion
        break
      }
    }
    app.popModal()
    return selected
  }

  static movementValue_(kind, value) {
    if (value == null) return "Unknown"
    if (kind != 3) return value
    return value < 0 ? "Neutral" : ["Up", "Up-right", "Right", "Down-right", "Down", "Down-left", "Left", "Up-left"][value]
  }

  static previewController_(app, device, field) {
    var targets = Menu.controllerTargets(device, field)
    if (targets == null || targets.count == 0) return
    var pane = null
    var last = null
    while (true) {
      var fields = Menu.controllerFields(device)
      if (fields == null) break
      var current = fields[field]
      var value = movementValue_(targets[0][2], current[3])
      if (targets[0][2] == 0 && current[3] != null) value = current[3] == 0 ? "Released" : "Pressed"
      if (pane == null || last != value) {
        if (pane != null) app.popModal()
        pane = PopStatus.show("%(current[0])   %(value)   F1 help  Esc closes")
        pane.title = "Controller preview"
        app.pushModal(pane)
        app.drawAll_()
        last = value
      }
      var ev = Input.next(25)
      if (ev is KeyEvent && ev.key == Key.f1) {
        Help.show(app, "Controller preview", "Move this control to see its current value. A centered stick reads zero at rest, a trigger runs from 0 to 32767, and a hat shows its direction. Unknown means the controller has not reported a value yet.")
        app.drawAll_()
      }
      if (ev is KeyEvent && (ev.key == Key.escape || ev.key == Key.quit)) break
    }
    if (pane != null) app.popModal()
  }

  static hasDModem { Menu.connectionTypes.any {|row| row[0] == ConnType.dModem } }

  static sipHelp_() {
    return "# SIP / D-Modem\n\n" +
        "D-Modem dials a phone number or SIP URI from the directory. " +
        "Enter the provider's domain (optionally with a port) and username. " +
        "Leave both blank for anonymous calls to a full SIP URI.\n\n" +
        "The SIP password is separate from the BBS login. Prompt when dialing " +
        "or use the system credential store. Saving a password changes the store immediately. " +
        "Changing the account drops the link without deleting the credential.\n\n" +
        "Local SIP port defaults to 5060. Use another port if it is busy. " +
        "D-Modem init is one AT command (default ATX3). Keep verbose results enabled. " +
        "You can override this command in a directory entry.\n\n" +
        "Modem sound plays dialing and negotiation at -15 dB until CONNECT. " +
        "Turn it off to dial silently without changing the init command."
  }

  static voipMsHelp_() {
    return "# VoIP.ms cost estimate\n\nEnter the account email to show estimated USD cost in place of time. " +
        "Leave it blank to disable. Enable the VoIP.ms API, allow this IP address, and use the " +
        "separate API password. Choose the rate route that matches your account. " +
        "This setting only affects the estimate. Select a route in a directory entry to override both " +
        "the dialed route and the estimate.\n\nSyncTERM sends the dialed number to VoIP.ms " +
        "for a rate lookup. If unavailable, the status bar shows time."
  }

  static sipPassword_(app, s, api) {
    var title = api ? "API password" : "SIP password"
    var help = "# %(title)\n\n" + (api ? "Use the separate VoIP.ms API password. " : "Use your provider's SIP password. ") +
        "Prompt asks when you dial. Link selects an existing system credential. Saving a password changes the system store immediately."
    var reference = api ? s.voipMsPasswordRef_ : s.sipPasswordRef_
    var rows = [[0, "Prompt when dialing"], [1, "Link existing credential"]]
    if (!Host.safeMode) rows.add([2, "Save to system store"])
    var linked = reference != ""
    var choice = MenuUi.menu(app, title, rows, linked ? 1 : 0, help)
    if (choice == null) return
    if (choice == 0) {
      setSipReference_(s, api, "")
      return
    }
    if (api && s.voipMsEmail == "") {
      Alert.show(app, title, "Enter the API email first.")
      return
    }
    if (!api && (s.sipUser == "" || s.sipDomain == "")) {
      Alert.show(app, title, "Enter the SIP domain and username first.")
      return
    }
    var password = ""
    if (choice == 2) {
      if (linked && !Confirm.show(app, "Replace the linked %(title)?")) return
      password = MenuUi.promptBytes(app, title, "Password", "", 128, true, help)
      if (password == null || password == "") return
    }
    var result = PasswordManager.waitForSecret_(s.sipSecretStart_(
        api, choice == 2 ? 2 : 0, choice == 2 ? reference : "", password))
    if (result is MenuError) {
      if (result.code != IOErr.cancelled) Alert.show(app, title, result.message)
      return
    }
    if (result.count < 2) {
      Alert.show(app, title, "No matching system credentials.")
      return
    }
    var ref = result[1][0]
    if (choice == 1) {
      var matches = []
      for (i in 1...result.count) matches.add(result[i])
      ref = MenuUi.choice(app, title, matches, reference,
          "# Link System Credential\n\nChoose the stored password to use for this account. Escape keeps the existing setting.")
      if (ref == null) return
    }
    if (ref.bytes.count > 1023) {
      Alert.show(app, title, "The system credential reference is too long.")
      return
    }
    setSipReference_(s, api, ref)
  }

  static setSipReference_(s, api, ref) {
    if (api) {
      s.voipMsPasswordRef_ = ref
    } else {
      s.sipPasswordRef_ = ref
    }
  }

  static sip_(app, s) {
    var routes = ["Premium", "Value"]
    var routeLabel = "Rate route      "
    var minimumWidth = routeLabel.count + MenuUi.choiceWidth(routes) + 4
    var selected = 0
    var view = ChoiceViewState.new()
    while (true) {
      var help = sipHelp_()
      if (s.sipIsVoipMs) help = help + "\n\n" + voipMsHelp_()
      var rows = [
        [0, "SIP domain      %(s.sipDomain)"],
        [1, "SIP username    %(s.sipUser)"],
        [2, "SIP password    " + (s.sipPasswordRef_ == "" ? "Prompt" : "Linked")],
        [3, "Local SIP port  %(s.sipPort)"],
        [4, "D-Modem init    %(s.dModemInit)"],
        [8, "Modem sound     %(yesNo_(s.dModemSound))"]
      ]
      if (s.sipIsVoipMs) {
        rows.add([5, "API email       %(s.voipMsEmail)"])
        rows.add([6, "API password    " + (s.voipMsPasswordRef_ == "" ? "Prompt" : "Linked")])
        rows.add([7, routeLabel + routes[s.voipMsValue ? 1 : 0]])
      }
      var picked = MenuUi.menu(app, "SIP / D-Modem", rows, selected, help, Fn.new {|value|
        selected = value
        if (value == 0 || value == 1) {
          var old = value == 0 ? s.sipDomain : s.sipUser
          var fieldHelp = "# SIP Username\n\nEnter the username from your SIP provider. Changing it clears the password link and keeps the stored credential."
          if (value == 0) {
            fieldHelp = "# SIP Domain\n\nEnter your provider's domain and optional port. Leave both account fields blank for anonymous calls to a SIP URI."
          }
          var next = MenuUi.promptBytes(app, "SIP account", value == 0 ? "Domain" : "Username",
              old, value == 0 ? 64 : 60, false, fieldHelp)
          if (next != null && next != old) {
            s.sipPasswordRef_ = ""
            if (value == 0) {
              s.sipDomain = next
            } else {
              s.sipUser = next
            }
          }
        } else if (value == 8) {
          s.dModemSound = !s.dModemSound
        } else if (value == 5) {
          var email = MenuUi.promptBytes(app, "VoIP.ms API", "Account email", s.voipMsEmail, 254, false, voipMsHelp_())
          if (email != null && email != s.voipMsEmail) {
            s.voipMsEmail = email
            s.voipMsPasswordRef_ = ""
          }
        } else if (value == 7) {
          var route = MenuUi.choice(app, "Rate route", routes, s.voipMsValue ? 1 : 0, voipMsHelp_())
          if (route != null) s.voipMsValue = route == 1
        } else if (value == 2 || value == 6) {
          sipPassword_(app, s, value == 6)
        } else if (value == 3) {
          var next = MenuUi.integer(app, "Local SIP port", "Port", s.sipPort, 1, 65535,
              "# Local SIP Port\n\nEnter the port SyncTERM uses for SIP. The default is 5060. Choose another port if it is busy.")
          if (next != null) s.sipPort = next
        } else {
          var next = MenuUi.promptBytes(app, "D-Modem init", "AT command", s.dModemInit, 1023, false,
              "# D-Modem Init\n\nEnter one AT command, keeping verbose results enabled. The default is ATX3. Individual directory entries can override it.")
          if (next != null) s.dModemInit = next
        }
      }, view, minimumWidth)
      if (picked == null) return
    }
  }

  // A row with no inline value opens a submenu. Keep its description
  // with the row so F1 follows connected mode and the active scaler.
  static programRows_(s, connected, title) {
    if (title == "Program Settings") {
      return [
        [24, "Main Interface", MenuUi.rowName(Menu.mainUiChoices, s.mainUi), "Classic puts settings beside the directory. Retro uses a wide table and tabbed forms. The layout changes when you leave Settings."],
        [1, "Confirm Program Exit", yesNo_(s.confirmClose), "Prompt before exiting SyncTERM"],
        [2, "Prompt to Save", yesNo_(s.promptSave), "Offer to add a temporary connection to the personal directory after disconnecting."],
        [null, "Display", null, "Screen modes, video output, scaling and cursor style"],
        [null, "Audio", null, "Audio output, MIDI and Atari ST key clicks"],
        [null, "Terminal & Input", null, "Scrollback, local shell, mouse wheel and controller mapping"],
        [null, "Modem", null, "Serial device, speed and modem commands" + (hasDModem ? ", SIP and D-Modem" : "")],
        [null, "Directory & Passwords", null, "List location, web lists, encryption and password storage"],
        [null, "TLS Security", null, "Default client certificate and private key for TelnetS"]
      ]
    }
    if (title == "Display") {
      var rows = [
        [3, "Startup Screen Mode", Menu.screenModes[s.startupMode], "Choose the directory display for future launches. Each BBS has its own screen mode."],
        [4, "Video Output Mode", MenuUi.rowName(Menu.outputModes, s.outputMode), "Select how SyncTERM draws its window or uses a text terminal on the next launch. Autodetect tries available methods in order."],
        [5, "Default Cursor Style", Menu.cursorStyles[s.cursorStyle], "Use a blinking or solid block or underline until the BBS changes the cursor. Default follows the video mode."],
        [14, "Scaling", Menu.scalingModes[s.scalingMode], "Enter cycles the options. Blocky preserves rectangular pixels. Pointy smooths diagonals. External delegates to the window system. OpenGL enables scalers and shader presets."]
      ]
      if (s.scalingMode == 3) {
        rows.add([32, "OpenGL scaler", scalerLabel(s), "Choose a scaler or shader preset"])
        if (hasSlangPreset(s)) rows.add([33, "Scaler parameters", null, "Adjust the selected preset. Each preset keeps its own values."])
        rows.add([36, "Bezel", yesNo_(s.openGLBezel), bezelHelp])
      }
      if (!connected) rows.add([18, "Custom Screen Mode", null, "Dimensions, font height and aspect ratio of the custom mode"])
      return rows
    }
    if (title == "Audio") {
      return [
        [6, "Audio Output Mode", audioSummary_(s), "Enable playback methods for bells, effects and music. SyncTERM tries them in order until one works."],
        [22, "MIDI", midiSummary_(s), "Choose how to play MIDI notes. ANSI music falls back to classic tones if no enabled method works."],
        [23, "Atari ST Key Clicks", yesNo_(s.atariStKeyClicks), "Play a click when typing in an Atari ST session"]
      ]
    }
    if (title == "Terminal & Input") {
      return [
        [7, "Scrollback Buffer Lines", s.scrollbackLines, "Set how far back you can review output. The oldest rows drop off first."],
        [13, "TERM For Shell", s.shellTerm, "Tell local shell programs which terminal commands they can use. For basic ANSI behaviour, use `ansi`."],
        [15, "Invert Mouse Wheel", yesNo_(s.invertWheel), "Reverse wheel-up and wheel-down"],
        [25, "Controller Mapping", null, "Assign buttons, sticks, triggers and hats to the inputs a BBS receives"]
      ]
    }
    if (title == "Modem") {
      var rate = s.modemRate == 0 ? "Current" : "%(s.modemRate)bps"
      var rows = [
        [8, "Modem/Comm Device", s.modemDevice, "Identify the serial port connected to the modem, such as COM1."],
        [9, "Modem/Comm Rate", rate, "Set the computer-to-modem speed for entries set to Current. Choose Current here to keep the device speed."],
        [10, "Modem Init String", s.modemInit, "Prepare the modem before dialing. For example, `AT&F` loads factory defaults on Hayes-compatible modems."],
        [11, "Modem Dial String", s.modemDial, "Send this command before the phone number. For example, `ATDT` selects tone dialing."]
      ]
      if (hasDModem) rows.add([37, "SIP / D-Modem", null, "Configure the SIP account and software modem"])
      return rows
    }
    if (title == "Directory & Passwords") {
      var rows = [
        [12, "List Path", s.listPath, "Select which dialing list to use by entering its file path or URI."],
        [null, "Web Lists", null, itemHelp(0)]
      ]
      if (!connected && Menu.encryptionAvailable) rows.add([null, "List Encryption", null, itemHelp(8)])
      rows.add([16, "Key Derivation Shift", s.kdfShift, "Higher values use more time and memory to unlock the list. Changing this rewrites an encrypted list."])
      rows.add([34, "Require System Storage", yesNo_(s.requireSystemPasswords), "Allow only system storage for saved passwords. Move local passwords first. You can still enter a password for one session."])
      rows.add([35, "Default Password Store", passwordStores[s.preferSystemPasswords ? 1 : 0], "Set the first storage option offered for new passwords. Existing passwords stay where they are."])
      return rows
    }
    if (title == "TLS Security") {
      return [
        [19, "TLS Client Certificate", s.tlsClientCert, "Supply a PEM certificate if a TelnetS server requests client authentication. An entry can override the pair. Delete clears this path."],
        [20, "TLS Client Key", s.tlsClientKey, "Supply the matching unencrypted PEM key or leave both paths blank. Delete clears this path."]
      ]
    }
    Fiber.abort("Unknown Program Settings submenu %(title)")
  }

  static program_(app, connected) {
    var state = {"settings": Menu.settings, "refresh": false}
    var views = {}
    var changed = false
    while (true) {
      if (programMenu_(app, state, connected, "Program Settings", views)) changed = true
      if (!changed || Host.safeMode) return changed || state["refresh"]
      var error = state["settings"].save()
      if (error == null) return true
      Alert.show(app, "Program Settings", error.message)
    }
  }

  // Reserve the widest built-in value before the first selection.
  // Longer user text and filenames still participate in normal layout.
  static programValueWidth_(title) {
    if (title == "Program Settings") return MenuUi.choiceWidth(Menu.mainUiChoices)
    if (title == "Display") {
      return MenuUi.choiceWidth(Menu.screenModes + Menu.outputModes +
          Menu.cursorStyles + Menu.scalingModes + builtinScalers_)
    }
    if (title == "Audio") {
      var audio = Menu.audioModes.map {|row| row[1] }.join(", ")
      var midi = Menu.midiModes.map {|row| row[1] }.join(", ")
      return MenuUi.choiceWidth(["<None>", audio, midi])
    }
    if (title == "Terminal & Input") return 2147483647.toString.count
    // Serial rates are unsigned 32-bit values displayed with a bps suffix.
    if (title == "Modem") return "4294967295bps".count
    if (title == "Directory & Passwords") return MenuUi.choiceWidth(passwordStores)
    return 0
  }

  static programMenu_(app, state, connected, title, views) {
    var changed = false
    if (!views.containsKey(title)) views[title] = CascadingMenuList.new()
    var view = views[title]
    var valueWidth = programValueWidth_(title)
    var commands = {}
    if (title == "TLS Security") commands[Key.delete] = ["clear", false]
    while (true) {
      var help = "# %(title)\n\n"
      var rows = []
      view.submenus.clear()
      var s = state["settings"]
      var fields = programRows_(s, connected, title)
      var column = fields.reduce(0) {|width, row| row[2] == null ? width : width.max(row[1].count + 2) }
      for (row in fields) {
        var label = row[1]
        help = help + Help.option_(label, row[3])
        if (row[2] == null) {
          view.submenus.add(label)
        } else {
          label = label + (" " * (column - label.count)) + row[2].toString
        }
        rows.add([row[0] == null ? label : row[0], label])
      }
      help = help + "Enter selects an item. Right Arrow opens a submenu marked >. "
      if (title == "Program Settings") {
        help = help + "Esc or Left Arrow returns to SyncTERM Settings. "
        help = help + (Host.safeMode ? "Safe mode keeps changes in memory." : "Accepted changes update the running configuration and are saved when you leave Program Settings.")
      } else {
        help = help + "Esc or Left Arrow returns to Program Settings."
      }
      var picked = MenuUi.commandChoice(app, title, rows, view.current, help, commands, Fn.new {|result|
        var command = result[0]
        var value = result[1]
        view.current = value
        if (value == "Web Lists" || value == "List Encryption") {
          if (runAction(app, value == "Web Lists" ? 0 : 8, connected)) {
            // Web Lists edits the running settings directly. Keep those
            // edits when another field is applied or the editor saves.
            state["settings"] = Menu.settings
            state["refresh"] = true
          }
          return
        } else if (value is String) {
          if (programMenu_(app, state, connected, value, views)) changed = true
          return
        } else if (command == "clear") {
          if (value == 19) s.tlsClientCert = ""
          if (value == 20) s.tlsClientKey = ""
        } else if (value == 34) {
          s.requireSystemPasswords = !s.requireSystemPasswords
        } else if (value == 35) {
          var next = pickSetting_(app, "Default Password Store", passwordStores, s.preferSystemPasswords ? 1 : 0)
          if (next != null) s.preferSystemPasswords = next == 1
        } else if (value == 25) {
          controllerMapping(app)
        } else if (value == 24) {
          var next = pickSetting_(app, "Main Interface", Menu.mainUiChoices, s.mainUi)
          if (next != null) s.mainUi = next
        } else if (value == 1) {
          s.confirmClose = !s.confirmClose
        } else if (value == 2) {
          s.promptSave = !s.promptSave
        } else if (value == 3) {
          var next = pickSetting_(app, "Startup Screen Mode",
              Menu.screenModeChoices, s.startupMode)
          if (next != null) s.startupMode = next
        } else if (value == 4) {
          var next = pickSetting_(app, "Video Output Mode",
              Menu.outputModes, s.outputMode)
          if (next != null) s.outputMode = next
        } else if (value == 5) {
          var next = pickSetting_(app, "Default Cursor Style",
              Menu.cursorStyles, s.cursorStyle)
          if (next != null) s.cursorStyle = next
        } else if (value == 6) {
          if (audio_(app, s)) changed = true
        } else if (value == 22) {
          if (midi_(app, s)) changed = true
        } else if (value == 23) {
          s.atariStKeyClicks = !s.atariStKeyClicks
        } else if (value == 7) {
          var next = MenuUi.integer(app, "Scrollback Lines",
              "Number of retained lines", s.scrollbackLines, 1,
              2147483647, scrollbackHelp_())
          if (next != null) s.scrollbackLines = next
        } else if (value == 8) {
          var next = MenuUi.promptBytes(app, "Modem/Comm Device", "Serial device",
              s.modemDevice, 1024, false, modemDeviceHelp_())
          if (next != null) s.modemDevice = next
        } else if (value == 9) {
          var next = MenuUi.choice(app, "Modem/Comm Rate",
              Menu.serialRates(s.modemDevice), s.modemRate,
              modemRateHelp_())
          if (next != null) s.modemRate = next
        } else if (value == 10) {
          var next = MenuUi.promptBytes(app, "Modem Init String",
              "Initialization string", s.modemInit, 1023, false,
              modemInitHelp_())
          if (next != null) s.modemInit = next
        } else if (value == 11) {
          var next = MenuUi.promptBytes(app, "Modem Dial String", "Dial string",
              s.modemDial, 1023, false, modemDialHelp_())
          if (next != null) s.modemDial = next
        } else if (value == 37) {
          sip_(app, s)
        } else if (value == 12) {
          var next = MenuUi.promptBytes(app, "List Path", "Path or URI",
              s.listPath, Menu.maxPathLength, false, listPathHelp_())
          if (next != null) s.listPath = next
        } else if (value == 13) {
          var next = MenuUi.promptBytes(app, "TERM For Shell", "Terminal name",
              s.shellTerm, 30, false, shellTermHelp_())
          if (next != null) s.shellTerm = next
        } else if (value == 32) {
          pickScaler(app, s)
        } else if (value == 36) {
          s.openGLBezel = !s.openGLBezel
        } else if (value == 33) {
          if (scalerParameters(app, s, true)) changed = true
        } else if (value == 14) {
          s.scalingMode = (s.scalingMode + 1) % Menu.scalingModes.count
        } else if (value == 15) {
          s.invertWheel = !s.invertWheel
        } else if (value == 16) {
          var next = MenuUi.integer(app, "Key Derivation Work Factor",
              "Cost exponent (8–20)", s.kdfShift, 8, 20, kdfHelp_())
          if (next != null) s.kdfShift = next
        } else if (value == 18 && !connected) {
          if (customMode_(app, s)) changed = true
        } else if (value == 19) {
          var next = pickTlsFile_(app, "TLS Client Certificate",
              s.tlsClientCert)
          if (next != null) s.tlsClientCert = next
        } else if (value == 20) {
          var next = pickTlsFile_(app, "TLS Client Key", s.tlsClientKey)
          if (next != null) s.tlsClientKey = next
        }
        if (s.dirty && applySettings_(app, s)) changed = true
      }, view, column + valueWidth + 4)
      if (picked == null) return changed
    }
  }

  static applySettings_(app, s) {
    var wasDirty = s.dirty
    var error = s.apply()
    var installed = error == null || (wasDirty && !s.dirty)
    if (installed) {
      // Applying settings resets conio's default cursor behind App's cache.
      app.invalidateCursorState()
      app.theme = Theme.current
    }
    if (error == null) return true
    var reloadError = s.reload()
    var message = error.message
    if (reloadError != null) message = message + " " + reloadError.message
    Alert.show(app, "Program Settings", message)
    return installed
  }

  static colors_(app, s) {
    var changed = false
    var selected = 21
    var labels = ["Frame Colour", "Text Colour", "Background Colour",
        "Inverse Colour", "Lightbar Colour", "Lightbar Background"]
    var view = ChoiceViewState.new()
    var minimumWidth = MenuUi.settingsWidth(Menu.colors + Menu.backgroundColors)
    while (true) {
      var rows = [
        [21, settingsLine_(labels[0], Menu.colors[s.frameColor])],
        [22, settingsLine_(labels[1], Menu.colors[s.textColor])],
        [23, settingsLine_(labels[2],
            Menu.backgroundColors[s.backgroundColor])],
        [24, settingsLine_(labels[3],
            Menu.backgroundColors[s.inverseColor])],
        [25, settingsLine_(labels[4], Menu.colors[s.lightbarColor])],
        [26, settingsLine_(labels[5],
            Menu.backgroundColors[s.lightbarBackgroundColor])]
      ]
      var picked = MenuUi.menu(app, "Classic Theme Colours", rows, selected,
          colorsHelp_(), Fn.new {|value|
        selected = value
        editColor_(app, s, value, labels[value - 21])
        if (s.dirty && applySettings_(app, s)) changed = true
      }, view, minimumWidth)
      if (picked == null) return changed
    }
  }

  static editColor_(app, s, which, label) {
    var background = which == 23 || which == 24 || which == 26
    var rows = background ? Menu.backgroundColors : Menu.colors
    var current = s.lightbarBackgroundColor
    if (which == 21) current = s.frameColor
    if (which == 22) current = s.textColor
    if (which == 23) current = s.backgroundColor
    if (which == 24) current = s.inverseColor
    if (which == 25) current = s.lightbarColor
    var value = MenuUi.choice(app, "Color", rows, current, settingHelp_(label))
    if (value == null) return
    if (which == 21) s.frameColor = value
    if (which == 22) s.textColor = value
    if (which == 23) s.backgroundColor = value
    if (which == 24) s.inverseColor = value
    if (which == 25) s.lightbarColor = value
    if (which == 26) s.lightbarBackgroundColor = value
  }

  static customMode_(app, s) {
    var changed = false
    var selected = 0
    var view = ChoiceViewState.new()
    while (true) {
      var rows = [
        [0, settingsLine_("Rows", s.customRows)],
        [1, settingsLine_("Columns", s.customColumns)],
        [2, settingsLine_("Font Size", "8x%(s.customFontHeight)")],
        [3, settingsLine_("Aspect Ratio Width", s.customAspectWidth)],
        [4, settingsLine_("Aspect Ratio Height", s.customAspectHeight)]
      ]
      var picked = MenuUi.menu(app, "Custom Screen Mode", rows, selected,
          customModeHelp_(), Fn.new {|value|
        selected = value
        if (value == 0) {
          var next = MenuUi.integer(app, "Custom Rows", "Rows",
              s.customRows, 14, 255, customRowsHelp_())
          if (next != null) s.customRows = next
        } else if (value == 1) {
          var next = MenuUi.integer(app, "Custom Columns", "Columns",
              s.customColumns, 40, 255, customColumnsHelp_())
          if (next != null) s.customColumns = next
        } else if (value == 2) {
          var choices = [[8, "8x8"], [14, "8x14"], [16, "8x16"]]
          var next = MenuUi.choice(app, "Font Size", choices,
              s.customFontHeight, settingHelp_("Custom Font Height"))
          if (next != null) s.customFontHeight = next
        } else if (value == 3) {
          var next = MenuUi.integer(app, "Custom Aspect Width",
              "Aspect width", s.customAspectWidth, 1, 2147483647,
              customAspectHelp_(true))
          if (next != null) s.customAspectWidth = next
        } else if (value == 4) {
          var next = MenuUi.integer(app, "Custom Aspect Height",
              "Aspect height", s.customAspectHeight, 1, 2147483647,
              customAspectHelp_(false))
          if (next != null) s.customAspectHeight = next
        }
        if (s.dirty && applySettings_(app, s)) changed = true
      }, view, MenuUi.settingsWidth([2147483647]))
      if (picked == null) return changed
    }
  }

  static audio_(app, s) {
    var changed = false
    var selected = null
    var view = ChoiceViewState.new()
    while (true) {
      var rows = []
      for (row in Menu.audioModes) {
        var enabled = (s.audioModes & row[0]) != 0
        rows.add([row[0], "[%(enabled ? "X" : " ")] %(row[1])"])
      }
      var bit = MenuUi.menu(app, "Audio Output Mode", rows, selected,
          audioHelp_(), Fn.new {|value|
        selected = value
        if ((s.audioModes & value) != 0) {
          s.audioModes = s.audioModes & ~value
        } else {
          s.audioModes = s.audioModes | value
        }
        if (applySettings_(app, s)) changed = true
      }, view)
      if (bit == null) return changed
    }
  }

  static midi_(app, s) {
    var changed = false
    var selected = null
    var view = ChoiceViewState.new()
    while (true) {
      var rows = []
      for (row in Menu.midiModes) {
        var enabled = (s.midiModes & row[0]) != 0
        rows.add([row[0], "[%(enabled ? "X" : " ")] %(row[1])"])
      }
      var bit = MenuUi.menu(app, "MIDI", rows, selected,
          "# MIDI\n\nEnable or disable each MIDI library. ANSI music uses the first usable enabled method, with classic tones as its fallback.", Fn.new {|value|
        selected = value
        if ((s.midiModes & value) != 0) {
          s.midiModes = s.midiModes & ~value
        } else {
          s.midiModes = s.midiModes | value
        }
        if (applySettings_(app, s)) changed = true
      }, view)
      if (bit == null) return changed
    }
  }

  static locations_(app) {
    var p = Menu.fileLocations
    var text = "`SyncTERM File Locations`\n\n" +
        "**Global Dialing Directory (Read-Only)**\n" +
        "  %(p["globalList"])\n" +
        "**Personal Dialing Directory**\n  %(p["personalList"])\n" +
        "**Configuration File**\n  %(p["configuration"])\n" +
        "**Default download Directory**\n  %(p["download"])\n" +
        "**Cache Directory**\n  %(p["cache"])\n" +
        "**Global RIP Directory (Read-Only)**\n  %(p["globalRip"])\n" +
        "**SSH Keys File**\n  %(p["keys"])\n" +
        "**Wren Scripts Directory**\n  %(p["scripts"])\n" +
        "**Theme Directory**\n  %(p["themes"])"
    var viewer = Help.new("File Locations", text)
    viewer.preformatted = true
    viewer.fitToScreen(78, 21)
    app.modal(viewer)
  }

  // Most notices wrap prose at 65–80 columns. Treat lines up to half
  // that width as standalone headings or credits, and wide gaps as table
  // columns. Always inspect the previous source line, not the paragraph.
  static licenseContinuation_(previous, line) {
    if (previous.count <= 40 || line == "") return false
    if (previous.contains("    ") || line.contains("    ")) return false
    if (previous.startsWith("---") || line.startsWith("---") ||
        line.startsWith("===") || line.startsWith("Copyright (") ||
        line == "All rights reserved.") return false
    if (previous.contains(": http") || previous.startsWith("https://") ||
        (previous.startsWith("Copyright (") && previous.endsWith(">")) ||
        (previous.endsWith(":") && line.startsWith("http"))) return false

    // Adjacent list items aren't necessarily separated by a blank line.
    if (line.startsWith("* ") || line.startsWith("- ")) return false
    var end = line.indexOf(" ")
    if (end != 2 && end != 3) return true
    var marker = line[0...end]
    if (marker.endsWith(")")) return end == 3 && !marker.startsWith("(")
    if (marker.endsWith(".")) return Num.fromString(marker.trimEnd(".")) == null
    return true
  }

  static licenseBody_(notice) {
    var lines = []
    var previous = ""
    for (source in Popup.splitHardLines_(notice)) {
      var line = source.trim(" \t\f")
      if (licenseContinuation_(previous, line)) {
        lines[-1] = lines[-1] + " " + line
      } else {
        lines.add(source.trimEnd(" \t\f").trimStart("\t"))
      }
      previous = line
    }
    return lines.join("\n")
  }

  static licenses_(app) {
    var notices = Menu.licenses
    var rows = []
    for (i in 0...notices.count) rows.add([i, notices[i][0]])
    var selected = 0
    var view = ChoiceViewState.new()
    while (true) {
      var picked = MenuUi.menu(app, "Licenses", rows, selected,
          "Read the copyright notices and license terms embedded in this executable.",
          Fn.new {|index|
        selected = index
        var viewer = Help.new(notices[index][0], licenseBody_(notices[index][1]))
        viewer.literal = true
        viewer.fitToScreen(78, 21)
        app.modal(viewer)
      }, view)
      if (picked == null) return
    }
  }

  static buildOptions_(app) {
    var lines = ["`SyncTERM Build Options`", ""]
    var last = null
    for (row in Menu.buildOptions) {
      if (row[0] != last) {
        if (last != null) lines.add("")
        if (row[0] != "Terminal") lines.add(row[0])
        last = row[0]
      }
      var indent = "    "
      if (row[0] == "Terminal") indent = ""
      if (row[1] == "Xinerama" || row[1] == "XRandR" ||
          row[1] == "XRender") indent = "        "
      var mark = row[2] ? "[`√`]" : "[ ]"
      lines.add("%(indent)%(mark) %(row[1])")
    }
    var body = lines.join("\n")
    var viewer = Help.new("Build Options", body)
    viewer.preformatted = true
    viewer.fitToScreen(60, 21)
    app.modal(viewer)
  }

  static webLists_(app) {
    var changed = false
    var selected = 0
    var view = ChoiceViewState.new()
    while (true) {
      var rows = []
      var lists = Menu.webLists
      for (i in 0...lists.count) rows.add([i, lists[i][0]])
      rows.add([-1, ""])
      var commands = {}
      commands[Key.insert] = ["insert", true]
      commands[Key.delete] = ["delete", false]
      var picked = MenuUi.commandChoice(app, "Web Lists", rows, selected,
          webListsHelp_(), commands, Fn.new {|result|
        var command = result[0]
        var index = result[1]
        selected = index
        if (command == "insert" ||
            (command == "select" && index == -1)) {
          if (index == -1) index = lists.count
          var initialName = lists.count == 0 ? "SyncTERM BBS List" : ""
          var name = initialName
          while (true) {
            name = MenuUi.prompt(app, "Add Web List", "Name", name, 1024,
                false, "# Web List Name\n\nEnter a unique name for this directory. SyncTERM uses it as the cache filename. System List is reserved.")
            if (name == null || name.count == 0) break
            if (MenuUi.namesEqual(name, "System List")) {
              Alert.show(app, "Add Web List", "Invalid web-list name.")
              continue
            }
            var duplicate = false
            for (list in lists) {
              if (MenuUi.namesEqual(name, list[0])) duplicate = true
            }
            if (!duplicate) break
            Alert.show(app, "Add Web List", "Duplicate web-list name.")
          }
          if (name == null || name.count == 0) return
          var initialUri = ""
          if (lists.count == 0) {
            initialUri = "http://syncterm.bbsdev.net/syncterm.lst"
          }
          var uri = MenuUi.prompt(app, "Add Web List", "URI", initialUri,
              1024, false, webListUriHelp_())
          if (uri == null || uri.count == 0) return
          app.popStatus("Fetching web list (Esc to cancel)")
          var error = Menu.addWebList(name, uri, index)
          app.popStatus(null)
          if (error == null) {
            changed = true
            selected = index
          } else if (error.code != IOErr.cancelled) {
            Alert.show(app, "Web List", error.message)
          }
        } else if (command == "delete") {
          var error = Menu.deleteWebList(index)
          if (error == null) {
            changed = true
            selected = index < Menu.webLists.count ? index : -1
          } else {
            Alert.show(app, "Web List", error.message)
          }
        } else if (command == "select") {
          var uri = MenuUi.prompt(app, "Web List URI", "URI", lists[index][1],
              1024, false, webListUriHelp_())
          if (uri != null) {
            var error = Menu.updateWebList(index, uri)
            if (error == null) {
              changed = true
            } else {
              Alert.show(app, "Web List", error.message)
            }
          }
        }
      }, view)
      if (picked == null) {
        if (Menu.webListsDirty) {
          var error = Menu.saveWebLists()
          if (error != null) Alert.show(app, "Web Lists", error.message)
        }
        return changed
      }
    }
  }

  static amigaFonts_(app) {
    var selected = 0
    var view = ChoiceViewState.new()
    while (true) {
      var families = Menu.amigaFonts
      if (families is Error) {
        Alert.show(app, "Amiga Fonts", families.message)
        return
      }
      var rows = []
      for (i in 0...families.count) {
        var family = families[i]
        var sizes = family.sizes.join(", ")
        rows.add([i, "%(family.name) [%(family.source)] %(sizes)"])
      }
      rows.add([-1, "Install a font family..."])
      var commands = {}
      commands[Key.insert] = ["insert", true]
      commands[Key.delete] = ["delete", false]
      var picked = MenuUi.commandChoice(app, "Amiga Font Management", rows,
          selected, "Install an Amiga .font descriptor and its bitmap strikes. " +
          "Installed strikes override the same bundled name and size. " +
          "Removing a family restores bundled strikes. SkyPix uses exact sizes; " +
          "unavailable sizes use Pearl 8.", commands, Fn.new {|result|
        var command = result[0]
        var index = result[1]
        selected = index
        if (command == "insert" || (command == "select" && index == -1)) {
          var installed = Menu.installAmigaFont()
          if (installed is Error) Alert.show(app, "Amiga Fonts", installed.message)
        } else if (index >= 0) {
          var family = families[index]
          if (command == "delete") {
            if (family.installedSizes.count == 0 && family.source == "bundled") {
              Alert.show(app, "Amiga Fonts", "Bundled fonts cannot be removed.")
            } else if (Confirm.show(app, "Remove installed %(family.name)?")) {
              var error = Menu.removeAmigaFont(family)
              if (error != null) Alert.show(app, "Amiga Fonts", error.message)
            }
          } else {
            var detail = "%(family.name)\nSource: %(family.source)\nSizes: %(family.sizes.join(", "))\nInstalled sizes: %(family.installedSizes.join(", "))"
            if (family.error != null) detail = detail + "\n" + family.error.message
            Alert.show(app, "Amiga Fonts", detail)
          }
        }
      }, view)
      if (picked == null) return
    }
  }

  static fonts_(app) {
    var selected = 0
    var view = ChoiceViewState.new()
    while (true) {
      var fonts = Menu.fonts
      if (fonts == null) {
        Alert.show(app, "Font Management", "The font configuration could not be read.")
        return
      }
      var rows = []
      for (i in 0...fonts.count) rows.add([i, fonts[i].name])
      rows.add([-1, ""])
      var commands = {}
      commands[Key.insert] = ["insert", true]
      commands[Key.delete] = ["delete", false]
      var picked = MenuUi.commandChoice(app, "Font Management", rows,
          selected, fontManagementHelp_(), commands, Fn.new {|result|
        var command = result[0]
        var index = result[1]
        selected = index
        if (command == "insert" ||
            (command == "select" && index == -1)) {
          if (index == -1) index = fonts.count
          if (addFont_(app, fonts, index)) {
            selected = index
            font_(app, index)
          }
        } else if (command == "delete") {
          var error = fonts[index].delete()
          if (error != null) {
            Alert.show(app, "Font Management", error.message)
          } else {
            var remaining = Menu.fonts
            if (remaining != null && index >= remaining.count) selected = -1
          }
        } else if (command == "select") {
          font_(app, index)
        }
      }, view)
      if (picked == null) {
        if (Menu.fontsDirty) {
          var error = Menu.saveFonts()
          if (error != null) {
            Alert.show(app, "Font Management", error.message)
          } else {
            error = Menu.activateFonts()
            if (error != null) Alert.show(app, "Font Management",
                "The font configuration was saved. " + error.message)
          }
        }
        return
      }
    }
  }

  static addFont_(app, fonts, index) {
    if (!Menu.canCreateFont) {
      Alert.show(app, "Font Management",
          "All custom font slots are configured.")
      return false
    }
    var name = MenuUi.prompt(app, "Add Font", "Font name", "", 50,
        false, fontNameHelp_())
    if (name == null || name.count == 0) return false
    var error = fontNameError_(fonts, name, -1)
    if (error != null) {
      Alert.show(app, "Font Management", error)
      return false
    }
    var created = null
    var failure = Fiber.new {
      created = Menu.createFont(name, index)
    }.try()
    if (failure != null) {
      Alert.show(app, "Font Management", failure.toString)
      return false
    }
    if (created is MenuError) {
      Alert.show(app, "Font Management", created.message)
      return false
    }
    return true
  }

  static font_(app, index) {
    var slots = [
      [MenuFontSlot.eightByEight, "8 x 8"],
      [MenuFontSlot.eightByFourteen, "8 x 14"],
      [MenuFontSlot.eightBySixteen, "8 x 16"],
      [MenuFontSlot.twelveByTwenty, "12 x 20"]
    ]
    var selected = -1
    var view = ChoiceViewState.new()
    while (true) {
      var fonts = Menu.fonts
      if (fonts == null || fonts.count == 0) return
      index = ((index % fonts.count) + fonts.count) % fonts.count
      var font = fonts[index]
      var rows = [[-1, "Name: %(font.name)"]]
      for (slot in slots) {
        var path = font.path(slot[0])
        rows.add([slot[0], "%(slot[1])  %(path == null ? "<undefined>" : path)"])
      }
      rows.add([-2, ""])
      var commands = {}
      commands[Key.insert] = ["insert", true]
      commands[Key.delete] = ["delete", false]
      commands[0x5B] = ["previous", true]
      commands[0x5D] = ["next", true]
      var deleted = false
      var picked = MenuUi.commandChoice(app, "Font Details", rows, selected,
          fontDetailsHelp_(), commands, Fn.new {|result|
        var command = result[0]
        var value = result[1]
        selected = value
        if (command == "previous") {
          index = index - 1
        } else if (command == "next") {
          index = index + 1
        } else if (command == "insert" ||
            (command == "select" && value == -2)) {
          if (addFont_(app, fonts, index)) selected = -1
        } else if (command == "delete") {
          var error = font.delete()
          if (error != null) {
            Alert.show(app, "Font Management", error.message)
          } else {
            deleted = true
          }
        } else if (value == -1) {
          var name = MenuUi.prompt(app, "Rename Font", "Font name", font.name,
              50, false, fontNameHelp_())
          if (name == null || MenuUi.namesEqual(name, font.name)) return
          var error = fontNameError_(fonts, name, index)
          if (error != null) {
            Alert.show(app, "Font Management", error)
            return
          }
          var failure = Fiber.new {
            font.name = name
          }.try()
          if (failure != null) Alert.show(app, "Font Management", failure.toString)
        } else {
          app.releaseFocus()
          var title = "%(fontSizeName_(value)) %(font.name)"
          var path = font.path(value)
          var file = Host.pickFile(path == null ? "." : path,
              fontMask_(value), FilePickerOptions.allowEntry, title)
          app.restoreFocus()
          if (file != null) {
            var error = font.setFile(value, file)
            if (error != null) Alert.show(app, "Font Management", error.message)
          }
        }
      }, view)
      if (picked == null || deleted) return
    }
  }

  static canChangePassword_(info) {
    return Menu.encryptionAvailable &&
        ((info.algorithm == MenuEncryption.aes &&
          (info.keyBits == 128 || info.keyBits == 256)) ||
         (info.algorithm == MenuEncryption.chacha20 && info.keyBits == 256))
  }

  static encryption_(app) {
    var info = Menu.encryptionInfo
    if (info == null) {
      Alert.show(app, "List Encryption", "No personal directory is loaded.")
      return false
    }
    var choices = []
    if (canChangePassword_(info)) choices.add([[-1, 0], "Change Password"])
    choices.addAll([
      [[MenuEncryption.chacha20, 0], "Encrypt Using ChaCha20"],
      [[MenuEncryption.aes, 128], "Encrypt Using AES-128"],
      [[MenuEncryption.aes, 256], "Encrypt Using AES-256"],
      [[MenuEncryption.none, 0], "Decrypt"]
    ])
    var title = info.name
    if (info.algorithm != MenuEncryption.none) {
      title = "Currently %(title)"
    }
    var changed = false
    MenuUi.menu(app, title, choices, null, encryptionHelp_(), Fn.new {|picked|
      info = Menu.encryptionInfo
      if (info == null) {
        Alert.show(app, "List Encryption", "No personal directory is loaded.")
        return
      }
      var algorithm = picked[0]
      var keySize = picked[1]
      var password = null
      if (algorithm == -1) {
        if (!canChangePassword_(info)) return
        algorithm = info.algorithm
        keySize = info.keyBits
        password = MenuUi.prompt(app, "List Encryption", "New password", "",
            1023, true, encryptionHelp_())
        if (password == null || password.count == 0) return
      }
      if (Host.safeMode) return
      if (password == null && algorithm != MenuEncryption.none &&
          info.algorithm == MenuEncryption.none) {
        password = MenuUi.prompt(app, "List Encryption", "Password", "",
            1023, true, encryptionHelp_())
        if (password == null || password.count == 0) return
      }
      var error = Menu.setEncryption(algorithm, keySize, password)
      if (error != null) {
        Alert.show(app, "List Encryption", error.message)
        return
      }
      if (algorithm == MenuEncryption.none) {
        __directoryPassword = null
        __passwordChanged = true
      } else if (password != null) {
        __directoryPassword = password
        __passwordChanged = true
      }
      changed = true
    })
    return changed
  }
}
