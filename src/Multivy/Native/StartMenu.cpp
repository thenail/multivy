#include "pch.h"
#include "Native/StartMenu.h"
#include "Native/Shell.h"
#include "AppIcon.h"
#include "Paths.h"
#include "Trace.h"

#include <ShlObj.h>
#include <ShObjIdl.h>
#include <propkey.h>
#include <propvarutil.h>
#pragma comment(lib, "propsys.lib")

namespace Multivy::Native::StartMenu
{
    namespace
    {
        /// What the shortcut and the relaunch command start. Packaged, the
        /// install folder can't be started from directly: the package's
        /// execution alias instead.
        std::wstring Program()
        {
            if (!Shell::IsPackaged()) return Shell::ExecutablePath();
            PWSTR local = nullptr;
            std::wstring alias;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
                alias = std::wstring(local) + LR"(\Microsoft\WindowsApps\multivy.exe)";
            CoTaskMemFree(local);
            return alias.empty() ? Shell::ExecutablePath() : alias;
        }

        std::wstring Arguments(std::wstring const& id)
        {
            return L"--open=" + id;
        }

        /// The name as a file name: what Windows won't have in one replaced.
        std::wstring FileName(std::wstring name, std::wstring const& id)
        {
            for (auto& c : name)
                if (c < 32 || wcschr(L"<>:\"/\\|?*", c)) c = L'_';
            while (!name.empty() && (name.back() == L'.' || name.back() == L' ')) name.pop_back();
            while (!name.empty() && name.front() == L' ') name.erase(0, 1);
            return name.empty() ? id : name;
        }

        std::wstring AppIdOf(std::wstring const& shortcut)
        {
            std::wstring id;
            winrt::com_ptr<IShellLinkW> link;
            if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))) ||
                FAILED(link.as<IPersistFile>()->Load(shortcut.c_str(), STGM_READ)))
                return id;
            if (auto store = link.try_as<IPropertyStore>())
            {
                PROPVARIANT value;
                PropVariantInit(&value);
                if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &value)) && value.vt == VT_LPWSTR && value.pwszVal)
                    id = value.pwszVal;
                PropVariantClear(&value);
            }
            return id;
        }

        void SetString(IPropertyStore* store, PROPERTYKEY const& key, std::wstring const& text)
        {
            PROPVARIANT value;
            if (text.empty())
                PropVariantInit(&value);
            else if (FAILED(InitPropVariantFromString(text.c_str(), &value)))
                return;
            store->SetValue(key, value);
            PropVariantClear(&value);
        }
    }

    std::wstring AppId(std::wstring const& id)
    {
        // Realm() ends in a dot ("Test."), or is empty.
        return L"Multivy.Instance." + Shell::Realm() + id;
    }

    std::wstring OpenCommand(std::wstring const& id)
    {
        return L"\"" + Program() + L"\" " + Arguments(id);
    }

    std::wstring Folder()
    {
        if (!Shell::Realm().empty()) return Core::Paths::DataDirectory() + L"\\Start Menu";
        PWSTR programs = nullptr;
        std::wstring folder;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Programs, 0, nullptr, &programs)))
            folder = std::wstring(programs) + L"\\Multivy";
        CoTaskMemFree(programs);
        return folder;
    }

    std::wstring Find(std::wstring const& id)
    {
        auto folder = Folder();
        if (folder.empty()) return {};
        auto wanted = AppId(id);
        WIN32_FIND_DATAW found{};
        HANDLE search = FindFirstFileW((folder + L"\\*.lnk").c_str(), &found);
        if (search == INVALID_HANDLE_VALUE) return {};
        std::wstring result;
        do
        {
            auto path = folder + L"\\" + found.cFileName;
            if (_wcsicmp(AppIdOf(path).c_str(), wanted.c_str()) == 0)
            {
                result = path;
                break;
            }
        } while (FindNextFileW(search, &found));
        FindClose(search);
        return result;
    }

    bool Add(std::wstring const& id, std::wstring const& name)
    {
        auto folder = Folder();
        if (folder.empty()) return false;
        auto made = SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
        if (made != ERROR_SUCCESS && made != ERROR_ALREADY_EXISTS && made != ERROR_FILE_EXISTS) return false;

        // Another instance's shortcut by that name stays: this one beside it.
        auto path = folder + L"\\" + FileName(name, id) + L".lnk";
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES &&
            _wcsicmp(AppIdOf(path).c_str(), AppId(id).c_str()) != 0)
            path = folder + L"\\" + FileName(name, id) + L" (" + id + L").lnk";

        winrt::com_ptr<IShellLinkW> link;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))))
            return false;
        auto program = Program();
        link->SetPath(program.c_str());
        link->SetArguments(Arguments(id).c_str());
        link->SetIconLocation(Shell::ExecutablePath().c_str(), 0);
        link->SetDescription((L"Opens the Multivy instance " + name).c_str());
        if (auto store = link.try_as<IPropertyStore>())
        {
            SetString(store.get(), PKEY_AppUserModel_ID, AppId(id));
            store->Commit();
        }

        // Under a name it had before: that one goes.
        auto old = Find(id);
        bool saved = SUCCEEDED(link.as<IPersistFile>()->Save(path.c_str(), TRUE));
        if (saved && !old.empty() && _wcsicmp(old.c_str(), path.c_str()) != 0) DeleteFileW(old.c_str());
        if (saved) SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, path.c_str(), nullptr);
        Trace::Log(L"start menu: " + id + (saved ? L" added" : L" could not be added"));
        return saved;
    }

    void Remove(std::wstring const& id)
    {
        for (auto path = Find(id); !path.empty(); path = Find(id))
        {
            if (!DeleteFileW(path.c_str())) return;
            SHChangeNotify(SHCNE_DELETE, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, path.c_str(), nullptr);
            Trace::Log(L"start menu: " + id + L" removed");
        }
    }

    void Rename(std::wstring const& id, std::wstring const& name)
    {
        if (!Find(id).empty()) Add(id, name);
    }

    void SetWindow(HWND window, std::wstring const& id, std::wstring const& name)
    {
        winrt::com_ptr<IPropertyStore> store;
        if (!window || FAILED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(store.put())))) return;
        // The relaunch properties before the ID, which makes the taskbar read them.
        bool set = !id.empty();
        SetString(store.get(), PKEY_AppUserModel_RelaunchCommand, set ? OpenCommand(id) : L"");
        SetString(store.get(), PKEY_AppUserModel_RelaunchDisplayNameResource, set ? name : L"");
        SetString(store.get(), PKEY_AppUserModel_RelaunchIconResource,
                  set ? Shell::ExecutablePath() + L",-" + std::to_wstring(IDI_APP) : L"");
        SetString(store.get(), PKEY_AppUserModel_ID, set ? AppId(id) : L"");
        store->Commit();
    }
}
