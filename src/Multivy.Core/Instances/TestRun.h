#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "Json.h"

/// Test runs (DESIGN.md section 12): what the AI starts on an instance's test
/// desktop - a hidden desktop of the instance's own - to try what it built: an
/// exe, a Unity player or a packaged app. The host starts and ends them and
/// keeps the list in instances\<id>\tests.json, which the MCP server reads.
namespace Multivy::Core::Instances
{
    struct TestRun
    {
        enum class Kind
        {
            /// Any program, as it is.
            Program,
            /// A Unity player: started with its runtime bridge on (-multivy),
            /// in a window, on a port of its own.
            Player,
            /// A packaged app, by its AppUserModelID.
            Packaged,
        };

        /// "t1", "t2", ...: what test_stop and unity_game take.
        std::wstring Id;
        /// The MCP server's token for the start it asked for, to find its answer.
        std::wstring Request;
        /// The program's file name, or the packaged app's id.
        std::wstring Name;
        /// The program, or the AppUserModelID.
        std::wstring Path;
        std::wstring Arguments;
        Kind What{ Kind::Program };
        uint32_t Process{ 0 };
        uint64_t Started{ 0 };
        /// A player's runtime bridge port; 0 for none.
        int Port{ 0 };
        /// It didn't start: why. A run with an error has no process.
        std::wstring Error;
        /// Its process has ended, with this exit code.
        bool Ended{ false };
        uint32_t ExitCode{ 0 };

        bool operator==(TestRun const&) const = default;
        Json::Value ToJson() const;
        static TestRun FromJson(Json::Value const& value);
    };

    struct TestRuns
    {
        std::vector<TestRun> Items;

        /// A missing or broken file is no runs.
        static TestRuns Load(std::wstring const& path);
        bool Save(std::wstring const& path) const;

        TestRun const* Find(std::wstring const& id) const;
        TestRun* Find(std::wstring const& id);
        TestRun const* ForRequest(std::wstring const& request) const;

        /// The next free id: one past the highest so far.
        std::wstring NextId() const;

        /// The lowest port from base up that no run still going has.
        int FreePort(int base) const;

        /// Ended runs beyond the latest keep dropped, oldest first.
        void DropEnded(size_t keep);
    };

    /// The first port for players on test desktops: 90 past the first
    /// editor's (47900, or 48900 in a test run of Multivy).
    inline int PlayerPortBase(int editorPortBase) { return editorPortBase + 90; }

    /// The command line a run starts with: the program and its arguments; a
    /// player also gets its bridge (-multivy), a window (-screen-fullscreen 0)
    /// and its port (-multivy-port), unless the arguments already say.
    std::wstring TestCommandLine(TestRun const& run);

    /// The name of an instance's test desktop: Multivy.<realm><id>.Test.
    std::wstring TestDesktopName(std::wstring const& realm, std::wstring const& instanceId);

    /// The file an instance's test runs are kept in.
    std::wstring TestRunsPath(std::wstring const& dataDirectory, std::wstring const& instanceId);
}
