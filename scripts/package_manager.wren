// Loaded only in the package manager VM. Downloaded Wren files are payloads.
class PackageCommands {
  foreign static native_(action, first, second, third)

  static run(action, first, second, third) {
    if (action == "startupUpdates") {
      var registries = native_("registries", null, null, null)
      if (!(registries is List) || !registries[1]) return null
      for (registry in registries[0]) native_("registry", registry[1], true, null)
      return native_("updates", true, null, null)
    }
    if (!["registries", "installed", "registry", "updates", "setRegistry", "startup", "plan",
          "apply", "cancel", "activation", "mode", "remove", "preview", "build"].contains(action)) {
      return "Unknown package manager command"
    }
    return native_(action, first, second, third)
  }
}
