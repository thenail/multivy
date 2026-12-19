#include "Test.h"
#include "Guard/FocusGuard.h"

using namespace Multivy::Core::Guard;

namespace
{
    // The windows of spike 8's runs: the user's YouTube and VS Code, and an
    // instance's VS Code (two processes' windows) and its dialogs.
    Window const Browser{ 100, 10, L"", false };
    Window const UserCode{ 200, 20, L"", false };
    Window const Taskbar{ 300, 30, L"", true };
    Window const InstanceCode{ 1000, 500, L"i1", false };
    Window const InstanceDialog{ 1001, 500, L"i1", false };   // the same process: an extension's sign-in
    Window const InstanceOther{ 1100, 600, L"i1", false };    // another app in the instance
    Window const OtherInstance{ 2000, 700, L"i2", false };

    Input At(uint64_t now)
    {
        Input input;
        input.Now = now;
        return input;
    }
}

TEST(Guard_TheUsersOwnWindowsAreNotJudged)
{
    FocusGuard guard;
    CHECK_EQ(Verdict::Outside, guard.OnForeground(Browser, At(1000)).What);
    CHECK_EQ(Verdict::Outside, guard.OnForeground(UserCode, At(2000)).What);
    // Latest first.
    CHECK(guard.GiveBackTo() == (std::vector<uint64_t>{ 200, 100 }));
}

TEST(Guard_AWindowThatTakesTheForegroundByItselfIsASteal)
{
    // Spike 8: the instance's VS Code took the foreground at startup while the
    // user watched YouTube, no input for 6 s.
    FocusGuard guard;
    guard.OnForeground(Browser, At(1000));
    auto input = At(10000);
    input.KeyAt = 4000;
    auto d = guard.OnForeground(InstanceCode, input);
    CHECK_EQ(Verdict::Steal, d.What);
    CHECK(guard.GiveBackTo().front() == Browser.Handle);
}

TEST(Guard_TypingInYourOwnWindowDoesNotLetAnInstanceIn)
{
    // The user types into YouTube (Space, K) while an instance's dialog pops up.
    FocusGuard guard;
    guard.OnForeground(Browser, At(1000));
    auto input = At(5000);
    input.KeyAt = 4990;
    CHECK_EQ(Verdict::Steal, guard.OnForeground(InstanceDialog, input).What);
}

TEST(Guard_ClickingAnInstancesWindow)
{
    FocusGuard guard;
    guard.OnForeground(Browser, At(1000));
    auto input = At(5000);
    input.ClickAt = 4900;
    input.ClickedInstance = L"i1";
    CHECK_EQ(Verdict::Allowed, guard.OnForeground(InstanceCode, input).What);
    // A click on another instance's window lets that one in, not this one.
    input.ClickedInstance = L"i2";
    CHECK_EQ(Verdict::Steal, guard.OnForeground(InstanceOther, input).What);
}

TEST(Guard_AClickTooLongAgoDoesNotCount)
{
    FocusGuard guard;
    auto input = At(5000);
    input.ClickAt = 3000;
    input.ClickedInstance = L"i1";
    CHECK_EQ(Verdict::Steal, guard.OnForeground(InstanceCode, input).What);
}

TEST(Guard_AltTabAndStart)
{
    FocusGuard guard;
    guard.OnForeground(Browser, At(1000));
    auto input = At(5000);
    input.SwitchKeyAt = 4950;   // Alt let go
    CHECK_EQ(Verdict::Allowed, guard.OnForeground(InstanceCode, input).What);
}

TEST(Guard_AnAppTheUserStartedMayTakeItsTime)
{
    FocusGuard guard;
    guard.OnForeground(Browser, At(1000));
    // Started from the instance's taskbar at 2 s; VS Code's window comes at 6 s.
    guard.Expect(L"i1", 2000 + 15000);
    CHECK_EQ(Verdict::Allowed, guard.OnForeground(InstanceCode, At(6000)).What);
    // Not another instance's, and not after the time is up.
    CHECK_EQ(Verdict::Steal, guard.OnForeground(OtherInstance, At(6000)).What);
    CHECK_EQ(Verdict::Steal, guard.OnForeground(InstanceOther, At(20000)).What);
}

TEST(Guard_WhatTheUserAskedForComesOnce)
{
    // VS Code started from the taskbar comes forward; a dialog the same
    // instance shows later on its own is not covered by that.
    FocusGuard guard;
    guard.OnForeground(Browser, At(1000));
    guard.Expect(L"i1", 2000 + 20000);
    CHECK_EQ(Verdict::Allowed, guard.OnForeground(InstanceCode, At(6000)).What);
    guard.OnForeground(Browser, At(8000));
    CHECK_EQ(Verdict::Steal, guard.OnForeground(InstanceDialog, At(15000)).What);
}

TEST(Guard_TheAppTheUserIsUsingMayAnswerThem)
{
    // A keyboard shortcut in the instance's VS Code opens a dialog of its own.
    FocusGuard guard;
    auto click = At(1000);
    click.ClickAt = 990;
    click.ClickedInstance = L"i1";
    CHECK_EQ(Verdict::Allowed, guard.OnForeground(InstanceCode, click).What);
    auto key = At(5000);
    key.KeyAt = 4800;
    CHECK_EQ(Verdict::Allowed, guard.OnForeground(InstanceDialog, key).What);
}

TEST(Guard_AnotherAppInTheSameInstanceIsNotTheAppTheUserIsUsing)
{
    // DESIGN.md section 10, rule 3: the user types in the instance's VS Code
    // and the AI's UI Automation call brings the Unity Editor forward.
    FocusGuard guard;
    auto click = At(1000);
    click.ClickAt = 990;
    click.ClickedInstance = L"i1";
    guard.OnForeground(InstanceCode, click);
    auto key = At(5000);
    key.KeyAt = 4900;
    CHECK_EQ(Verdict::Steal, guard.OnForeground(InstanceOther, key).What);
    // Given back to VS Code, where the user was.
    CHECK(guard.GiveBackTo().front() == InstanceCode.Handle);
}

TEST(Guard_ADialogAfterAWhileIsASteal)
{
    // VS Code's extension sign-in dialogs came seconds after anything the
    // user did in it (spike 8).
    FocusGuard guard;
    auto click = At(1000);
    click.ClickAt = 990;
    click.ClickedInstance = L"i1";
    guard.OnForeground(InstanceCode, click);
    auto later = At(9000);
    later.ClickAt = 990;
    CHECK_EQ(Verdict::Steal, guard.OnForeground(InstanceDialog, later).What);
}

TEST(Guard_TheShellIsNotSomewhereToGoBackTo)
{
    FocusGuard guard;
    guard.OnForeground(Browser, At(1000));
    guard.OnForeground(Taskbar, At(2000));
    CHECK(guard.GiveBackTo() == (std::vector<uint64_t>{ 100 }));
}

TEST(Guard_ForgottenWindows)
{
    FocusGuard guard;
    guard.OnForeground(Browser, At(1000));
    guard.OnForeground(UserCode, At(2000));
    guard.Forget(UserCode.Handle);
    CHECK(guard.GiveBackTo() == (std::vector<uint64_t>{ 100 }));
}
