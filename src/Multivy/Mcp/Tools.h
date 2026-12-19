#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>
#include <functional>
#include "Instances/Instance.h"
#include "Instances/TestRun.h"
#include "Mcp/Server.h"

struct IUIAutomation;
struct IUIAutomationElement;

/// What the MCP server's tools do (DESIGN.md section 14), for the instance
/// the server runs in. Everything goes through UI Automation, window
/// messages, PrintWindow and the Unity bridges: nothing touches the real
/// mouse or keyboard.
namespace Multivy::Mcp
{
    class Tools
    {
    public:
        /// instance: the instance served; dataDirectory: where instances.json is.
        Tools(Core::Instances::Instance instance, std::wstring dataDirectory);
        ~Tools();

        Core::Mcp::ToolResult Call(std::wstring const& name, Core::Json::Value const& args);

        /// The MCP client's name (from initialize), for the agent cursor's
        /// name tag.
        std::function<std::wstring()> ClientName;

    private:
        // what the instance has now
        Core::Instances::Instance Fresh();
        std::vector<unsigned long> Processes();
        bool InInstance(unsigned long processId);
        struct WindowInfo
        {
            HWND Hwnd{};
            std::wstring Title;
            std::wstring Program;
            bool Dialog{ false };
            bool Shown{ false };
            /// On the test desktop: the run it belongs to ("t1"), or "test".
            std::wstring Run;
        };
        std::vector<WindowInfo> Windows();
        HWND WindowArg(Core::Json::Value const& args, wchar_t const* name, bool required);
        void RefuseIfPaused();

        // the test desktop (DESIGN.md section 12)
        HDESK TestDesk();
        /// The test desktop for one of its windows, null for one of this desktop.
        HDESK DesktopOf(HWND hwnd);
        Core::Instances::TestRuns Runs();
        /// UI Automation from a thread on the window's desktop: Windows only
        /// lets UI Automation, window messages and PrintWindow reach windows
        /// of the caller's own desktop. Nothing in work may throw.
        void WithUia(HDESK desktop, std::function<void(IUIAutomation*)> const& work);

        // see
        Core::Mcp::ToolResult InstanceInfo();
        Core::Mcp::ToolResult ListWindows();
        Core::Mcp::ToolResult Screenshot(Core::Json::Value const& args);
        Core::Mcp::ToolResult UiTree(Core::Json::Value const& args);
        // act
        Core::Mcp::ToolResult Act(std::wstring const& tool, Core::Json::Value const& args);
        // dialogs
        Core::Mcp::ToolResult ListDialogs();
        Core::Mcp::ToolResult AnswerDialog(Core::Json::Value const& args);
        std::wstring DescribeDialog(HWND dialog);
        // unity
        Core::Mcp::ToolResult UnityEditor(Core::Json::Value const& args);
        Core::Mcp::ToolResult UnityGame(Core::Json::Value const& args);
        // launch, close, stop
        Core::Mcp::ToolResult LaunchApp(Core::Json::Value const& args);
        Core::Mcp::ToolResult CloseWindow(Core::Json::Value const& args);
        Core::Mcp::ToolResult StopInstance(Core::Json::Value const& args);
        // test runs
        Core::Mcp::ToolResult TestStart(Core::Json::Value const& args);
        Core::Mcp::ToolResult TestStop(Core::Json::Value const& args);
        // agent cursors (DESIGN.md milestone M5.5)
        Core::Mcp::ToolResult Pointer(std::wstring const& tool, Core::Json::Value const& args);
        Core::Mcp::ToolResult UserActivity();
        Core::Mcp::Permissions Settings();
        /// Waits while the user works in the app the window belongs to (the
        /// setting "Agents wait while I work"); fails after a while.
        void WaitForUser(HWND window);
        /// Moves this agent's cursor to a screen point (physical pixels) over
        /// the window, gliding there first; press: shows a press. Only for
        /// windows on the user's screen, and when the user wants cursors.
        void ShowCursor(HWND window, POINT at, bool press);

        Core::Instances::Instance m_instance;
        std::wstring m_data;
        IUIAutomation* m_uia{};
        /// The elements of the latest ui_tree, by id, with their desktop.
        struct Element
        {
            IUIAutomationElement* Ptr{};
            HDESK Desktop{};
            /// The top-level window ui_tree walked it from.
            HWND Window{};
        };
        std::map<std::wstring, Element> m_elements;
        /// UI Automation for the test desktop, made there.
        IUIAutomation* m_testUia{};
        int m_requests{ 0 };
        void ForgetElements();
    };
}
