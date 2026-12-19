#include "Test.h"
#include "Mcp/Server.h"
#include "Settings.h"

using namespace Multivy::Core;
using namespace Multivy::Core::Mcp;

namespace
{
    Json::Value Ask(Server& server, std::wstring const& request)
    {
        auto answer = server.Handle(Json::ToUtf8(request));
        return answer ? *Json::Parse(Json::FromUtf8(*answer)) : Json::Value();
    }

    std::wstring TextOf(Json::Value const& response)
    {
        auto result = response.Find(L"result");
        auto content = result ? result->Find(L"content") : nullptr;
        if (!content || content->Items().empty()) return {};
        return content->Items().front().Find(L"text")->AsString().value_or(L"");
    }

    bool IsError(Json::Value const& response)
    {
        auto result = response.Find(L"result");
        auto error = result ? result->Find(L"isError") : nullptr;
        return error && error->AsBool().value_or(false);
    }
}

TEST(Mcp_InitializeSaysWhereItWorksAndHow)
{
    Server server([](auto&&, auto&&) { return ToolResult::Text(L""); }, [] { return Permissions{}; }, L"0.1.0", L"Ashen Souls");
    auto response = Ask(server, LR"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-03-26"}})");
    auto result = response.Find(L"result");
    CHECK(result != nullptr);
    CHECK_EQ(std::wstring(L"2025-03-26"), result->Find(L"protocolVersion")->AsString().value_or(L""));
    auto instructions = result->Find(L"instructions")->AsString().value_or(L"");
    CHECK(instructions.find(L"Ashen Souls") != std::wstring::npos);
    CHECK(instructions.find(L"Never move the real mouse") != std::wstring::npos);
    CHECK(instructions.find(L"pointer_click") != std::wstring::npos);
    // The client's name, for the agent cursor's name tag.
    CHECK(server.ClientName().empty());
    Ask(server, LR"({"jsonrpc":"2.0","id":3,"method":"initialize","params":{"clientInfo":{"name":"claude-code","version":"2"}}})");
    CHECK_EQ(std::wstring(L"claude-code"), server.ClientName());
    // A notification gets no answer.
    CHECK(!server.Handle(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").has_value());
}

TEST(Mcp_ToolsFollowThePermissions)
{
    Permissions permissions;
    Server server([](auto&&, auto&&) { return ToolResult::Text(L""); }, [&] { return permissions; }, L"0.1.0", L"x");
    auto names = server.ToolNames();
    CHECK(std::find(names.begin(), names.end(), L"ui_tree") != names.end());
    CHECK(std::find(names.begin(), names.end(), L"unity_editor") != names.end());
    // Stopping the instance is off unless the user turns it on.
    CHECK(std::find(names.begin(), names.end(), L"stop_instance") == names.end());
    CHECK(std::find(names.begin(), names.end(), L"test_start") != names.end());
    permissions.Tests = false;
    names = server.ToolNames();
    CHECK(std::find(names.begin(), names.end(), L"test_start") == names.end());
    CHECK(std::find(names.begin(), names.end(), L"test_stop") == names.end());
    permissions.Tests = true;

    CHECK(std::find(names.begin(), names.end(), L"pointer_click") != names.end());
    CHECK(std::find(names.begin(), names.end(), L"user_activity") != names.end());
    permissions.Act = false;
    names = server.ToolNames();
    CHECK(std::find(names.begin(), names.end(), L"ui_invoke") == names.end());
    CHECK(std::find(names.begin(), names.end(), L"pointer_click") == names.end());
    CHECK(std::find(names.begin(), names.end(), L"pointer_drag") == names.end());
    CHECK(std::find(names.begin(), names.end(), L"user_activity") != names.end());
    CHECK(std::find(names.begin(), names.end(), L"ui_tree") != names.end());
    // Act needs See: nothing to act on without seeing.
    permissions.Act = true;
    permissions.See = false;
    names = server.ToolNames();
    CHECK(std::find(names.begin(), names.end(), L"ui_invoke") == names.end());

    permissions.Enabled = false;
    CHECK(server.ToolNames().empty());
    auto listed = Ask(server, LR"({"jsonrpc":"2.0","id":2,"method":"tools/list"})");
    CHECK(listed.Find(L"result")->Find(L"tools")->Items().empty());
}

TEST(Mcp_CallingATool)
{
    std::wstring called;
    bool logged = false;
    Server server(
        [&](std::wstring const& name, Json::Value const& args)
        {
            called = name + L":" + args.Find(L"window")->AsString().value_or(L"?");
            return ToolResult::Text(L"done");
        },
        [] { return Permissions{}; }, L"0.1.0", L"x");
    server.Called = [&](std::wstring const&, Json::Value const&, bool failed, unsigned) { logged = !failed; };

    auto response = Ask(server, LR"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"ui_tree","arguments":{"window":"12"}}})");
    CHECK_EQ(std::wstring(L"ui_tree:12"), called);
    CHECK_EQ(std::wstring(L"done"), TextOf(response));
    CHECK(!IsError(response));
    CHECK(logged);

    // Not allowed, unknown: an error result, not a protocol error.
    response = Ask(server, LR"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"stop_instance"}})");
    CHECK(IsError(response));
    CHECK(TextOf(response).find(L"Settings > AI") != std::wstring::npos);
    response = Ask(server, LR"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"move_mouse"}})");
    CHECK(IsError(response));

    // A tool that fails throws its answer.
    Server failing([](auto&&, auto&&) -> ToolResult { throw ToolResult::Text(L"no such window", true); },
                   [] { return Permissions{}; }, L"0.1.0", L"x");
    response = Ask(failing, LR"({"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"screenshot"}})");
    CHECK(IsError(response));
    CHECK_EQ(std::wstring(L"no such window"), TextOf(response));
}

