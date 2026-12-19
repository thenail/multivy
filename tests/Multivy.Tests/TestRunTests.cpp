#include "Test.h"
#include "Instances/TestRun.h"

using namespace Multivy::Core;
using namespace Multivy::Core::Instances;

TEST(TestRun_PlayerGetsItsBridgeWindowAndPort)
{
    TestRun run;
    run.Path = LR"(C:\Games\Wild Ride\Wild Ride.exe)";
    run.What = TestRun::Kind::Player;
    run.Port = 47900;
    CHECK_EQ(std::wstring(LR"("C:\Games\Wild Ride\Wild Ride.exe" -multivy-port 47900 -multivy -screen-fullscreen 0)"),
             TestCommandLine(run));
}

TEST(TestRun_PlayerKeepsWhatItsArgumentsSay)
{
    TestRun run;
    run.Path = LR"(C:\Games\Ride.exe)";
    run.Arguments = L"-screen-fullscreen 1 -multivy-port 50000 -level 3";
    run.What = TestRun::Kind::Player;
    run.Port = 47900;
    CHECK_EQ(std::wstring(LR"(C:\Games\Ride.exe -screen-fullscreen 1 -multivy-port 50000 -level 3 -multivy)"),
             TestCommandLine(run));
}

TEST(TestRun_ProgramRunsAsItIs)
{
    TestRun run;
    run.Path = LR"(C:\Windows\System32\charmap.exe)";
    run.Arguments = L"/x";
    CHECK_EQ(std::wstring(LR"(C:\Windows\System32\charmap.exe /x)"), TestCommandLine(run));
}

TEST(TestRun_FreePortSkipsRunsStillGoing)
{
    TestRuns runs;
    TestRun a;
    a.Id = L"t1";
    a.Port = 47900;
    TestRun b;
    b.Id = L"t2";
    b.Port = 47901;
    b.Ended = true;
    runs.Items = { a, b };
    CHECK_EQ(47901, runs.FreePort(47900));
    runs.Items[1].Ended = false;
    CHECK_EQ(47902, runs.FreePort(47900));
    CHECK_EQ(std::wstring(L"t3"), runs.NextId());
}

TEST(TestRun_DropEndedKeepsTheLatest)
{
    TestRuns runs;
    for (int i = 1; i <= 5; ++i)
    {
        TestRun run;
        run.Id = L"t" + std::to_wstring(i);
        run.Ended = i != 3;
        runs.Items.push_back(run);
    }
    runs.DropEnded(2);
    CHECK_EQ(size_t{ 3 }, runs.Items.size());
    CHECK_EQ(std::wstring(L"t3"), runs.Items[0].Id);
    CHECK_EQ(std::wstring(L"t5"), runs.Items[2].Id);
    // Ids go on from the highest, not from the count.
    CHECK_EQ(std::wstring(L"t6"), runs.NextId());
}

TEST(TestRun_RoundTripsThroughJson)
{
    TestRun run;
    run.Id = L"t2";
    run.Request = L"r-17";
    run.Name = L"Ride.exe";
    run.Path = LR"(C:\Games\Ride.exe)";
    run.Arguments = L"-level 3";
    run.What = TestRun::Kind::Player;
    run.Process = 4242;
    run.Started = 133777777777777777ull;
    run.Port = 47903;
    run.Ended = true;
    run.ExitCode = 3221225477u;
    CHECK(run == TestRun::FromJson(run.ToJson()));
}

TEST(TestRun_DesktopNameHasTheRealm)
{
    CHECK_EQ(std::wstring(L"Multivy.i3.Test"), TestDesktopName(L"", L"i3"));
    CHECK_EQ(std::wstring(L"Multivy.Test.i3.Test"), TestDesktopName(L"Test.", L"i3"));
}
