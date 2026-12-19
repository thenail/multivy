#include "pch.h"
#include "TakeOver.h"
#include "Native/Shell.h"
#include "Native/TestDesktop.h"
#include "Trace.h"

namespace Multivy
{
    namespace
    {
        constexpr wchar_t BarClass[] = L"Multivy.TakeOverBar";
        constexpr int BackButton = 1;
        constexpr int HotKey = 1;
        constexpr UINT HeartbeatTimer = 1;

        struct BarState
        {
            std::atomic<ULONGLONG>* Heartbeat;
            bool BackAsked{ false };
            HFONT Font{};
        };

        LRESULT CALLBACK BarProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
        {
            auto state = reinterpret_cast<BarState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (message)
            {
            case WM_CREATE:
                SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                                  reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams));
                return 0;
            case WM_TIMER:
                if (state) state->Heartbeat->store(GetTickCount64());
                return 0;
            case WM_HOTKEY:
            case WM_COMMAND:
                if (message == WM_HOTKEY || LOWORD(wParam) == BackButton)
                {
                    if (state) state->BackAsked = true;
                    PostQuitMessage(0);
                }
                return 0;
            case WM_CTLCOLORSTATIC:
                SetBkMode(reinterpret_cast<HDC>(wParam), TRANSPARENT);
                SetTextColor(reinterpret_cast<HDC>(wParam), RGB(255, 255, 255));
                return reinterpret_cast<LRESULT>(GetStockObject(BLACK_BRUSH));
            case WM_CLOSE:
                // Only Back ends it.
                return 0;
            }
            return DefWindowProcW(hwnd, message, wParam, lParam);
        }
    }

    TakeOver::TakeOver()
    {
        m_dryRun = !Native::Shell::Realm().empty();
        m_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }

    TakeOver::~TakeOver()
    {
        Back();
        if (m_stop) CloseHandle(m_stop);
    }

    bool TakeOver::SwitchTo(HDESK desktop, wchar_t const* what)
    {
        if (m_dryRun)
        {
            Trace::Log(std::wstring(L"take over: would switch to ") + what + L" (a test run: nothing switched)");
            return true;
        }
        if (SwitchDesktop(desktop)) return true;
        Trace::Log(std::wstring(L"take over: couldn't switch to ") + what + L" (" + std::to_wstring(GetLastError()) + L")");
        return false;
    }

    bool TakeOver::Start(std::wstring const& instanceId, std::wstring const& instanceName, HDESK desktop)
    {
        if (m_active || !desktop) return false;
        // Back to the desktop Multivy is on: the user's.
        if (!m_home) m_home = OpenDesktopW(Native::Shell::DesktopName().c_str(), 0, FALSE, DESKTOP_SWITCHDESKTOP);
        if (!m_home)
        {
            Trace::Log(L"take over: the user's desktop couldn't be opened (" + std::to_wstring(GetLastError()) + L")");
            return false;
        }

        m_instance = instanceId;
        m_barDone = false;
        m_heartbeat = 0;
        ResetEvent(m_stop);
        m_bar = std::thread(&TakeOver::Bar, this, desktop,
                            L"Multivy  ·  " + instanceName + L"'s test desktop. Back to yours: the button, or Ctrl+Alt+Home.");
        // The bar first, so there is always a way back on screen.
        for (int i = 0; i < 40 && m_heartbeat == 0 && !m_barDone; ++i) Sleep(50);
        m_active = true;
        if (m_heartbeat == 0)
        {
            Trace::Log(L"take over: no bar on the test desktop - not switching");
            Finish();
            return false;
        }
        if (!SwitchTo(desktop, L"the test desktop"))
        {
            Finish();
            return false;
        }
        Trace::Log(L"take over: " + instanceId + L"'s test desktop on screen");
        return true;
    }

    void TakeOver::Back()
    {
        if (!m_active) return;
        SwitchTo(m_home, L"the user's desktop");
        Finish();
        Trace::Log(L"take over: back on the user's desktop");
    }

    void TakeOver::Finish()
    {
        SetEvent(m_stop);
        if (m_bar.joinable())
        {
            // A bar that doesn't end within a second is left to Windows.
            for (int i = 0; i < 20 && !m_barDone; ++i) Sleep(50);
            if (m_barDone) m_bar.join();
            else m_bar.detach();
        }
        m_active = false;
        m_instance.clear();
    }

    void TakeOver::Check(bool running)
    {
        if (!m_active) return;
        if (m_barDone)
        {
            // Back was pressed: the bar switched back itself.
            Finish();
            Trace::Log(L"take over: back on the user's desktop (Back)");
            return;
        }
        if (!running)
        {
            Trace::Log(L"take over: the instance stopped");
            Back();
            return;
        }
        if (GetTickCount64() - m_heartbeat > 3000)
        {
            Trace::Log(L"take over: the bar stopped answering");
            Back();
        }
    }

    void TakeOver::Bar(HDESK desktop, std::wstring text)
    {
        // A thread of its own on the test desktop: its window, its hot key.
        if (!Native::TestDesktop::Enter(desktop))
        {
            Trace::Log(L"take over: the bar couldn't go on the test desktop (" + std::to_wstring(GetLastError()) + L")");
            m_barDone = true;
            return;
        }
        static bool registered = false;
        if (!registered)
        {
            WNDCLASSEXW bar{ sizeof(bar) };
            bar.lpfnWndProc = BarProc;
            bar.hInstance = GetModuleHandleW(nullptr);
            bar.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            bar.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
            bar.lpszClassName = BarClass;
            registered = RegisterClassExW(&bar) != 0;
        }

        BarState state{ &m_heartbeat };
        double scale = GetDpiForSystem() / 96.0;
        int width = static_cast<int>(720 * scale), height = static_cast<int>(40 * scale);
        int screen = GetSystemMetrics(SM_CXSCREEN);
        HWND hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, BarClass, L"Multivy", WS_POPUP | WS_VISIBLE,
                                    (screen - width) / 2, 0, width, height, nullptr, nullptr, GetModuleHandleW(nullptr), &state);
        NONCLIENTMETRICSW metrics{ sizeof(metrics) };
        SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
        state.Font = CreateFontIndirectW(&metrics.lfMessageFont);
        int pad = static_cast<int>(8 * scale), button = static_cast<int>(90 * scale);
        HWND label = CreateWindowExW(0, L"STATIC", text.c_str(), WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE | SS_ENDELLIPSIS,
                                     pad * 2, 0, width - button - pad * 4, height, hwnd, nullptr, nullptr, nullptr);
        HWND back = CreateWindowExW(0, L"BUTTON", L"Back", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, width - button - pad,
                                    pad / 2, button, height - pad, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(BackButton)), nullptr, nullptr);
        SendMessageW(label, WM_SETFONT, reinterpret_cast<WPARAM>(state.Font), TRUE);
        SendMessageW(back, WM_SETFONT, reinterpret_cast<WPARAM>(state.Font), TRUE);
        if (!RegisterHotKey(hwnd, HotKey, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_HOME))
            Trace::Log(L"take over: Ctrl+Alt+Home is taken (" + std::to_wstring(GetLastError()) + L"); the bar's Back still works");
        SetTimer(hwnd, HeartbeatTimer, 500, nullptr);
        m_heartbeat = GetTickCount64();

        bool running = true;
        while (running)
        {
            DWORD woke = MsgWaitForMultipleObjects(1, &m_stop, FALSE, INFINITE, QS_ALLINPUT);
            if (woke == WAIT_OBJECT_0) break;
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                if (msg.message == WM_QUIT)
                {
                    running = false;
                    break;
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        // Back pressed: the switch is made from here, at once.
        if (state.BackAsked) SwitchTo(m_home, L"the user's desktop");
        UnregisterHotKey(hwnd, HotKey);
        DestroyWindow(hwnd);
        DeleteObject(state.Font);
        m_barDone = true;
    }
}
