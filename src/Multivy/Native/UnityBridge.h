#pragma once

/// The few words the host has with an instance's Unity Editor through the
/// editor bridge (DESIGN.md section 13). Everything else the bridge offers is
/// the MCP server's, in M4.
namespace Multivy::Native::UnityBridge
{
    /// Asks the editor on this loopback port to quit, as Stop does when
    /// closing its window was not enough: the editor exits cleanly, so it
    /// doesn't offer to recover scene backups next time. Blocks for up to a
    /// few seconds; true when the editor took the request.
    bool AskToQuit(int port);

    /// Asks the editor to save its open scenes and assets (the bridge's
    /// save), as "Save Unity scenes, then stop" does. True when it did. An
    /// untitled scene makes Unity ask for a name: up to two minutes, for the
    /// user to answer.
    bool AskToSave(int port);
}
