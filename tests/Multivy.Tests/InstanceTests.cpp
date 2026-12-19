#include "Test.h"
#include "Instances/Instance.h"
#include "Json.h"

#include <windows.h>
#include <set>

using namespace Multivy::Core;
using namespace Multivy::Core::Instances;

namespace
{
    Pin CodePin()
    {
        return { L"Visual Studio Code", LR"(C:\Users\u\AppData\Local\Programs\Microsoft VS Code\Code.exe)", L"",
                 LR"(C:\Users\u\AppData\Local\Programs\Microsoft VS Code)", L"Visual Studio Code.lnk" };
    }
}

TEST(Instances_AddHandsOutIdsSlotsAndColours)
{
    InstanceList list;
    auto& a = list.Add(L"  Ashen Souls ", LR"(C:\Dev\Ashen Souls)", {});
    CHECK_EQ(std::wstring(L"i1"), a.Id);
    CHECK_EQ(std::wstring(L"Ashen Souls"), a.Name);
    CHECK_EQ(0, a.Slot);
    CHECK_EQ(47810, a.EditorPort());
    CHECK_EQ(47811, a.RuntimePort());
    CHECK_EQ(Palette()[0], a.Color);

    auto& b = list.Add(L"WattStrada", L"", {});
    CHECK_EQ(std::wstring(L"i2"), b.Id);
    CHECK_EQ(1, b.Slot);
    CHECK_EQ(47812, b.EditorPort());
    CHECK_EQ(Palette()[1], b.Color);
}

TEST(Instances_IdsAreNotReusedButSlotsAre)
{
    InstanceList list;
    list.Add(L"One", L"", {});
    list.Add(L"Two", L"", {});
    CHECK(list.Remove(L"i1"));
    auto& three = list.Add(L"Three", L"", {});
    // A fresh id - a job or folder left by i1 is not mistaken for it - but
    // the free slot, so the ports stay low.
    CHECK_EQ(std::wstring(L"i3"), three.Id);
    CHECK_EQ(0, three.Slot);
}

TEST(Instances_NameProblems)
{
    InstanceList list;
    list.Add(L"Ashen Souls", L"", {});
    CHECK(NameProblem(list.Items, L"   ").has_value());
    CHECK(NameProblem(list.Items, std::wstring(41, L'x')).has_value());
    CHECK(NameProblem(list.Items, L"ashen souls").has_value());
    CHECK(!NameProblem(list.Items, L"WattStrada").has_value());
    // Renaming an instance to its own name, in another case, is fine.
    CHECK(!NameProblem(list.Items, L"ASHEN SOULS", L"i1").has_value());
}

TEST(Instances_JsonRoundTrip)
{
    InstanceList list;
    list.Add(L"Ashen Souls", LR"(C:\Dev\Ashen Souls)", { CodePin(), { L"File Explorer", L"", L"", L"", L"File Explorer.lnk" } });
    list.Add(L"Åäö – \"quoted\"", L"", {});

    auto text = Json::Write(list.ToJson());
    auto back = InstanceList::FromJson(*Json::Parse(text));
    CHECK(back.Items == list.Items);
}

TEST(Instances_LoadIsForgiving)
{
    CHECK(InstanceList::FromJson(*Json::Parse(L"{}")).Items.empty());
    // No id: dropped. A duplicate id: the first kept.
    auto list = InstanceList::FromJson(*Json::Parse(
        LR"({"instances":[{"name":"x"},{"id":"i1","name":"A"},{"id":"i1","name":"B"}]})"));
    CHECK_EQ(size_t(1), list.Items.size());
    CHECK_EQ(std::wstring(L"A"), list.Items[0].Name);
    CHECK(InstanceList::Load(LR"(C:\does\not\exist\instances.json)").Items.empty());
}

TEST(Instances_SaveAndLoad)
{
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    std::wstring path = std::wstring(temp) + L"multivy-tests\\instances.json";
    InstanceList list;
    list.Add(L"Ashen Souls", L"", { CodePin() });
    CHECK(list.Save(path));
    CHECK(InstanceList::Load(path).Items == list.Items);
    DeleteFileW(path.c_str());
}

