#include "pch.h"
#include "Native/UnityHub.h"
#include "Json.h"

#include <ShlObj.h>
#include <TlHelp32.h>

namespace Multivy::Native::UnityHub
{
    namespace
    {
        std::wstring KnownFolder(KNOWNFOLDERID const& id)
        {
            PWSTR path = nullptr;
            std::wstring result;
            if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path))) result = path;
            CoTaskMemFree(path);
            return result;
        }

        std::wstring HubData()
        {
            return KnownFolder(FOLDERID_RoamingAppData) + L"\\UnityHub";
        }

        /// A small text file, UTF-8 (with or without a BOM); empty if missing.
        std::wstring ReadText(std::wstring const& path)
        {
            HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return {};
            std::string bytes;
            LARGE_INTEGER size{};
            if (GetFileSizeEx(file, &size) && size.QuadPart < 8 * 1024 * 1024)
            {
                bytes.resize(static_cast<size_t>(size.QuadPart));
                DWORD read = 0;
                if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr)) bytes.clear();
                bytes.resize(read);
            }
            CloseHandle(file);
            if (bytes.size() >= 3 && bytes.compare(0, 3, "\xEF\xBB\xBF") == 0) bytes.erase(0, 3);
            return Core::Json::FromUtf8(bytes);
        }

        bool Exists(std::wstring const& path)
        {
            auto attributes = GetFileAttributesW(path.c_str());
            return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
        }
    }

    std::vector<Core::Unity::Project> Projects()
    {
        return Core::Unity::ParseProjects(ReadText(HubData() + L"\\projects-v1.json"));
    }

    bool IsProject(std::wstring const& folder)
    {
        return !folder.empty() && Exists(folder + L"\\ProjectSettings\\ProjectVersion.txt");
    }

    std::wstring TitleOf(std::wstring const& folder)
    {
        for (auto const& project : Projects())
            if (_wcsicmp(project.Path.c_str(), folder.c_str()) == 0) return project.Title;
        auto trimmed = folder;
        while (!trimmed.empty() && (trimmed.back() == L'\\' || trimmed.back() == L'/')) trimmed.pop_back();
        return trimmed.substr(trimmed.find_last_of(L"\\/") + 1);
    }

    Editor EditorFor(std::wstring const& project)
    {
        Editor editor;
        editor.Version = Core::Unity::EditorVersionOf(ReadText(project + L"\\ProjectSettings\\ProjectVersion.txt"));
        if (editor.Version.empty()) return editor;

        auto root = Core::Unity::InstallRoot(ReadText(HubData() + L"\\secondaryInstallPath.json"),
                                             KnownFolder(FOLDERID_ProgramFiles) + L"\\Unity\\Hub\\Editor");
        auto located = Core::Unity::ParseEditors(ReadText(HubData() + L"\\editors-v2.json"));
        for (auto const& candidate : Core::Unity::EditorCandidates(editor.Version, root, located))
            if (Exists(candidate))
            {
                editor.Path = candidate;
                break;
            }
        return editor;
    }

    std::wstring HubExecutable()
    {
        auto path = KnownFolder(FOLDERID_ProgramFiles) + L"\\Unity Hub\\Unity Hub.exe";
        return Exists(path) ? path : std::wstring();
    }

    bool HubRunning()
    {
        bool running = false;
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return false;
        PROCESSENTRY32W entry{ sizeof(entry) };
        for (BOOL more = Process32FirstW(snapshot, &entry); more && !running; more = Process32NextW(snapshot, &entry))
            running = _wcsicmp(entry.szExeFile, L"Unity Hub.exe") == 0;
        CloseHandle(snapshot);
        return running;
    }
}
