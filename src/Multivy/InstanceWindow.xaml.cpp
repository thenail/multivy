#include "pch.h"
#include "InstanceWindow.xaml.h"
#if __has_include("InstanceWindow.g.cpp")
#include "InstanceWindow.g.cpp"
#endif
#include "AppIcon.h"
#include "Native/StartMenu.h"
#include "Services.h"
#include "Trace.h"

using namespace winrt;
using namespace Microsoft::UI;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Windowing;
using ::Multivy::Services;

namespace winrt::Multivy::implementation
{
    InstanceWindow::InstanceWindow()
    {
        InitializeComponent();

        ExtendsContentIntoTitleBar(true);
        SetTitleBar(AppTitleBar());
        // Standard height: the room is the apps'.
        AppWindow().TitleBar().PreferredHeightOption(TitleBarHeightOption::Standard);

        // Sized in DIPs for the monitor it opens on, and centred there.
        auto hwnd = GetWindowFromWindowId(AppWindow().Id());
        double scale = GetDpiForWindow(hwnd) / 96.0;
        auto area = DisplayArea::GetFromWindowId(AppWindow().Id(), DisplayAreaFallback::Primary).WorkArea();
        int width = std::min(static_cast<int>(1200 * scale), area.Width);
        int height = std::min(static_cast<int>(820 * scale), area.Height);
        AppWindow().MoveAndResize({ area.X + (area.Width - width) / 2, area.Y + (area.Height - height) / 2, width, height });

        m_icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                               64, 64, LR_DEFAULTCOLOR));
        AppWindow().SetIcon(GetIconIdFromIcon(m_icon));

        auto page = Page().as<InstancePage>();
        page->Attach(hwnd, true);
        // The instance's buttons in the title bar; its apps in a dock that
        // comes up at the bottom edge. Nothing else of Multivy's.
        AppTitleBar().RightHeader(page->SetCompact());
        page->BringBack = [this] { if (BringBack) BringBack(); };
        page->ToggleFullScreen = [this] { SetFullScreen(!m_fullScreen); };

        // Minimized, the instance's windows hide with it; shown, they come back.
        AppWindow().Changed([this](auto&&, AppWindowChangedEventArgs const& args)
        {
            if (args.DidPresenterChange() || args.DidSizeChange() || args.DidVisibilityChange()) UpdateActive();
        });
        Root().KeyDown([this](auto&&, Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e)
        {
            if (e.Key() == Windows::System::VirtualKey::Escape && m_fullScreen) SetFullScreen(false);
        });
        Closed([this](auto&&, auto&&)
        {
            // Its taskbar identity goes before the window does.
            ::Multivy::Native::StartMenu::SetWindow(GetWindowFromWindowId(AppWindow().Id()), {}, {});
            // Closing the window hides the instance; it keeps running.
            Page().as<InstancePage>()->SetActive(false);
        });

        m_changedToken = Services::Get().InstancesChanged.Add([this] { UpdateTitle(); });
    }

    InstanceWindow::~InstanceWindow()
    {
        Services::Get().InstancesChanged.Remove(m_changedToken);
        if (m_icon) DestroyIcon(m_icon);
    }

    void InstanceWindow::ShowInstance(std::wstring const& id)
    {
        m_id = id;
        Page().as<InstancePage>()->ShowInstance(id);
        UpdateTitle();
        UpdateActive();
    }

    void InstanceWindow::UpdateTitle()
    {
        auto view = Services::Get().Find(m_id);
        auto title = view ? view->Instance.Name + L" – Multivy" : std::wstring(L"Multivy");
        Title(title);
        // A taskbar button of the instance's own, which pinned opens it again.
        if (view && view->Instance.Name != m_taskbarName)
        {
            m_taskbarName = view->Instance.Name;
            ::Multivy::Native::StartMenu::SetWindow(GetWindowFromWindowId(AppWindow().Id()), m_id, m_taskbarName);
        }
        // In the bar: the name, and how it is (running, paused, ...).
        AppTitleBar().Title(view ? hstring{ view->Instance.Name } : hstring{ L"Multivy" });
        AppTitleBar().Subtitle(view ? hstring{ ::Multivy::StatusText(*view) } : hstring{});
    }

    void InstanceWindow::UpdateActive()
    {
        bool minimized = false;
        if (auto presenter = AppWindow().Presenter().try_as<OverlappedPresenter>())
            minimized = presenter.State() == OverlappedPresenterState::Minimized;
        Page().as<InstancePage>()->SetActive(AppWindow().IsVisible() && !minimized);
        Page().as<InstancePage>()->ReportView();
    }

    void InstanceWindow::SetFullScreen(bool fullScreen)
    {
        m_fullScreen = fullScreen;
        AppWindow().SetPresenter(fullScreen ? AppWindowPresenterKind::FullScreen : AppWindowPresenterKind::Overlapped);
        auto at = AppWindow().Position();
        auto size = AppWindow().Size();
        ::Multivy::Trace::Log(L"ui: full screen " + std::to_wstring(fullScreen) + L": presenter " +
                              std::to_wstring(static_cast<int>(AppWindow().Presenter().Kind())) + L" at " +
                              std::to_wstring(at.X) + L"," + std::to_wstring(at.Y) + L" " + std::to_wstring(size.Width) +
                              L"x" + std::to_wstring(size.Height));
        AppTitleBar().Visibility(fullScreen ? Visibility::Collapsed : Visibility::Visible);
        Page().as<InstancePage>()->SetFullScreen(fullScreen);
        UpdateActive();
    }

    void InstanceWindow::RestoreAndActivate()
    {
        if (auto presenter = AppWindow().Presenter().try_as<OverlappedPresenter>())
            if (presenter.State() == OverlappedPresenterState::Minimized) presenter.Restore();
        Activate();
        SetForegroundWindow(GetWindowFromWindowId(AppWindow().Id()));
        UpdateActive();
    }
}
