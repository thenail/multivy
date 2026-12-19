#include "pch.h"
#include "Native/TestDesktop.h"
#include "Instances/TestRun.h"
#include "Native/Shell.h"

#include <mutex>

namespace Multivy::Native::TestDesktop
{
    std::wstring Name(std::wstring const& instanceId)
    {
        return Core::Instances::TestDesktopName(Shell::Realm(), instanceId);
    }

    HDESK Create(std::wstring const& instanceId)
    {
        // An existing desktop of the name is opened instead.
        return CreateDesktopW(Name(instanceId).c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    }

    HDESK Open(std::wstring const& instanceId)
    {
        static std::mutex lock;
        static std::map<std::wstring, HDESK> opened;
        std::lock_guard guard(lock);
        auto name = Name(instanceId);
        if (auto found = opened.find(name); found != opened.end()) return found->second;
        HDESK desktop = OpenDesktopW(name.c_str(), 0, FALSE, GENERIC_ALL);
        if (desktop) opened.emplace(name, desktop);
        return desktop;
    }

    std::vector<HWND> Windows(HDESK desktop)
    {
        std::vector<HWND> found;
        if (!desktop) return found;
        EnumDesktopWindows(desktop, [](HWND hwnd, LPARAM context) -> BOOL
        {
            // Top-level windows - owned ones (dialogs) included - that look
            // like windows: not tooltips, menus or Multivy's Take over bar.
            if (!IsWindowVisible(hwnd)) return TRUE;
            RECT r{};
            GetWindowRect(hwnd, &r);
            if (r.right - r.left <= 40 || r.bottom - r.top <= 40) return TRUE;
            wchar_t name[16]{};
            GetClassNameW(hwnd, name, 16);
            bool dialog = wcscmp(name, L"#32770") == 0;
            if ((GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) && !dialog) return TRUE;
            reinterpret_cast<std::vector<HWND>*>(context)->push_back(hwnd);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&found));
        return found;
    }

    bool Has(HDESK desktop, HWND hwnd)
    {
        if (!desktop || !hwnd) return false;
        struct Search
        {
            HWND Wanted;
            bool Found;
        } search{ hwnd, false };
        EnumDesktopWindows(desktop, [](HWND each, LPARAM context) -> BOOL
        {
            auto s = reinterpret_cast<Search*>(context);
            if (each != s->Wanted) return TRUE;
            s->Found = true;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&search));
        return search.Found;
    }

    bool Enter(HDESK desktop)
    {
        return desktop && SetThreadDesktop(desktop);
    }

    void Run(HDESK desktop, std::function<void()> const& work)
    {
        if (!desktop)
        {
            work();
            return;
        }
        std::thread([&]
        {
            Enter(desktop);
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            work();
            CoUninitialize();
        }).join();
    }
}
