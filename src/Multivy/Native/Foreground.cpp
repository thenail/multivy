#include "pch.h"
#include "Native/Foreground.h"

namespace Multivy::Native::Foreground
{
    namespace
    {
        constexpr int HotkeyId = 0xB0B;
        bool g_registered = false;

        bool EarnForeground()
        {
            if (!g_registered) return false;
            INPUT keys[2]{};
            keys[0].type = keys[1].type = INPUT_KEYBOARD;
            keys[0].ki.wVk = keys[1].ki.wVk = VK_F24;
            keys[1].ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(2, keys, sizeof(INPUT));

            auto end = GetTickCount64() + 250;
            MSG msg;
            while (GetTickCount64() < end)
            {
                if (PeekMessageW(&msg, nullptr, WM_HOTKEY, WM_HOTKEY, PM_REMOVE)) return true;
                Sleep(2);
            }
            return false;
        }
    }

    void Prepare()
    {
        g_registered = RegisterHotKey(nullptr, HotkeyId, MOD_NOREPEAT, VK_F24) != 0;
    }

    void Release()
    {
        if (g_registered) UnregisterHotKey(nullptr, HotkeyId);
        g_registered = false;
    }

    std::wstring GiveBack(HWND target)
    {
        if (!IsWindow(target)) return {};

        HWND now = GetForegroundWindow();
        DWORD theirs = GetWindowThreadProcessId(now, nullptr);
        DWORD ours = GetCurrentThreadId();
        if (theirs && theirs != ours) AttachThreadInput(ours, theirs, TRUE);
        SetForegroundWindow(target);
        if (theirs && theirs != ours) AttachThreadInput(ours, theirs, FALSE);
        if (GetForegroundWindow() == target) return L"attach";

        if (EarnForeground())
        {
            SetForegroundWindow(target);
            if (GetForegroundWindow() == target) return L"hotkey";
        }

        SwitchToThisWindow(target, TRUE);
        Sleep(20);
        if (GetForegroundWindow() == target) return L"switch";
        return {};
    }
}
