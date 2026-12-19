#include "pch.h"
#include "Native/Pins.h"
#include "Native/UnityHub.h"

#include <ShlObj.h>
#include <ShObjIdl.h>
#include <propkey.h>
#include <propvarutil.h>
#pragma comment(lib, "propsys.lib")
#pragma comment(lib, "version.lib")

namespace Multivy::Native::Pins
{
    namespace
    {
        std::wstring Expanded(std::wstring const& text)
        {
            if (text.find(L'%') == std::wstring::npos) return text;
            wchar_t buffer[MAX_PATH * 2]{};
            auto length = ExpandEnvironmentStringsW(text.c_str(), buffer, static_cast<DWORD>(std::size(buffer)));
            return length > 0 && length <= std::size(buffer) ? std::wstring(buffer) : text;
        }

        std::wstring Stem(std::wstring const& path)
        {
            auto name = path.substr(path.find_last_of(L"\\/") + 1);
            auto dot = name.find_last_of(L'.');
            return dot == std::wstring::npos ? name : name.substr(0, dot);
        }

        bool EndsWith(std::wstring const& text, wchar_t const* suffix)
        {
            size_t n = wcslen(suffix);
            return text.size() >= n && _wcsicmp(text.c_str() + text.size() - n, suffix) == 0;
        }

        /// A .lnk resolved: its program (none for a shell place or a Store
        /// app), arguments, folder and AppUserModelID.
        Core::Instances::Pin Resolve(std::wstring const& shortcut)
        {
            Core::Instances::Pin pin;
            pin.Name = Stem(shortcut);
            pin.Shortcut = shortcut;

            winrt::com_ptr<IShellLinkW> link;
            if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))) &&
                SUCCEEDED(link.as<IPersistFile>()->Load(shortcut.c_str(), STGM_READ)))
            {
                wchar_t text[INFOTIPSIZE]{};
                if (SUCCEEDED(link->GetPath(text, MAX_PATH, nullptr, SLGP_RAWPATH)) && text[0]) pin.Path = Expanded(text);
                text[0] = 0;
                if (SUCCEEDED(link->GetArguments(text, INFOTIPSIZE))) pin.Arguments = text;
                text[0] = 0;
                if (SUCCEEDED(link->GetWorkingDirectory(text, MAX_PATH))) pin.WorkingDirectory = Expanded(text);

                if (auto store = link.try_as<IPropertyStore>())
                {
                    PROPVARIANT value;
                    PropVariantInit(&value);
                    if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &value)) && value.vt == VT_LPWSTR && value.pwszVal)
                        pin.AppId = value.pwszVal;
                    PropVariantClear(&value);
                }
            }
            return Core::Instances::Normalized(std::move(pin));
        }
    }

    std::vector<Core::Instances::Pin> Read()
    {
        std::vector<Core::Instances::Pin> pins;

        PWSTR appData = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData))) return pins;
        std::wstring folder = std::wstring(appData) + LR"(\Microsoft\Internet Explorer\Quick Launch\User Pinned\TaskBar\)";
        CoTaskMemFree(appData);

        WIN32_FIND_DATAW found{};
        HANDLE search = FindFirstFileW((folder + L"*.lnk").c_str(), &found);
        if (search == INVALID_HANDLE_VALUE) return pins;
        do
        {
            pins.push_back(Resolve(folder + found.cFileName));
        } while (FindNextFileW(search, &found));
        FindClose(search);

        std::sort(pins.begin(), pins.end(),
                  [](auto const& a, auto const& b) { return _wcsicmp(a.Name.c_str(), b.Name.c_str()) < 0; });
        return pins;
    }

    std::optional<Core::Instances::Pin> FromFile(std::wstring const& path)
    {
        if (EndsWith(path, L".lnk"))
        {
            auto pin = Resolve(path);
            if (Core::Instances::AppOf(pin) == Core::Instances::App::None) return std::nullopt;
            return pin;
        }
        if (!EndsWith(path, L".exe") || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return std::nullopt;

        Core::Instances::Pin pin;
        pin.Path = path;
        pin.Name = Stem(path);
        // The name the program gives itself, as the Windows taskbar shows it.
        DWORD ignored = 0;
        if (DWORD size = GetFileVersionInfoSizeW(path.c_str(), &ignored))
        {
            std::vector<BYTE> info(size);
            struct Translation { WORD Language, CodePage; }* translations = nullptr;
            UINT length = 0;
            if (GetFileVersionInfoW(path.c_str(), 0, size, info.data()) &&
                VerQueryValueW(info.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translations), &length) &&
                length >= sizeof(Translation))
            {
                wchar_t key[64];
                swprintf_s(key, L"\\StringFileInfo\\%04x%04x\\FileDescription", translations->Language, translations->CodePage);
                wchar_t* description = nullptr;
                if (VerQueryValueW(info.data(), key, reinterpret_cast<void**>(&description), &length) && length > 1 &&
                    description && description[0])
                    pin.Name = description;
            }
        }
        return Core::Instances::Normalized(std::move(pin));
    }

    std::wstring AppIdOf(std::wstring const& shortcut)
    {
        return Resolve(shortcut).AppId;
    }

    std::optional<Core::Instances::Pin> Unity()
    {
        auto hub = UnityHub::HubExecutable();
        if (hub.empty()) return std::nullopt;
        Core::Instances::Pin pin;
        pin.Path = hub;
        pin.AppId = L"com.unity3d.unityhub";
        return Core::Instances::Normalized(std::move(pin));
    }

    Core::Instances::Pin Folders()
    {
        Core::Instances::Pin pin;
        pin.Name = L"File Explorer";
        wchar_t windows[MAX_PATH]{};
        GetWindowsDirectoryW(windows, MAX_PATH);
        // For its icon; the folder view is Multivy's own.
        pin.Path = std::wstring(windows) + L"\\explorer.exe";
        pin.AppId = L"Microsoft.Windows.Explorer";
        return pin;
    }
}
