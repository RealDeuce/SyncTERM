import "syncterm" for ZIP, Cache, ScriptData, Download, Conn, File, FileError, Hook, IOErr, WON, WONError

class Check {
  static that(value, message) {
    if (!value) Fiber.abort(message)
  }

  static error(result, code) {
    that(result is FileError && result.code == code, "expected %(code), got %(result)")
  }

  static aborts(block) {
    var attempt = Fiber.new { block.call() }
    attempt.try()
    that(attempt.error is String, "expected fiber abort")
  }
}

var files = Download.list
var archive = files["fixture.zip"]
var destination = files["output"]

if (files.containsKey("unavailable")) {
  Check.that(!ZIP.available, "ZIP should be unavailable")
  Check.error(ZIP.entries(archive), IOErr.notSupported)
  Check.error(ZIP.create(Download, "unavailable.zip", {}), IOErr.notSupported)
  Check.error(ZIP.extractAll(archive, destination), IOErr.notSupported)
  Check.error(ZIP.extractFiles(archive, destination, ["nested/data.bin"]), IOErr.notSupported)
  Check.error(ZIP.read(archive, "nested/data.bin"), IOErr.notSupported)
  Check.error(ZIP.readWON(archive, "good.won"), IOErr.notSupported)
} else {
  Check.that(ZIP.available, "ZIP unavailable")
  Check.that(archive.open() == null, "open grant")
  archive.offset = 3
  var entries = ZIP.entries(archive)
  Check.that(entries is List && entries.count == 6, "member count %(entries)")
  Check.that(entries[0]["name"] == "nested/data.bin" && entries[0]["kind"] == "file", "regular entry")
  Check.that(entries[0]["size"] == 512 && entries[0]["compressedSize"] < 512, "byte sizes")
  Check.that(entries[1]["name"] == "empty/" && entries[1]["kind"] == "directory", "directory entry")
  Check.that(entries[5]["name"] == "cafe\u0301.txt", "exact decoded name")
  Check.that(archive.offset == 3 && archive.isOpen && archive.close() == null, "borrowed archive position")

  var data = "\x00\xff" * 256
  Check.that(ZIP.read(archive, "nested/data.bin") == data, "binary decompression")
  Check.that(ZIP.read(archive, "cafe\u0301.txt") == "unicode", "exact Unicode lookup")
  Check.error(ZIP.read(archive, "café.txt"), IOErr.notFound)
  Check.error(ZIP.read(archive, "Nested/data.bin"), IOErr.notFound)
  Check.error(ZIP.read(archive, "nested/data.bin", 511), IOErr.messageTooLarge)
  Check.that(ZIP.read(archive, "nested/data.bin", 512) == data, "explicit limit")
  Check.that(ZIP.read(archive, "empty.bin", 0) == "", "empty file")
  Check.error(ZIP.read(archive, "empty/"), IOErr.isDirectory)
  Check.error(ZIP.read(files["zero.zip"], "empty.bin"), IOErr.invalidFormat)
  Check.that(ZIP.readWON(archive, "good.won")["answer"][0] == 42, "WON value")
  Check.error(ZIP.readWON(archive, "good.won", 0), IOErr.messageTooLarge)
  var bad = ZIP.readWON(archive, "bad.won")
  var wanted = WON.deserialize("[1,")
  Check.that(bad is WONError && bad.code == wanted.code && bad.offset == wanted.offset, "WON error")

  var extraction = ZIP.extractAll(archive, destination)
  Check.that(extraction == null, "complete extraction: %(extraction)")
  Check.that(ZIP.extractFiles(archive, files["select"], ["nested/data.bin", "good.won"]) == null, "member list")
  Check.that(ZIP.extractFiles(archive, files["select"], {"nested/data.bin": "copy.bin"}) == null, "member map")
  Check.that(ZIP.extractFiles(archive, files["select"], []) == null, "empty selection")
  Check.that(ZIP.extractFiles(archive, Cache, {"good.won": "zip-check/manifest.won"}) == null, "Cache grant")
  Check.that(ZIP.extractFiles(archive, ScriptData, {"good.won": "manifest.won"}) == null, "ScriptData grant")
  Check.aborts(Fn.new { ZIP.extractFiles(archive, Cache, {"good.won": "bad name/manifest.won"}) })
  Check.error(ZIP.extractFiles(archive, files["select"], ["empty/"]), IOErr.isDirectory)
  Check.error(ZIP.extractFiles(archive, files["select"], ["absent"]), IOErr.notFound)
  Check.error(ZIP.extractAll(archive, destination), IOErr.alreadyExists)
  Check.that(ZIP.extractFiles(archive, destination, {"good.won": "nested/data.bin"}, true) == null, "overwrite")
  Check.error(ZIP.extractFiles(archive, Download, {"good.won": "fixture.zip"}, true), IOErr.conflict)
  Check.error(ZIP.extractFiles(archive, files["select"],
      {"good.won": "same.bin", "bad.won": "SAME.BIN"}, true), IOErr.conflict)
  Check.error(ZIP.extractFiles(archive, files["select"],
      {"good.won": "prefix", "bad.won": "prefix/member"}, true), IOErr.conflict)
  Check.error(ZIP.extractFiles(archive, files["select"],
      ["good.won", "good.won"], true), IOErr.conflict)

  var corrupt = files["crc.zip"]
  var crc = files["crc-output"]
  Check.error(ZIP.read(corrupt, "bad.bin"), IOErr.invalidFormat)
  Check.error(ZIP.extractAll(corrupt, crc, true), IOErr.invalidFormat)
  Check.that(crc.contains("first.bin") == true && crc.contains("bad.bin") == false &&
      crc.contains("last.bin") == false, "failed overwrite cleanup and batch order")

  var unusual = files["unusual.zip"]
  Check.that(ZIP.entries(unusual)[0]["kind"] == "other", "special member metadata")
  Check.error(ZIP.extractAll(unusual, files["select"]), IOErr.notSupported)
  var invalidName = files["invalid-name.zip"]
  Check.error(ZIP.extractAll(invalidName, files["select"]), IOErr.invalidFormat)
  Check.that(ZIP.extractFiles(invalidName, files["select"], {"../invalid": "safe.txt"}) == null,
      "exact archive identifier mapped to a safe path")
  Check.error(ZIP.read(files["duplicate.zip"], "same.bin"), IOErr.conflict)
  if (files.containsKey("link-tests")) {
    var blocked = ZIP.extractFiles(archive, files["linked"], {"good.won": "directory/written"}, true)
    Check.that(blocked is FileError, "linked directory refused")
    blocked = ZIP.extractFiles(archive, files["linked"], {"good.won": "file"}, true)
    Check.that(blocked is FileError, "linked file refused")
    Check.error(ZIP.extractFiles(archive, files["linked"], {"good.won": "archive-hardlink"}, true),
        IOErr.conflict)
    Check.that(ZIP.extractFiles(archive, files["linked"], {"good.won": "plain-hardlink"}, true) == null,
        "overwrite removes hard link before writing")
    var stale = files["linked"].list["stale"].list["child"]
    Hook.onWire(35) {|byte|
      var refusal = ZIP.extractFiles(archive, stale, {"good.won": "written"})
      Check.that(refusal is FileError, "grant with a replaced ancestor refused")
      Conn.sendText("ZIP-LINK-SWAP-DONE")
      return true
    }
  }

  var source = files["source.bin"]
  Check.that(source.open() == null && source.write("changed") == null, "source grant update")
  source.offset = 2
  var mapped = ZIP.create(Download, "mapped.zip", {"paths/renamed.bin": source, "blank": files["zero.zip"]})
  Check.that(mapped is File && !mapped.isOpen, "create returned closed File: %(mapped)")
  Check.that(source.offset == 2 && source.close() == null, "source grant offset")
  Check.that(ZIP.read(mapped, "paths/renamed.bin") == "changed", "created archive read")
  Check.error(ZIP.create(Download, "mapped.zip", {}), IOErr.alreadyExists)
  var tree = ZIP.create(Download, "tree.zip", files["tree"])
  Check.that(tree is File, "pack directory: %(tree)")
  var empty = ZIP.create(Download, "empty.zip", {})
  Check.that(empty is File && ZIP.entries(empty).count == 0, "empty archive")
  var vanishing = files["vanishing"]
  var missing = vanishing.list["old.bin"]
  Check.that(vanishing.delete("old.bin") == null, "remove source after granting it")
  Check.error(ZIP.create(Download, "failed.zip", {"missing": missing}),
      IOErr.notFound)
  Check.that(Download.contains("failed.zip") == false, "failed creation removed output")

  Check.aborts(Fn.new { ZIP.entries(archive.path) })
  Check.aborts(Fn.new { ZIP.extractAll(archive, archive) })
  Check.aborts(Fn.new { ZIP.extractAll(archive, destination, 1) })
  Check.aborts(Fn.new { ZIP.extractFiles(archive, destination, {"good.won": "../bad"}) })
  Check.aborts(Fn.new { ZIP.read(archive, "good.won", -1) })
  Check.aborts(Fn.new { ZIP.read(archive, "good.won", 0.5) })
  Check.aborts(Fn.new { ZIP.read(archive, "good.won\x00") })
  Check.aborts(Fn.new { ZIP.create(Download, "out/zip", {}) })
  Check.aborts(Fn.new { ZIP.create(Download, "out.zip", {"data": Download}) })
}
Conn.sendText("ZIP-TEST-DONE")
