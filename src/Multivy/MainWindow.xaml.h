#pragma once

#include "MainWindow.g.h"
#include "InstancePage.xaml.h"

namespace winrt::Multivy::implementation
{
    struct MainWindow : MainWindowT<MainWindow>
    {
        MainWindow();
        ~MainWindow();

        void RestoreAndActivate();
        void ShowSettings();
        void ShowNewInstance();
        void ShowInstance(hstring const& id);

    private:
        void SetupTitleBar();

        /// One nav item per instance, between the header and New instance,
        /// keeping the selection.
        void BuildNav();
        void OnInstancesChanged();

        /// "" (nothing), "new", "settings" or an instance's id.
        void Show(std::wstring const& page);
        void FillAbout();
        /// Settings > AI: the MCP permissions, the command that connects
        /// Claude Code, the CLAUDE.md section, the activity log.
        void SetupAi();
        void FillAi();
        void FillActivity();
        bool m_fillingAi{ false };

        /// The instance page can be seen: selected, and the window shown and
        /// not minimized.
        void UpdateActive();
        com_ptr<InstancePage> Page();

        void OnCreate();
        winrt::fire_and_forget OnBrowse();
        /// Unity Hub's projects, for the new instance's folder.
        void FillUnityProjects();
        /// The folder changed: whether Unity and VS Code can open with it.
        void OnFolderChanged();
        /// The new instance's name, as last filled in from a folder: a name
        /// the user typed is not replaced.
        std::wstring m_guessedName;

        std::wstring m_page;
        /// Set while the nav is rebuilt, so its selection events are not the user's.
        bool m_building{ false };
        HICON m_icon{};
    };
}

namespace winrt::Multivy::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}
