#pragma once

#include <cstdint>
#include <string>
#include <vector>

/// What Unity Hub knows, read from its own files (DESIGN.md section 11): the
/// projects it lists and where its editors are. Multivy starts the editor
/// itself, not Hub - a second Hub would hand the start to the user's own.
namespace Multivy::Core::Unity
{
    struct Project
    {
        std::wstring Path;
        std::wstring Title;
        /// The editor version, "6000.3.10f1".
        std::wstring Version;
        /// Milliseconds since 1970, as Hub keeps it.
        int64_t LastModified{ 0 };
    };

    /// The projects in Hub's projects-v1.json, the latest first. Nothing
    /// for text that isn't that file.
    std::vector<Project> ParseProjects(std::wstring const& json);

    /// The editor version in a project's ProjectSettings\ProjectVersion.txt
    /// ("m_EditorVersion: 6000.3.10f1"), or empty.
    std::wstring EditorVersionOf(std::wstring const& projectVersionText);

    /// An editor Hub was pointed at by hand, from editors-v2.json.
    struct Editor
    {
        std::wstring Version;
        std::wstring Path;
    };
    std::vector<Editor> ParseEditors(std::wstring const& json);

    /// Where Hub installs editors: the folder in secondaryInstallPath.json if
    /// the user chose one, else the default.
    std::wstring InstallRoot(std::wstring const& secondaryInstallPathJson, std::wstring const& defaultRoot);

    /// Where the editor for a version may be, in the order to try: one
    /// located by hand, then Hub's install folder.
    std::vector<std::wstring> EditorCandidates(std::wstring const& version, std::wstring const& installRoot,
                                               std::vector<Editor> const& located);
}
