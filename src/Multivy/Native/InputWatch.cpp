#include "pch.h"
#include "Native/InputWatch.h"
#include "Trace.h"

namespace Multivy::Native
{
    namespace
    {
        InputWatch* g_watch = nullptr;
    }

    InputWatch::InputWatch()
    {
        g_watch = this;
        m_thread = std::thread([this] { Run(); });
    }

    InputWatch::~InputWatch()
    {
        if (auto id = m_threadId.load()) PostThreadMessageW(id, WM_QUIT, 0, 0);
        if (m_thread.joinable()) m_thread.join();
        g_watch = nullptr;
    }

    void InputWatch::Run()
    {
        MSG msg;
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE); // a queue, for WM_QUIT
        m_threadId = GetCurrentThreadId();

        HHOOK mouse = SetWindowsHookExW(WH_MOUSE_LL, [](int code, WPARAM wParam, LPARAM lParam) -> LRESULT
        {
            if (code == HC_ACTION && g_watch &&
                (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN || wParam == WM_MBUTTONDOWN ||
                 wParam == WM_XBUTTONDOWN))
            {
                auto info = reinterpret_cast<MSLLHOOKSTRUCT const*>(lParam);
                HWND root = GetAncestor(WindowFromPoint(info->pt), GA_ROOT);
                DWORD process = 0;
                GetWindowThreadProcessId(root, &process);
                g_watch->m_clickedProcess = process;
                g_watch->m_clicked = reinterpret_cast<uintptr_t>(root);
                g_watch->m_clickAt = GetTickCount64();
            }
            return CallNextHookEx(nullptr, code, wParam, lParam);
        }, GetModuleHandleW(nullptr), 0);

        HHOOK keyboard = SetWindowsHookExW(WH_KEYBOARD_LL, [](int code, WPARAM wParam, LPARAM lParam) -> LRESULT
        {
            if (code == HC_ACTION && g_watch)
            {
                auto info = reinterpret_cast<KBDLLHOOKSTRUCT const*>(lParam);
                // Multivy's own F24, pressed to give the foreground back, is
                // not the user's.
                if (!(info->flags & LLKHF_INJECTED) || info->vkCode != VK_F24)
                {
                    auto now = GetTickCount64();
                    if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) g_watch->m_keyAt = now;
                    switch (info->vkCode)
                    {
                    case VK_MENU: case VK_LMENU: case VK_RMENU: case VK_LWIN: case VK_RWIN:
                        g_watch->m_switchKeyAt = now;
                        break;
                    }
                }
            }
            return CallNextHookEx(nullptr, code, wParam, lParam);
        }, GetModuleHandleW(nullptr), 0);

        Trace::Log(std::wstring(L"guard: input hooks ") + (mouse && keyboard ? L"installed" : L"NOT installed"));

        while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);

        if (mouse) UnhookWindowsHookEx(mouse);
        if (keyboard) UnhookWindowsHookEx(keyboard);
    }
}
