#include "pch.h"
#include "Native/Shell.h"
#include "CommandLine.h"
#include "Paths.h"

#include <appmodel.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.ApplicationModel.Activation.h>

#pragma comment(lib, "version.lib")

namespace Multivy::Native::Shell
{
    std::wstring Realm()
    {
        return Core::Paths::DataOverride().empty() ? std::wstring() : std::wstring(L"Test.");
    }

    std::wstring DesktopName()
    {
        wchar_t name[256]{};
        DWORD needed = 0;
        GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, name, sizeof(name), &needed);
        return name;
    }

    std::wstring ExecutablePath()
    {
        std::wstring path(MAX_PATH, L'\0');
        for (;;)
        {
            DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
            if (length < path.size())
            {
                path.resize(length);
                return path;
            }
            path.resize(path.size() * 2);
        }
    }

    bool IsPackaged()
    {
        UINT32 length = 0;
        return GetCurrentPackageFullName(&length, nullptr) != APPMODEL_ERROR_NO_PACKAGE;
    }

    bool StartedAtSignIn()
    {
        if (CommandLine::Has(L"--background")) return true;
        if (!IsPackaged()) return false;
        try
        {
            auto args = winrt::Windows::ApplicationModel::AppInstance::GetActivatedEventArgs();
            return args && args.Kind() == winrt::Windows::ApplicationModel::Activation::ActivationKind::StartupTask;
        }
        catch (winrt::hresult_error const&)
        {
            return false;
        }
    }

    std::wstring LogDirectory()
    {
        static std::wstring const directory = []
        {
            if (IsPackaged() || !Core::Paths::DataOverride().empty())
            {
                auto folder = Core::Paths::DataDirectory();
                CreateDirectoryW(folder.c_str(), nullptr);
                return folder + L"\\";
            }
            auto exe = ExecutablePath();
            return exe.substr(0, exe.find_last_of(L'\\') + 1);
        }();
        return directory;
    }

    std::wstring Version()
    {
        std::wstring path = ExecutablePath();
        DWORD size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
        if (size == 0) return {};

        std::vector<BYTE> data(size);
        VS_FIXEDFILEINFO* info{};
        UINT length{};
        if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data()) ||
            !VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &length) || !info)
            return {};

        return std::to_wstring(HIWORD(info->dwFileVersionMS)) + L"." + std::to_wstring(LOWORD(info->dwFileVersionMS)) +
               L"." + std::to_wstring(HIWORD(info->dwFileVersionLS));
    }
}
