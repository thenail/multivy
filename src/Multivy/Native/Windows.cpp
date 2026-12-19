#include "pch.h"
#include "Native/Windows.h"
#include "FolderView.h"

#include <TlHelp32.h>
#include <mutex>

namespace Multivy::Native::Windows
{
    namespace
    {
        constexpr wchar_t HiddenProperty[] = L"Multivy.Hidden";
    }

    DWORD ProcessOf(HWND hwnd)
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        return pid;
    }

    std::wstring ClassOf(HWND hwnd)
    {
        wchar_t name[128]{};
        GetClassNameW(hwnd, name, 128);
        return name;
    }

    std::wstring TitleOf(HWND hwnd)
    {
        wchar_t title[256]{};
        GetWindowTextW(hwnd, title, 256);
        return title;
    }

    std::wstring ExecutableOf(DWORD processId)
    {
        std::wstring path;
        if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId))
        {
            wchar_t buffer[MAX_PATH * 2]{};
            DWORD size = static_cast<DWORD>(std::size(buffer));
            if (QueryFullProcessImageNameW(process, 0, buffer, &size)) path.assign(buffer, size);
            CloseHandle(process);
        }
        return path;
    }

    uint64_t StartTimeOf(DWORD processId)
    {
        uint64_t start = 0;
        if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId))
        {
            FILETIME created{}, exited{}, kernel{}, user{};
            if (GetProcessTimes(process, &created, &exited, &kernel, &user))
                start = (static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
            CloseHandle(process);
        }
        return start;
    }

    std::wstring FolderViewPath(HWND hwnd)
    {
        HWND box = GetDlgItem(hwnd, FolderView::AddressBoxId);
        if (!box) return {};
        wchar_t text[1024]{};
        DWORD_PTR length = 0;
        // Not waited on for long: the folder view may be busy, or frozen.
        if (!SendMessageTimeoutW(box, WM_GETTEXT, std::size(text), reinterpret_cast<LPARAM>(text),
                                 SMTO_ABORTIFHUNG | SMTO_BLOCK, 500, &length))
            return {};
        auto attributes = GetFileAttributesW(text);
        return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) ? std::wstring(text) : L"";
    }

    bool IsRunning(DWORD processId, uint64_t startTime)
    {
        bool running = false;
        if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, processId))
        {
            FILETIME created{}, exited{}, kernel{}, user{};
            running = WaitForSingleObject(process, 0) == WAIT_TIMEOUT && GetProcessTimes(process, &created, &exited, &kernel, &user) &&
                      ((static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime) == startTime;
            CloseHandle(process);
        }
        return running;
    }

    std::vector<DWORD> ProcessesRunning(std::wstring const& executable)
    {
        std::vector<DWORD> found;
        auto name = executable.substr(executable.find_last_of(L"\\/") + 1);
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return found;
        PROCESSENTRY32W entry{ sizeof(entry) };
        for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
            if (_wcsicmp(entry.szExeFile, name.c_str()) == 0 &&
                _wcsicmp(ExecutableOf(entry.th32ProcessID).c_str(), executable.c_str()) == 0)
                found.push_back(entry.th32ProcessID);
        CloseHandle(snapshot);
        return found;
    }

    Rect WindowRectOf(HWND hwnd)
    {
        RECT r{};
        GetWindowRect(hwnd, &r);
        return { r.left, r.top, r.right, r.bottom };
    }

    Rect FrameOf(HWND hwnd)
    {
        RECT r{};
        if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(hwnd, &r);
        return { r.left, r.top, r.right, r.bottom };
    }

    bool IsTopLevel(HWND hwnd)
    {
        return GetAncestor(hwnd, GA_ROOT) == hwnd;
    }

    bool IsCloaked(HWND hwnd)
    {
        DWORD cloaked = 0;
        return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked;
    }

    bool IsDialog(HWND hwnd)
    {
        return ClassOf(hwnd) == L"#32770";
    }

    bool IsResizable(HWND hwnd)
    {
        return (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_THICKFRAME) != 0;
    }

    bool IsPlaceable(HWND hwnd)
    {
        if (!IsTopLevel(hwnd)) return false;
        auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        if (style & WS_CHILD) return false;
        if (IsDialog(hwnd)) return true;
        // An app that draws its own title bar (VS Code) still has the caption
        // style; menus and drop-downs have neither caption nor sizing frame.
        if ((style & WS_CAPTION) != WS_CAPTION && !(style & WS_THICKFRAME)) return false;
        auto frame = FrameOf(hwnd);
        return frame.Width() > 40 && frame.Height() > 40;
    }

    bool IsShell(HWND hwnd)
    {
        static wchar_t const* const shell[] = { L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Progman", L"WorkerW",
                                                L"Windows.UI.Core.CoreWindow", L"NotifyIconOverflowWindow",
                                                L"TopLevelWindowForOverflowXamlIsland", L"XamlExplorerHostIslandWindow" };
        auto name = ClassOf(hwnd);
        return std::any_of(std::begin(shell), std::end(shell), [&](wchar_t const* s) { return name == s; });
    }

    namespace
    {
        constexpr wchar_t ClaimedProperty[] = L"Multivy.Claimed";
        constexpr wchar_t AppWindowProperty[] = L"Multivy.AppWindow";
        constexpr wchar_t OwnerProperty[] = L"Multivy.Owner";
        constexpr wchar_t OwnerClass[] = L"Multivy.Owner";
        constexpr UINT_PTR OwnerCheck = 1;

        LRESULT CALLBACK OwnerProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
        {
            switch (message)
            {
            case WM_TIMER:
                // The window it owned is gone (closed, or given back without
                // this being closed): so is it.
                if (wParam == OwnerCheck)
                {
                    auto owned = reinterpret_cast<HWND>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
                    if (!IsWindow(owned) || GetWindow(owned, GW_OWNER) != hwnd) DestroyWindow(hwnd);
                }
                return 0;
            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
            }
            return DefWindowProcW(hwnd, message, wParam, lParam);
        }

        struct OwnerStart
        {
            HWND Owned{};
            HWND Owner{};
            HANDLE Ready{};
        };

        DWORD WINAPI OwnerThread(void* parameter)
        {
            auto start = static_cast<OwnerStart*>(parameter);
            static std::once_flag registered;
            std::call_once(registered, []
            {
                WNDCLASSEXW wc{ sizeof(wc) };
                wc.lpfnWndProc = OwnerProc;
                wc.hInstance = GetModuleHandleW(nullptr);
                wc.lpszClassName = OwnerClass;
                RegisterClassExW(&wc);
            });
            HWND owner = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, OwnerClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr,
                                         nullptr, GetModuleHandleW(nullptr), nullptr);
            if (owner)
            {
                SetWindowLongPtrW(owner, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(start->Owned));
                SetTimer(owner, OwnerCheck, 5000, nullptr);
            }
            start->Owner = owner;
            SetEvent(start->Ready);   // start is the caller's, gone after this
            if (!owner) return 1;
            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
            return 0;
        }

        /// A hidden window to own one instance window, on a thread of its own:
        /// an owner in another process joins the owned window's thread to its
        /// own input, so each gets a thread that does nothing else, and an app
        /// that hangs holds up only that (spike R10).
        HWND MakeOwner(HWND owned)
        {
            OwnerStart start{ owned, nullptr, CreateEventW(nullptr, TRUE, FALSE, nullptr) };
            if (!start.Ready) return nullptr;
            HANDLE thread = CreateThread(nullptr, 64 * 1024, OwnerThread, &start, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
            if (thread)
            {
                WaitForSingleObject(start.Ready, INFINITE);
                CloseHandle(thread);
            }
            CloseHandle(start.Ready);
            return start.Owner;
        }
    }

    void Claim(HWND hwnd)
    {
        auto ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        auto claimed = ex & ~static_cast<LONG_PTR>(WS_EX_APPWINDOW);
        if (!GetPropW(hwnd, ClaimedProperty))
        {
            SetPropW(hwnd, ClaimedProperty, reinterpret_cast<HANDLE>(1));
            if (ex & WS_EX_APPWINDOW) SetPropW(hwnd, AppWindowProperty, reinterpret_cast<HANDLE>(1));
            // A Multivy from before owned windows marked them as tool
            // windows instead: an unowned window with a full caption that is
            // one was most likely made one by it.
            if ((ex & WS_EX_TOOLWINDOW) && !GetWindow(hwnd, GW_OWNER) &&
                (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CAPTION) == WS_CAPTION)
                claimed &= ~static_cast<LONG_PTR>(WS_EX_TOOLWINDOW);
        }
        if (claimed != ex)
        {
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, claimed);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }

        // Owned, by a hidden window of Multivy's: a window with an owner is
        // off the taskbar and Alt+Tab, and window managers leave it alone,
        // and it keeps its own title bar. One the app owns already (a
        // dialog) is all that already, and keeps its owner.
        if (GetWindow(hwnd, GW_OWNER)) return;
        HWND owner = MakeOwner(hwnd);
        if (!owner) return;
        SetWindowLongPtrW(hwnd, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner));
        if (GetWindow(hwnd, GW_OWNER) == owner) SetPropW(hwnd, OwnerProperty, owner);
        else PostMessageW(owner, WM_CLOSE, 0, 0);
    }

    void Unclaim(HWND hwnd)
    {
        if (auto owner = static_cast<HWND>(GetPropW(hwnd, OwnerProperty)))
        {
            RemovePropW(hwnd, OwnerProperty);
            if (GetWindow(hwnd, GW_OWNER) == owner) SetWindowLongPtrW(hwnd, GWLP_HWNDPARENT, 0);
            PostMessageW(owner, WM_CLOSE, 0, 0);
        }
        if (!GetPropW(hwnd, ClaimedProperty)) return;
        RemovePropW(hwnd, ClaimedProperty);
        if (RemovePropW(hwnd, AppWindowProperty))
        {
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_APPWINDOW);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
    }

    bool IsClaimed(HWND hwnd)
    {
        return GetPropW(hwnd, ClaimedProperty) != nullptr;
    }

    void HideKept(HWND hwnd)
    {
        SetPropW(hwnd, HiddenProperty, reinterpret_cast<HANDLE>(1));
        ShowWindow(hwnd, SW_HIDE);
    }

    void ShowKept(HWND hwnd)
    {
        RemovePropW(hwnd, HiddenProperty);
        ShowWindow(hwnd, SW_SHOWNA);
    }

    bool IsHiddenByMultivy(HWND hwnd)
    {
        return GetPropW(hwnd, HiddenProperty) != nullptr;
    }

    void PlaceFrame(HWND hwnd, Rect const& frame)
    {
        auto borders = Core::Layout::BordersOf(WindowRectOf(hwnd), FrameOf(hwnd));
        auto r = Core::Layout::WindowRectFor(frame, borders);
        SetWindowPos(hwnd, nullptr, r.Left, r.Top, r.Width(), r.Height(), SWP_NOZORDER | SWP_NOACTIVATE);
    }
}
