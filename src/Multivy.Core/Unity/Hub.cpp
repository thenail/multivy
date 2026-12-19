#include "pch.h"
#include "Unity/Hub.h"
#include "Json.h"

namespace Multivy::Core::Unity
{
    namespace
    {
        std::wstring StringOf(Json::Value const& object, wchar_t const* name)
        {
            auto value = object.Find(name);
            return value ? value->AsString().value_or(L"") : L"";
        }

        std::wstring Trimmed(std::wstring const& text)
        {
            auto first = text.find_first_not_of(L" \t\r\n");
            if (first == std::wstring::npos) return {};
            auto last = text.find_last_not_of(L" \t\r\n");
            return text.substr(first, last - first + 1);
        }
    }

    std::vector<Project> ParseProjects(std::wstring const& json)
    {
        std::vector<Project> projects;
        auto root = Json::Parse(json);
        if (!root) return projects;
        auto data = root->Find(L"data");
        if (!data) return projects;

        // An object keyed by path; each entry carries its path as well.
        for (auto const& [key, entry] : data->Members())
        {
            Project project;
            project.Path = StringOf(entry, L"path");
            if (project.Path.empty()) project.Path = key;
            project.Title = StringOf(entry, L"title");
            if (project.Title.empty()) project.Title = project.Path.substr(project.Path.find_last_of(L"\\/") + 1);
            project.Version = StringOf(entry, L"version");
            if (auto modified = entry.Find(L"lastModified"))
                project.LastModified = static_cast<int64_t>(modified->AsNumber().value_or(0));
            projects.push_back(std::move(project));
        }
        std::stable_sort(projects.begin(), projects.end(),
                         [](auto const& a, auto const& b) { return a.LastModified > b.LastModified; });
        return projects;
    }

    std::wstring EditorVersionOf(std::wstring const& text)
    {
        static constexpr std::wstring_view key = L"m_EditorVersion:";
        size_t at = 0;
        while ((at = text.find(key, at)) != std::wstring::npos)
        {
            // Not m_EditorVersionWithRevision.
            if (at == 0 || text[at - 1] == L'\n')
            {
                auto end = text.find(L'\n', at);
                return Trimmed(text.substr(at + key.size(), end == std::wstring::npos ? std::wstring::npos : end - at - key.size()));
            }
            at += key.size();
        }
        return {};
    }

    std::vector<Editor> ParseEditors(std::wstring const& json)
    {
        std::vector<Editor> editors;
        auto root = Json::Parse(json);
        if (!root) return editors;
        auto data = root->Find(L"data");
        if (!data) return editors;

        auto add = [&](Json::Value const& entry)
        {
            Editor editor;
            editor.Version = StringOf(entry, L"version");
            if (auto location = entry.Find(L"location"))
            {
                if (auto path = location->AsString()) editor.Path = *path;
                else if (!location->Items().empty()) editor.Path = location->Items().front().AsString().value_or(L"");
            }
            if (!editor.Version.empty() && !editor.Path.empty()) editors.push_back(std::move(editor));
        };
        // An array of entries, or an object of them keyed by version.
        for (auto const& entry : data->Items()) add(entry);
        for (auto const& [key, entry] : data->Members()) add(entry);
        return editors;
    }

    std::wstring InstallRoot(std::wstring const& secondaryInstallPathJson, std::wstring const& defaultRoot)
    {
        if (auto value = Json::Parse(secondaryInstallPathJson))
            if (auto path = value->AsString(); path && !Trimmed(*path).empty())
            {
                auto root = Trimmed(*path);
                while (!root.empty() && (root.back() == L'\\' || root.back() == L'/')) root.pop_back();
                return root;
            }
        return defaultRoot;
    }

    std::vector<std::wstring> EditorCandidates(std::wstring const& version, std::wstring const& installRoot,
                                               std::vector<Editor> const& located)
    {
        std::vector<std::wstring> candidates;
        if (version.empty()) return candidates;
        for (auto const& editor : located)
            if (editor.Version == version) candidates.push_back(editor.Path);
        candidates.push_back(installRoot + L"\\" + version + L"\\Editor\\Unity.exe");
        return candidates;
    }
}