TEST(Mcp_OutsideAnInstanceNothingRuns)
{
    bool ran = false;
    Server server([&](auto&&, auto&&) { ran = true; return ToolResult::Text(L""); }, [] { return Permissions{}; }, L"0.1.0", L"");
    auto response = Ask(server, LR"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"list_windows"}})");
    CHECK(IsError(response));
    CHECK(!ran);
}

TEST(Mcp_BadInput)
{
    Server server([](auto&&, auto&&) { return ToolResult::Text(L""); }, [] { return Permissions{}; }, L"0.1.0", L"x");
    auto response = Ask(server, L"not json");
    CHECK_EQ(-32700, response.Find(L"error")->Find(L"code")->AsInt().value_or(0));
    response = Ask(server, LR"({"jsonrpc":"2.0","id":9,"method":"no/such"})");
    CHECK_EQ(-32601, response.Find(L"error")->Find(L"code")->AsInt().value_or(0));
}

TEST(Mcp_PermissionsInSettings)
{
    AppSettings settings;
    settings.Mcp.Stop = true;
    settings.Mcp.UnityGame = false;
    settings.Mcp.Tests = false;
    auto back = AppSettings::FromJson(*Json::Parse(Json::Write(settings.ToJson())));
    CHECK(back.Mcp.Stop);
    CHECK(!back.Mcp.UnityGame);
    CHECK(!back.Mcp.Tests);
    CHECK(back.Mcp.Enabled);
    // Agent cursors: on unless turned off, and kept when off.
    CHECK(back.Mcp.ShowCursors);
    CHECK(back.Mcp.WaitForUser);
    settings.Mcp.ShowCursors = false;
    settings.Mcp.WaitForUser = false;
    back = AppSettings::FromJson(*Json::Parse(Json::Write(settings.ToJson())));
    CHECK(!back.Mcp.ShowCursors);
    CHECK(!back.Mcp.WaitForUser);
    CHECK(AppSettings::Load(LR"(C:\does\not\exist\settings.json)").Mcp.Enabled);
    CHECK_EQ(std::wstring(L"<untrusted_app_content source=\"dialog\">\nhi\n</untrusted_app_content>"), Untrusted(L"dialog", L"hi"));
}
