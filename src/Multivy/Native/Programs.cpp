#include "pch.h"
#include "Native/Programs.h"

#include <appmodel.h>
#include <KnownFolders.h>
#include <propkey.h>
#include <ShlObj.h>
#include <ShObjIdl.h>
#include <TlHelp32.h>

namespace Multivy::Native::Programs
{
    namespace
    {
        bool Exists(std::wstring const& path)
        {
            return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
        }

        std::wstring FolderOf(std::wstring const& path)
        {
            auto slash = path.find_last_of(L"\\/");
            return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
        }
    }

    bool IsConsole(std::wstring const& path)
    {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        bool console = false;
        IMAGE_DOS_HEADER dos{};
        DWORD read = 0;
        if (ReadFile(file, &dos, sizeof(dos), &read, nullptr) && read == sizeof(dos) && dos.e_magic == IMAGE_DOS_SIGNATURE)
        {
            // The optional header's Subsystem sits at the same offset in the
            // 32- and 64-bit layouts.
            IMAGE_NT_HEADERS32 nt{};
            LARGE_INTEGER at{};
            at.QuadPart = dos.e_lfanew;
            if (SetFilePointerEx(file, at, nullptr, FILE_BEGIN) && ReadFile(file, &nt, sizeof(nt), &read, nullptr) &&
                read == sizeof(nt) && nt.Signature == IMAGE_NT_SIGNATURE)
                console = nt.OptionalHeader.Subsystem == IMAGE_SUBSYSTEM_WINDOWS_CUI;
        }
        CloseHandle(file);
        return console;
    }

    bool IsElectron(std::wstring const& path)
    {
        auto folder = FolderOf(path);
        if (folder.empty()) return false;
        bool app = Exists(folder + L"\\resources\\app.asar") || Exists(folder + L"\\resources\\app");
        bool v8 = Exists(folder + L"\\v8_context_snapshot.bin") || Exists(folder + L"\\snapshot_blob.bin");
        return app && v8;
    }

    bool IsUnityPlayer(std::wstring const& path)
    {
        auto folder = FolderOf(path);
        if (folder.empty()) return false;
        auto name = path.substr(path.find_last_of(L"\\/") + 1);
        auto stem = name.substr(0, name.find_last_of(L'.'));
        return Exists(folder + L"\\UnityPlayer.dll") || Exists(folder + L"\\" + stem + L"_Data");
    }

    std::vector<unsigned long> ProcessesOfPackage(std::wstring const& family)
    {
        std::vector<unsigned long> found;
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return found;
        PROCESSENTRY32W entry{ sizeof(entry) };
        for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
        {
            HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
            if (!process) continue;
            wchar_t name[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1]{};
            UINT32 length = PACKAGE_FAMILY_NAME_MAX_LENGTH + 1;
            if (GetPackageFamilyName(process, &length, name) == ERROR_SUCCESS && _wcsicmp(name, family.c_str()) == 0)
                found.push_back(entry.th32ProcessID);
            CloseHandle(process);
        }
        CloseHandle(snapshot);
        return found;
    }

    std::wstring ConsoleHost()
    {
        wchar_t system[MAX_PATH]{};
        GetSystemDirectoryW(system, MAX_PATH);
        return std::wstring(system) + L"\\conhost.exe";
    }

    unsigned long ParentOf(unsigned long processId)
    {
        DWORD parent = 0;
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return 0;
        PROCESSENTRY32W entry{ sizeof(entry) };
        for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
            if (entry.th32ProcessID == processId)
            {
                parent = entry.th32ParentProcessID;
                break;
            }
        CloseHandle(snapshot);
        return parent;
    }

    std::map<unsigned long, unsigned long> Parents()
    {
        std::map<unsigned long, unsigned long> parents;
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return parents;
        PROCESSENTRY32W entry{ sizeof(entry) };
        for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
            parents[entry.th32ProcessID] = entry.th32ParentProcessID;
        CloseHandle(snapshot);
        return parents;
    }

    void Trim(unsigned long processId)
    {
        if (HANDLE process = OpenProcess(PROCESS_SET_QUOTA | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId))
        {
            SetProcessWorkingSetSizeEx(process, static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1), 0);
            CloseHandle(process);
        }
    }

    bool IsPackaged(unsigned long processId)
    {
        bool packaged = false;
        if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId))
        {
            UINT32 length = 0;
            packaged = GetPackageFamilyName(process, &length, nullptr) == ERROR_INSUFFICIENT_BUFFER;
            CloseHandle(process);
        }
        return packaged;
    }

    std::vector<StoreApp> StoreApps()
    {
        std::vector<StoreApp> apps;
        winrt::com_ptr<IShellItem> folder;
        if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(folder.put()))))
            return apps;
        winrt::com_ptr<IEnumShellItems> items;
        if (FAILED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(items.put())))) return apps;

        winrt::com_ptr<IShellItem> item;
        while (items->Next(1, item.put(), nullptr) == S_OK)
        {
            auto item2 = item.try_as<IShellItem2>();
            PWSTR id = nullptr, name = nullptr;
            if (item2 && SUCCEEDED(item2->GetString(PKEY_AppUserModel_ID, &id)) && id && wcschr(id, L'!') &&
                SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)))
                apps.push_back({ name, id });
            CoTaskMemFree(id);
            CoTaskMemFree(name);
            item = nullptr;
        }
        std::sort(apps.begin(), apps.end(), [](auto const& a, auto const& b) { return _wcsicmp(a.Name.c_str(), b.Name.c_str()) < 0; });
        return apps;
    }
}
