#pragma once

#include "InstancePage.g.h"

namespace winrt::Multivy::implementation
{
    /// One window on the test desktop, as the Tests panel last saw it.
    struct TestShot;

    /// An instance's page: in the main window, or as the whole of the
    /// instance's own window. It tells the host where its view is, whenever
    /// that changes, so the window keeper can keep the instance's windows
    /// over it (DESIGN.md section 9).
    struct InstancePage : InstancePageT<InstancePage>
    {
        InstancePage();
        ~InstancePage();

        /// The window the page is in, and whether that is the instance's own.
        void Attach(HWND window, bool ownWindow);

        /// The instance to show; empty for none.
        void ShowInstance(std::wstring const& id);
        std::wstring const& Id() const { return m_id; }

        /// Whether the page can be seen: its window shown and not minimized,
        /// and - in the main window - this page selected.
        void SetActive(bool active);

        /// Full screen: only the view and the taskbar.
        void SetFullScreen(bool fullScreen);

        /// In the instance's own window: as little of Multivy as can be, so
        /// the apps get the room. No header: its buttons, as icons, are
        /// returned for the window's title bar. No taskbar row: it becomes a
        /// dock at the bottom middle, over the view, that comes up when the
        /// mouse reaches the bottom edge (and stays while nothing is open).
        Microsoft::UI::Xaml::UIElement SetCompact();

        /// The view is told where it is now - after the window or the page
        /// changed in a way the page itself cannot see.
        void ReportView();

        /// Asked of the window: open the instance in its own window, bring it
        /// back to the main window, toggle full screen.
        std::function<void()> OpenOwnWindow;
        std::function<void()> BringBack;
        std::function<void()> ToggleFullScreen;

    private:
        void UpdateStartMenuButton();
        void Fill();
        void BuildPins();
        void BuildWindows();
        bool ShowsView() const;
        /// The Unity pin's menu: the instance's project, Hub's latest, and
        /// any other project folder.
        void FillUnityMenu(Microsoft::UI::Xaml::Controls::MenuFlyout const& menu, size_t pin);
        /// Taskbar: a menu for adding Unity, the folder view or a program.
        void FillAddMenu(Microsoft::UI::Xaml::Controls::MenuFlyout const& menu);
        /// The shell's picker, owned by the page's window: a folder, or a
        /// program or shortcut. Nothing when cancelled.
        std::optional<std::wstring> Pick(bool folder, wchar_t const* title);
        void ShowProblem(std::wstring const& title, std::wstring const& message);
        /// + → A Store app: Start's packaged apps, to pin one.
        winrt::fire_and_forget PickStoreApp(std::function<void(std::wstring const&, std::wstring const&)> added);
        /// The Tests panel (DESIGN.md section 12): in place of the view,
        /// the test desktop's windows, captured twice a second while open.
        void SetTestsOpen(bool open);
        void CaptureTests();
        void ShowTests(std::vector<TestShot> const& shots);
        struct TestCard
        {
            Microsoft::UI::Xaml::Controls::Border Root{ nullptr };
            Microsoft::UI::Xaml::Controls::Image Picture{ nullptr };
            Microsoft::UI::Xaml::Media::Imaging::WriteableBitmap Bitmap{ nullptr };
            Microsoft::UI::Xaml::Controls::TextBlock Title{ nullptr };
            Microsoft::UI::Xaml::Controls::StackPanel Buttons{ nullptr };
            std::wstring ButtonsKey;
        };
        bool m_testsOpen{ false };
        bool m_capturing{ false };
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_testsTimer{ nullptr };
        std::map<HWND, TestCard> m_cards;

        winrt::fire_and_forget OnRename();
        winrt::fire_and_forget OnDelete();

        HWND m_window{};
        bool m_ownWindow{ false };
        bool m_active{ false };
        bool m_fullScreen{ false };
        bool m_compact{ false };
        /// The dock (compact only): shown or not, from where the mouse is.
        void UpdateDock();
        /// Where the dock goes; true when that changed.
        bool PlaceDock();
        /// The view, in screen pixels.
        RECT ViewOnScreen();
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_dockTimer{ nullptr };
        int m_dockHover{ 0 };
        ULONGLONG m_dockLeftAt{ 0 };
        /// While Multivy shows a dialog over the view, the instance's windows
        /// step aside, or they would cover it.
        bool m_dialogOpen{ false };
        std::wstring m_id;
        /// What the pins were built from, so they are only built again when
        /// they change - building them again would flicker.
        std::wstring m_pinsFor;
        std::optional<std::tuple<HWND, int, int, int, int, bool>> m_lastReport;
        bool m_showedView{ false };
        int m_changedToken{ 0 };
        int m_failedToken{ 0 };
    };
}

namespace winrt::Multivy::factory_implementation
{
    struct InstancePage : InstancePageT<InstancePage, implementation::InstancePage>
    {
    };
}
