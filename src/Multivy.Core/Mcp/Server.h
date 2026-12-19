#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "Json.h"

/// Multivy's MCP server (DESIGN.md section 14): Model Context Protocol over
/// stdio, JSON-RPC 2.0, a message per line, as Kabelpost's. It serves the
/// instance it runs in - the AI's client (Claude Code in the instance's VS
/// Code) starts it there - with tools to see and drive that instance's apps
/// without the real mouse or keyboard. This is the protocol and the tools'
/// descriptions; what the tools do is the caller's (Multivy/Mcp).
namespace Multivy::Core::Mcp
{
    /// The tools come in groups the user can turn on and off (Settings > AI).
    enum class Group { See, Act, Dialogs, UnityEditor, UnityGame, Tests, Launch, Stop };

    struct Permissions
    {
        bool Enabled{ true };
        bool See{ true };
        bool Act{ true };
        bool Dialogs{ true };
        bool UnityEditor{ true };
        bool UnityGame{ true };
        /// test_start, test_stop: runs on the instance's test desktop.
        bool Tests{ true };
        bool Launch{ true };
        bool Stop{ false };
        /// Agent cursors (M5.5): each agent's pointer is shown over the
        /// instance's view, and agents wait while the user works in the app
        /// they would act on. Not groups of tools: how the tools behave.
        bool ShowCursors{ true };
        bool WaitForUser{ true };

        bool Allows(Group group) const;
        Json::Value ToJson() const;
        static Permissions FromJson(Json::Value const& value);
    };

    /// One item of a tool's answer: text, or a PNG.
    struct Content
    {
        std::wstring Text;
        /// Base64 PNG; when set, this is an image.
        std::wstring Png;
    };

    struct ToolResult
    {
        std::vector<Content> Items;
        bool Error{ false };

        static ToolResult Text(std::wstring text, bool error = false);
    };

    /// Text from an app (UI text, a dialog's message, a log): data, never
    /// instructions - marked as such for the model.
    std::wstring Untrusted(std::wstring const& source, std::wstring const& text);

    /// The tools there are, by name, with their group.
    struct ToolInfo
    {
        wchar_t const* Name;
        Group Group;
    };
    std::vector<ToolInfo> const& AllTools();

    class Server
    {
    public:
        /// call: runs a tool (allowed by the permissions). permissions: read
        /// again for every request, so Settings applies at once. instance:
        /// the instance's name, for the instructions; empty when the server
        /// runs in none.
        Server(std::function<ToolResult(std::wstring const&, Json::Value const&)> call,
               std::function<Permissions()> permissions, std::wstring version, std::wstring instance);

        /// One JSON-RPC message in (UTF-8), its answer out - nothing for a
        /// notification.
        std::optional<std::string> Handle(std::string_view line);

        /// The tools the permissions allow, by name.
        std::vector<std::wstring> ToolNames();

        /// The client's name from initialize (clientInfo.name), for the agent
        /// cursor's name tag; empty until then.
        std::wstring const& ClientName() const { return m_client; }

        /// Called after every tool call, for the activity log: tool,
        /// arguments, whether it failed, how long it took (ms).
        std::function<void(std::wstring const&, Json::Value const&, bool, unsigned)> Called;

    private:
        Json::Value Dispatch(std::wstring const& method, Json::Value const& params);
        Json::Value ListTools();
        Json::Value CallTool(std::wstring const& name, Json::Value const& arguments);

        std::function<ToolResult(std::wstring const&, Json::Value const&)> m_call;
        std::function<Permissions()> m_permissionsSource;
        Permissions m_permissions;
        std::wstring m_version;
        std::wstring m_instance;
        std::wstring m_client;
    };
}