TEST(Instances_QuoteArgument)
{
    CHECK_EQ(std::wstring(L"plain"), QuoteArgument(L"plain"));
    CHECK_EQ(std::wstring(L"\"\""), QuoteArgument(L""));
    CHECK_EQ(std::wstring(LR"("C:\Program Files\x.exe")"), QuoteArgument(LR"(C:\Program Files\x.exe)"));
    // A trailing backslash before the closing quote is doubled, or it would
    // escape the quote.
    CHECK_EQ(std::wstring(LR"("C:\My Dir\\")"), QuoteArgument(LR"(C:\My Dir\)"));
    CHECK_EQ(std::wstring(LR"("say \"hi\"")"), QuoteArgument(LR"(say "hi")"));
}

TEST(Instances_LaunchForVsCodeUsesTheInstancesProfile)
{
    InstanceList list;
    auto& instance = list.Add(L"Ashen Souls", LR"(C:\Dev\Ashen Souls)", { CodePin() });
    auto launch = LaunchFor(instance.Taskbar[0], instance, { LR"(C:\Users\u\AppData\Local\Multivy)" });
    CHECK(launch.has_value());
    CHECK_EQ(std::wstring(LR"("C:\Users\u\AppData\Local\Programs\Microsoft VS Code\Code.exe" --user-data-dir )"
                          LR"(C:\Users\u\AppData\Local\Multivy\instances\i1\vscode --new-window "C:\Dev\Ashen Souls")"),
             launch->CommandLine);
}

TEST(Instances_LaunchForOtherPins)
{
    InstanceList list;
    auto& instance = list.Add(L"Game", LR"(C:\Dev\Game)", {});
    Pin spotify{ L"Spotify", LR"(C:\Users\u\AppData\Roaming\Spotify\Spotify.exe)", L"", L"", L"" };
    auto launch = LaunchFor(spotify, instance, { L"D" });
    CHECK_EQ(std::wstring(LR"(C:\Users\u\AppData\Roaming\Spotify\Spotify.exe)"), launch->CommandLine);
    // No folder of its own: the instance's.
    CHECK_EQ(std::wstring(LR"(C:\Dev\Game)"), launch->WorkingDirectory);

    Pin withArgs{ L"Sandbox", LR"(C:\Program Files\Google\Chrome\Application\chrome_proxy.exe)",
                  LR"(--profile-directory="Profile 4" --app-id=abc)", LR"(C:\Program Files\Google\Chrome\Application)", L"" };
    launch = LaunchFor(withArgs, instance, { L"D" });
    CHECK_EQ(std::wstring(LR"("C:\Program Files\Google\Chrome\Application\chrome_proxy.exe" --profile-directory="Profile 4" --app-id=abc)"),
             launch->CommandLine);
    CHECK_EQ(withArgs.WorkingDirectory, launch->WorkingDirectory);

    // A pin with neither a program nor an app behind it.
    CHECK(!LaunchFor({ L"Somewhere", L"", L"", L"", L"x.lnk", L"Some.Place" }, instance, { L"D" }).has_value());
}

TEST(Instances_LaunchForAStoreApp)
{
    InstanceList list;
    auto& instance = list.Add(L"Game", LR"(C:\Dev\Game)", {});
    Pin paint{ L"Paint", L"", L"", L"", L"Paint.lnk", L"Microsoft.Paint_8wekyb3d8bbwe!App" };
    CHECK(AppOf(paint) == App::Packaged);
    auto launch = LaunchFor(paint, instance, { L"D" });
    CHECK(launch.has_value());
    CHECK_EQ(paint.AppId, launch->AppUserModelId);
    CHECK(launch->CommandLine.empty());
}

TEST(Instances_BrowsersGetAProfileOfTheInstancesOwn)
{
    InstanceList list;
    auto& instance = list.Add(L"Game", LR"(C:\Dev\Game)", {});
    Pin chrome{ L"Google Chrome", LR"(C:\Program Files\Google\Chrome\Application\chrome.exe)" };
    CHECK(AppOf(chrome) == App::Browser);
    CHECK(AppOf({ L"Edge", LR"(C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe)" }) == App::Browser);
    auto launch = LaunchFor(chrome, instance, { LR"(C:\Data)" });
    CHECK_EQ(std::wstring(LR"(C:\Data\instances\i1\apps\chrome)"), launch->Profile);
    CHECK_EQ(std::wstring(LR"("C:\Program Files\Google\Chrome\Application\chrome.exe" --user-data-dir=C:\Data\instances\i1\apps\chrome)"
                          LR"( --no-first-run --no-default-browser-check)"),
             launch->CommandLine);

    Pin firefox{ L"Firefox", LR"(C:\Program Files\Mozilla Firefox\firefox.exe)" };
    CHECK(AppOf(firefox) == App::Firefox);
    launch = LaunchFor(firefox, instance, { LR"(C:\My Data)" });
    CHECK_EQ(std::wstring(LR"("C:\Program Files\Mozilla Firefox\firefox.exe" -profile "C:\My Data\instances\i1\apps\firefox" -no-remote)"),
             launch->CommandLine);
}

TEST(Instances_ElectronAppsAndConsolePrograms)
{
    InstanceList list;
    auto& instance = list.Add(L"Game", LR"(C:\Dev\Game)", {});
    Pin slack{ L"Slack", LR"(C:\Apps\Slack\slack.exe)", L"--startup" };
    LaunchContext electron{ LR"(C:\Data)" };
    electron.Electron = true;
    auto launch = LaunchFor(slack, instance, electron);
    CHECK_EQ(std::wstring(LR"(C:\Apps\Slack\slack.exe --user-data-dir=C:\Data\instances\i1\apps\slack --startup)"),
             launch->CommandLine);

    // Not handed to Windows Terminal: conhost.exe hosts it, in the instance.
    Pin shell{ L"PowerShell", LR"(C:\WINDOWS\System32\WindowsPowerShell\v1.0\powershell.exe)", L"-NoExit -File x.ps1" };
    LaunchContext console{ L"D" };
    console.Console = true;
    console.ConsoleHost = LR"(C:\WINDOWS\System32\conhost.exe)";
    launch = LaunchFor(shell, instance, console);
    CHECK_EQ(std::wstring(LR"(C:\WINDOWS\System32\conhost.exe C:\WINDOWS\System32\WindowsPowerShell\v1.0\powershell.exe -NoExit -File x.ps1)"),
             launch->CommandLine);
    CHECK(launch->Profile.empty());
}

TEST(Instances_WhatAPinStarts)
{
    CHECK(AppOf(CodePin()) == App::VsCode);
    CHECK(AppOf({ L"Unity Hub", LR"(C:\Program Files\Unity Hub\Unity Hub.exe)" }) == App::Unity);
    CHECK(AppOf({ L"File Explorer", L"", L"", L"", L"File Explorer.lnk", L"Microsoft.Windows.Explorer" }) == App::Folders);
    CHECK(AppOf({ L"Spotify", LR"(C:\Spotify\Spotify.exe)" }) == App::Program);
    CHECK(AppOf({ L"Calculator", L"" }) == App::None);
    // Hub's pin shows as Unity: it starts the editor.
    CHECK_EQ(std::wstring(L"Unity"), Normalized({ L"Unity Hub", LR"(C:\Program Files\Unity Hub\Unity Hub.exe)" }).Name);
    CHECK_EQ(std::wstring(L"Spotify"), Normalized({ L"Spotify", LR"(C:\Spotify\Spotify.exe)" }).Name);
}

TEST(Instances_LaunchForUnityStartsTheEditorWithTheInstancesPorts)
{
    InstanceList list;
    list.Add(L"First", L"", {});
    auto& instance = list.Add(L"Ashen Souls", LR"(C:\Dev\Ashen Souls)", {});
    Pin unity{ L"Unity", LR"(C:\Program Files\Unity Hub\Unity Hub.exe)" };
    LaunchContext context{ L"D", L"", LR"(C:\Program Files\Unity\Hub\Editor\6000.3.10f1\Editor\Unity.exe)" };

    auto launch = LaunchFor(unity, instance, context, LR"(C:\Dev\Ashen Souls)");
    CHECK(launch.has_value());
    CHECK_EQ(std::wstring(LR"("C:\Program Files\Unity\Hub\Editor\6000.3.10f1\Editor\Unity.exe" -projectPath "C:\Dev\Ashen Souls")"
                          LR"( -multivy-editor-port 47812 -multivy-port 47813 -multivy-sound -multivy-fps -1)"),
             launch->CommandLine);
    CHECK_EQ(std::wstring(LR"(C:\Dev\Ashen Souls)"), launch->WorkingDirectory);
    CHECK_EQ(std::wstring(LR"(C:\Dev\Ashen Souls)"), launch->Target);

    // No project, or no editor for it: nothing to start.
    CHECK(!LaunchFor(unity, instance, context).has_value());
    CHECK(!LaunchFor(unity, instance, { L"D" }, LR"(C:\Dev\Ashen Souls)").has_value());
}

TEST(Instances_LaunchForTheFolderView)
{
    InstanceList list;
    auto& instance = list.Add(L"Game", LR"(C:\Dev\Game)", {});
    Pin folders{ L"File Explorer", L"", L"", L"", L"File Explorer.lnk", L"Microsoft.Windows.Explorer" };
    LaunchContext context{ L"D", LR"(C:\Program Files\Multivy\Multivy.exe)", L"", LR"(C:\Users\u)" };

    auto launch = LaunchFor(folders, instance, context);
    CHECK_EQ(std::wstring(LR"("C:\Program Files\Multivy\Multivy.exe" --folder=C:\Dev\Game)"), launch->CommandLine);
    CHECK_EQ(std::wstring(LR"(C:\Dev\Game)"), launch->Target);
    launch = LaunchFor(folders, instance, context, LR"(C:\Dev\Game\My Assets)");
    CHECK_EQ(std::wstring(LR"("C:\Program Files\Multivy\Multivy.exe" "--folder=C:\Dev\Game\My Assets")"), launch->CommandLine);
    CHECK_EQ(std::wstring(LR"(C:\Dev\Game\My Assets)"), launch->Target);

    // No folder of its own: the user's.
    auto& bare = list.Add(L"Bare", L"", {});
    CHECK_EQ(std::wstring(LR"(C:\Users\u)"), LaunchFor(folders, bare, context)->Target);
}

TEST(Instances_LaunchForVsCodeOpensAnotherFolder)
{
    InstanceList list;
    auto& instance = list.Add(L"Game", LR"(C:\Dev\Game)", { CodePin() });
    auto launch = LaunchFor(CodePin(), instance, { L"D" }, LR"(C:\Dev\Tools)");
    CHECK(launch->CommandLine.ends_with(LR"(--new-window C:\Dev\Tools)"));
    CHECK_EQ(std::wstring(LR"(C:\Dev\Tools)"), launch->Target);
}

TEST(Instances_VsCodeUserDirectory)
{
    CHECK_EQ(std::wstring(LR"(C:\R\Code\User)"), VsCodeUserDirectory(CodePin().Path, LR"(C:\R)"));
    CHECK_EQ(std::wstring(LR"(C:\R\Code - Insiders\User)"),
             VsCodeUserDirectory(LR"(C:\x\Microsoft VS Code Insiders\Code - Insiders.exe)", LR"(C:\R)"));
    CHECK(VsCodeUserDirectory(LR"(C:\x\notepad.exe)", LR"(C:\R)").empty());
}

TEST(Instances_TheReopenList)
{
    Instance instance;
    std::set<uint32_t> alive{ 10, 20 };
    auto isAlive = [&](Opened const& o) { return alive.contains(o.Process); };

    Remember(instance, { L"Visual Studio Code", LR"(C:\Dev\Game)", 10, 1 }, isAlive);
    Remember(instance, { L"Unity", LR"(C:\Dev\Game)", 20, 2 }, isAlive);
    // VS Code started again: the new process handed on to the first and is
    // gone, the entry keeps the first.
    Remember(instance, { L"Visual Studio Code", LR"(c:\dev\game)", 30, 3 }, isAlive);
    CHECK_EQ(size_t(2), instance.Reopen.size());
    CHECK_EQ(uint32_t(10), instance.Reopen[0].Process);
    CHECK_EQ(std::wstring(L"Visual Studio Code (Game), Unity (Game)"), ReopenText(instance));

    // The user closes Unity.
    alive.erase(20);
    CHECK(Forget(instance, isAlive));
    CHECK_EQ(size_t(1), instance.Reopen.size());
    CHECK(!Forget(instance, isAlive));

    // Kept in instances.json, with the process's start time exactly.
    instance.Id = L"i1";
    instance.Reopen[0].Started = 134070000000000123ull;
    instance.Reopen[0].Program = LR"(C:\Users\k\AppData\Local\Programs\Microsoft VS Code\Code.exe)";
    auto back = Instance::FromJson(*Json::Parse(Json::Write(instance.ToJson())));
    CHECK(back.Reopen == instance.Reopen);
}

TEST(Instances_PlacesComeBack)
{
    using Multivy::Core::Layout::Rect;
    Instance instance;
    instance.Id = L"i1";
    auto dead = [](Opened const&) { return false; };

    // VS Code filled the view; the folder view sat at (40, 30), 600 x 400.
    Opened code{ L"Visual Studio Code", L"C:\\Dev\\Game", 10, 1 };
    code.Placed = true;
    code.Fills = true;
    Opened folders{ L"File Explorer", L"C:\\Dev\\Game", 20, 2 };
    folders.Placed = true;
    folders.Place = { 40, 30, 640, 430 };
    instance.Reopen = { code, folders };

    // Kept in instances.json, and through a start again.
    auto back = Instance::FromJson(*Json::Parse(Json::Write(instance.ToJson())));
    CHECK(back.Reopen == instance.Reopen);
    Remember(back, { L"File Explorer", L"C:\\Dev\\Game", 30, 3 }, dead);
    CHECK(back.Reopen[1].Placed);
    CHECK(back.Reopen[1].Place == folders.Place);
    CHECK_EQ(uint32_t(30), back.Reopen[1].Process);

    // Put back in a view that has moved.
    Rect area{ 1000, 500, 2000, 1300 };
    CHECK(*RestoredFrame(code, area) == area);
    CHECK(*RestoredFrame(folders, area) == (Rect{ 1040, 530, 1640, 930 }));
    // A view smaller than the place: kept inside it.
    Rect narrow{ 0, 0, 500, 300 };
    auto fitted = *RestoredFrame(folders, narrow);
    CHECK(narrow.Contains(fitted));
    CHECK(!RestoredFrame(Opened{ L"x" }, area).has_value());
}

TEST(Instances_PausedIsKept)
{
    Instance instance;
    instance.Id = L"i1";
    instance.Paused = true;
    CHECK(Instance::FromJson(*Json::Parse(Json::Write(instance.ToJson()))).Paused);
    instance.Paused = false;
    CHECK(!Instance::FromJson(*Json::Parse(Json::Write(instance.ToJson()))).Paused);
}

TEST(Instances_ABrowserReopenedRestoresItsSession)
{
    InstanceList list;
    auto& instance = list.Add(L"Game", L"", {});
    Pin edge{ L"Edge", LR"(C:\Edge\msedge.exe)" };
    LaunchContext context{ L"D" };
    CHECK(LaunchFor(edge, instance, context)->CommandLine.find(L"--restore-last-session") == std::wstring::npos);
    context.Reopening = true;
    CHECK(LaunchFor(edge, instance, context)->CommandLine.ends_with(L" --restore-last-session"));
}

TEST(Instances_RestartAfterRebootIsKept)
{
    Instance instance;
    instance.Id = L"i1";
    instance.RestartAfterReboot = true;
    instance.WasRunning = true;
    auto back = Instance::FromJson(*Json::Parse(Json::Write(instance.ToJson())));
    CHECK(back.RestartAfterReboot);
    CHECK(back.WasRunning);
    CHECK(!Instance::FromJson(*Json::Parse(L"{\"id\":\"i2\"}")).RestartAfterReboot);
}
