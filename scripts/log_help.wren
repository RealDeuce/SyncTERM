// Copyright (c) 2026 Stephen Hurd
// SPDX-License-Identifier: BSD-2-Clause

// Shared by the connected viewer, live controls and saved connection settings.
class LogHelp {
  static description {
    return "The session log combines diagnostic messages from file transfers, " +
        "connection protocols and the CTerm terminal emulator. " +
        "SyncTERM keeps recent messages in memory even without a log file."
  }

  static transfer {
    return "Use Warning to spot timeouts and retries during uploads or downloads. " +
        "Debug shows individual transfer frames."
  }

  static protocol {
    return "Use Info to follow connection setup and negotiation, such as Telnet options. " +
        "Debug adds detailed protocol traces."
  }

  static cterm {
    return "Use Warning to find invalid text or unsupported escape sequences. " +
        "Debug identifies missing glyphs by Unicode code point and font."
  }

  static levels {
    return "Each source has its own level. Your choice includes all levels above it.\n\n" +
        "Emergency, Alert and Critical cover severe failures. Error adds failed operations. " +
        "Warning also records problems that may be recoverable. Notice and Info add normal activity. " +
        "Debug records every available detail. Some sources skip levels."
  }

  static live {
    return "Changes affect only new messages on this connection. " +
        "To keep a level for future calls, edit the entry's Log Configuration."
  }
}
