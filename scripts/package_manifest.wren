// The package VM loads this built-in module directly.
class PackageManifest {
  foreign static parse_(text)
  foreign static url_(value)
  foreign static path_(value)
  foreign static id_(value)
  foreign static name_(value)
  foreign static module_(value)

  static invalid_(message) { Fiber.abort(message) }

  static registry(text) {
    var data = parse_(text)
    if (!(data is Map) || data["schema"] != 1 || !(data["packages"] is List)) {
      invalid_("Expected a schema 1 registry with a packages list")
    }
    var seen = {}
    for (entry in data["packages"]) {
      if (!(entry is Map) || !name_(entry["name"]) || !url_(entry["url"])) {
        invalid_("Every registry entry requires a name and an absolute HTTP(S) ZIP URL")
      }
      if (!entry.containsKey("category")) {
        entry["category"] = "Uncategorized"
      } else if (!name_(entry["category"]) || entry["category"].trim() == "") {
        invalid_("Invalid registry category")
      }
      var url = entry["url"]
      if (seen.containsKey(url)) invalid_("Duplicate registry URL")
      seen[url] = true
    }
    return data["packages"]
  }

  static release(text) {
    var data = parse_(text)
    if (!(data is Map) || data["schema"] != 1 || !id_(data["id"]) ||
        !name_(data["name"]) || !url_(data["url"])) {
      invalid_("Expected a schema 1 manifest with id, name, and canonical URL")
    }
    var version = data["version"]
    if (!(version is Num) || !version.isInteger || version < 1 || version > 9007199254740991) {
      invalid_("Package version must be a positive exact integer")
    }
    if (data.containsKey("versionLabel") && !name_(data["versionLabel"])) invalid_("Invalid version label")
    var files = data["files"]
    if (!(files is List)) invalid_("Expected a list of package payload files")
    var paths = {}
    for (file in files) {
      if (!path_(file) || paths.containsKey(file)) invalid_("Invalid or repeated package payload path")
      paths[file] = true
    }
    var dependencies = data["dependencies"]
    if (!(dependencies is List)) invalid_("Expected a list of dependency URLs")
    var seen = {}
    for (url in dependencies) {
      if (!url_(url) || seen.containsKey(url)) invalid_("Invalid or repeated dependency URL")
      seen[url] = true
    }
    if (data.containsKey("auto")) {
      var events = data["auto"]
      if (!(events is Map)) invalid_("Expected auto to be a map of events")
      for (event in events.keys) {
        if (!["connected", "menu", "picker"].contains(event) || !(events[event] is List)) {
          invalid_("Invalid auto-load event or entry point list")
        }
        var names = {}
        for (module in events[event]) {
          if (!module_(module) || names.containsKey(module) || !paths.containsKey("scripts/%(module).wren")) {
            invalid_("Auto-load entries must name a listed Wren module exactly once per event")
          }
          names[module] = true
        }
      }
    }
    return data
  }
}
