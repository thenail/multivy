#pragma once

/// Multivy.exe --mcp, or the multivy-mcp.exe alias: an MCP client's server
/// (DESIGN.md section 14), on its stdin and stdout. Started by the AI's client
/// inside an instance - Claude Code in the instance's VS Code - it serves the
/// instance whose job it is in; --instance=<name> names one for a client
/// outside every instance.
namespace Multivy::McpProcess
{
    int Run();
}
