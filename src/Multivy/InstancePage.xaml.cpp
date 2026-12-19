#include "pch.h"
#include "InstancePage.xaml.h"
#if __has_include("InstancePage.g.cpp")
#include "InstancePage.g.cpp"
#endif
#include "Native/Pins.h"
#include "Native/Programs.h"
#include "Native/Shell.h"
#include "Native/StartMenu.h"
#include "Native/TestDesktop.h"
#include "Native/Uia.h"
#include "Native/UnityHub.h"
#include "Native/Windows.h"
#include "Services.h"
#include "Trace.h"
#include "ShellIcons.h"

#include <ShObjIdl.h>
#include <UIAutomation.h>

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using ::Multivy::Services;

namespace winrt::Multivy::implementation
{
    namespace
    {
        Media::SolidColorBrush BrushOf(std::wstring const& hex)
        {
            unsigned value = hex.size() == 7 ? wcstoul(hex.c_str() + 1, nullptr, 16) : 0x0078D4;
            return Media::SolidColorBrush(Microsoft::UI::ColorHelper::FromArgb(
                255, static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)));
        }

        /// A flat square taskbar button with an icon - the shell's for the
        /// file, or the name's first letter.
        Button MakeTaskbarButton(std::wstring const& iconFile, std::wstring const& name, double scale, bool dimmed)
        {
            Button button;
            button.Width(48);
            button.Height(44);
            button.Padding(ThicknessHelper::FromUniformLength(0));
            button.Background(Media::SolidColorBrush(Windows::UI::Colors::Transparent()));
            button.BorderThickness(ThicknessHelper::FromUniformLength(0));
            Automation::AutomationProperties::SetName(button, hstring{ name });
            if (auto icon = ::Multivy::ShellIcons::For(iconFile, static_cast<int>(std::lround(24 * scale))))
            {
                Image image;
                image.Source(icon);
                image.Width(24);
                image.Height(24);
                image.Opacity(dimmed ? 0.4 : 1.0);
                button.Content(image);
            }
            else
            {
                TextBlock letter;
                letter.Text(name.substr(0, 1));
                button.Content(letter);
            }
            return button;
        }
    }

    struct TestShot
    {
        HWND Hwnd{};
        std::wstring Title;
        std::wstring Program;
        bool Dialog{ false };
        /// A dialog's buttons, by name.
        std::vector<std::wstring> Buttons;
        /// BGRA, Width x Height: the window, scaled down.
        std::vector<uint8_t> Pixels;
        int Width{ 0 };
        int Height{ 0 };
    };

    namespace
    {
        constexpr int ThumbnailWidth = 320;
        constexpr int ThumbnailHeight = 180;

        /// A window's own picture, scaled to fit a thumbnail. On a thread on
        /// its desktop.
        void Picture(HWND hwnd, TestShot& shot)
        {
            // In the window's own DPI mode: an app Windows scales up reports
            // a size it doesn't draw at.
            auto previous = SetThreadDpiAwarenessContext(GetWindowDpiAwarenessContext(hwnd));
            RECT r{};
            GetWindowRect(hwnd, &r);
            int w = r.right - r.left, h = r.bottom - r.top;
            if (w <= 0 || h <= 0)
            {
                SetThreadDpiAwarenessContext(previous);
                return;
            }
            double fit = std::min({ 1.0, double(ThumbnailWidth) / w, double(ThumbnailHeight) / h });
            int tw = std::max(1, int(w * fit)), th = std::max(1, int(h * fit));

            HDC screen = GetDC(nullptr);
            HDC full = CreateCompatibleDC(screen);
            HDC thumb = CreateCompatibleDC(screen);
            BITMAPINFO info{};
            info.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
            void* fullBits = nullptr;
            HBITMAP fullDib = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &fullBits, nullptr, 0);
            info.bmiHeader.biWidth = tw;
            info.bmiHeader.biHeight = -th;
            void* thumbBits = nullptr;
            HBITMAP thumbDib = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &thumbBits, nullptr, 0);
            if (fullDib && thumbDib)
            {
                auto oldFull = SelectObject(full, fullDib);
                auto oldThumb = SelectObject(thumb, thumbDib);
                PrintWindow(hwnd, full, PW_RENDERFULLCONTENT);
                SetStretchBltMode(thumb, HALFTONE);
                StretchBlt(thumb, 0, 0, tw, th, full, 0, 0, w, h, SRCCOPY);
                GdiFlush();
                shot.Width = tw;
                shot.Height = th;
                shot.Pixels.assign(static_cast<uint8_t*>(thumbBits), static_cast<uint8_t*>(thumbBits) + tw * th * 4);
                for (size_t i = 3; i < shot.Pixels.size(); i += 4) shot.Pixels[i] = 255;
                SelectObject(full, oldFull);
                SelectObject(thumb, oldThumb);
            }
            if (fullDib) DeleteObject(fullDib);
            if (thumbDib) DeleteObject(thumbDib);
            DeleteDC(full);
            DeleteDC(thumb);
            ReleaseDC(nullptr, screen);
            SetThreadDpiAwarenessContext(previous);
        }

        /// A dialog's buttons - and the one named, pressed. On a thread on
        /// its desktop.
        std::vector<std::wstring> DialogButtons(HWND dialog, std::wstring const& press = {})
        {
            std::vector<std::wstring> names;
            IUIAutomation* uia = nullptr;
            if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia))) || !uia)
                return names;
            IUIAutomationElement* root = nullptr;
            IUIAutomationCondition* isButton = nullptr;
            IUIAutomationElementArray* buttons = nullptr;
            VARIANT type{};
            type.vt = VT_I4;
            type.lVal = UIA_ButtonControlTypeId;
            uia->CreatePropertyCondition(UIA_ControlTypePropertyId, type, &isButton);
            if (SUCCEEDED(uia->ElementFromHandle(dialog, &root)) && root && isButton)
                root->FindAll(TreeScope_Descendants, isButton, &buttons);
            int length = 0;
            if (buttons) buttons->get_Length(&length);
            for (int i = 0; i < length; ++i)
            {
                IUIAutomationElement* button = nullptr;
                buttons->GetElement(i, &button);
                if (!button) continue;
                BSTR name = nullptr;
                button->get_CurrentName(&name);
                std::wstring text = name ? name : L"";
                SysFreeString(name);
                if (!text.empty() && text != L"Close") names.push_back(text);
                if (!press.empty() && text == press) ::Multivy::Native::Uia::Press(button);
                button->Release();
            }
            if (buttons) buttons->Release();
            if (isButton) isButton->Release();
            if (root) root->Release();
            uia->Release();
            return names;
        }

        /// Something done to a test desktop's window, from a thread there,
        /// not waited for: a dialog's button may not return until it closes.
        void OnTestDesktop(std::wstring const& id, std::function<void()> work)
        {
            std::thread([id, work]
            {
                if (!::Multivy::Native::TestDesktop::Enter(::Multivy::Native::TestDesktop::Open(id))) return;
                CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                work();
                CoUninitialize();
            }).detach();
        }
    }

    InstancePage::InstancePage()
    {
        InitializeComponent();

        OwnWindowButton().Click([this](auto&&, auto&&)
        {
            if (m_ownWindow) { if (BringBack) BringBack(); }
            else if (OpenOwnWindow) OpenOwnWindow();
        });
        BringBackButton().Click([this](auto&&, auto&&)
        {
            if (auto& back = Services::Get().BringBack) back(m_id);
        });
        FullScreenButton().Click([this](auto&&, auto&&)
        {
            if (ToggleFullScreen) ToggleFullScreen();
        });
        ExitFullScreenButton().Click([this](auto&&, auto&&)
        {
            if (ToggleFullScreen) ToggleFullScreen();
        });
        StopButton().Click([this](auto&&, auto&&)
        {
            if (auto& stop = Services::Get().Stop) stop(m_id, false);
        });
        SaveAndStopItem().Click([this](auto&&, auto&&)
        {
            if (auto& stop = Services::Get().Stop) stop(m_id, true);
        });
        RestartItem().Click([this](auto&&, auto&&)
        {
            if (auto& set = Services::Get().SetRestartAfterReboot) set(m_id, RestartItem().IsChecked());
        });
        // The instance as an app of its own in Start (Native/StartMenu.h). The
        // shortcut is the truth: looked at again when the mouse comes to the
        // button, since the user may have removed it in Start.
        StartMenuButton().Click([this](auto&&, auto&&)
        {
            auto view = Services::Get().Find(m_id);
            if (!view) return;
            if (::Multivy::Native::StartMenu::Find(m_id).empty())
                ::Multivy::Native::StartMenu::Add(m_id, view->Instance.Name);
            else
                ::Multivy::Native::StartMenu::Remove(m_id);
            UpdateStartMenuButton();
        });
        StartMenuButton().PointerEntered([this](auto&&, auto&&) { UpdateStartMenuButton(); });
        PauseButton().Click([this](auto&&, auto&&)
        {
            auto view = Services::Get().Find(m_id);
            if (!view) return;
            auto& services = Services::Get();
            if (view->Instance.Paused) { if (services.Resume) services.Resume(m_id); }
            else if (services.Pause) services.Pause(m_id);
        });
        StartButton().Click([this](auto&&, auto&&)
        {
            LaunchProblem().IsOpen(false);
            if (auto& start = Services::Get().Start) start(m_id);
        });
        AddMenu().Opening([this](auto&&, auto&&) { FillAddMenu(AddMenu()); });
        TestsButton().Click([this](auto&&, auto&&) { SetTestsOpen(TestsButton().IsChecked().Value()); });
        CloseTestsButton().Click([this](auto&&, auto&&) { SetTestsOpen(false); });
        TakeOverButton().Click([this](auto&&, auto&&)
        {
            if (auto& takeOver = Services::Get().TakeOver) takeOver(m_id);
        });
        EndTestsButton().Click([this](auto&&, auto&&)
        {
            if (auto& stop = Services::Get().StopTests) stop(m_id, L"");
        });
        RenameButton().Click([this](auto&&, auto&&) { OnRename(); });
        DeleteButton().Click([this](auto&&, auto&&) { OnDelete(); });

        // Wherever the view goes - a resize, the nav pane, an InfoBar, another
        // monitor's scale - the host hears of it. Reports only go out when
        // something changed.
        ViewArea().SizeChanged([this](auto&&, auto&&) { ReportView(); });
        LayoutUpdated([this](auto&&, auto&&) { ReportView(); });
        Loaded([this](auto&&, auto&&)
        {
            XamlRoot().Changed([weak = get_weak()](auto&&, auto&&)
            {
                if (auto self = weak.get()) self->ReportView();
            });
            ReportView();
        });

        auto& services = Services::Get();
        m_changedToken = services.InstancesChanged.Add([this] { Fill(); });
        m_failedToken = services.LaunchFailed.Add([this](std::wstring const& id, std::wstring const& app, std::wstring const& error,
                                                         HWND window)
        {
            if (id != m_id) return;
            ShowProblem(app + L" didn't start in this instance", error);
            // It opened outside: its window can be brought in, at the user's word.
            if (window && IsWindow(window))
            {
                Button bring;
                bring.Content(box_value(L"Bring its window in"));
                bring.Click([this, id, window](auto&&, auto&&)
                {
                    LaunchProblem().IsOpen(false);
                    if (auto& borrow = Services::Get().BorrowWindow) borrow(id, window);
                });
                LaunchProblem().ActionButton(bring);
            }
        });
    }

    InstancePage::~InstancePage()
    {
        if (m_testsTimer) m_testsTimer.Stop();
        if (m_dockTimer) m_dockTimer.Stop();
        Services::Get().InstancesChanged.Remove(m_changedToken);
        Services::Get().LaunchFailed.Remove(m_failedToken);
    }

    void InstancePage::Attach(HWND window, bool ownWindow)
    {
        m_window = window;
        m_ownWindow = ownWindow;
        RenameButton().Visibility(ownWindow ? Visibility::Collapsed : Visibility::Visible);
        DeleteButton().Visibility(ownWindow ? Visibility::Collapsed : Visibility::Visible);
        ToolTipService::SetToolTip(OwnWindowButton(), box_value(ownWindow ? L"Back to the main window" : L"Open in its own window"));
        Automation::AutomationProperties::SetName(OwnWindowButton(), ownWindow ? L"Back to the main window" : L"Open in its own window");
        FullScreenButton().Visibility(ownWindow ? Visibility::Visible : Visibility::Collapsed);
    }

    void InstancePage::ShowInstance(std::wstring const& id)
    {
        if (id == m_id) return;
        // The view it had is no longer this page's to show.
        if (!m_id.empty() && ShowsView() && Services::Get().ReportView)
            Services::Get().ReportView(m_id, m_window, 0, 0, 0, 0, false);
        m_lastReport.reset();
        SetTestsOpen(false);
        m_id = id;
        m_pinsFor.clear();
        LaunchProblem().IsOpen(false);
        Fill();
        UpdateStartMenuButton();
        ReportView();
    }

    void InstancePage::SetActive(bool active)
    {
        if (active == m_active) return;
        m_active = active;
        ReportView();
    }

    void InstancePage::SetFullScreen(bool fullScreen)
    {
        m_fullScreen = fullScreen;
        Header().Visibility(fullScreen || m_compact ? Visibility::Collapsed : Visibility::Visible);
        ExitFullScreenButton().Visibility(fullScreen ? Visibility::Visible : Visibility::Collapsed);
        Root().RowSpacing(m_compact ? 0 : fullScreen ? 4 : 12);
    }

    UIElement InstancePage::SetCompact()
    {
        if (m_compact) return Actions();
        m_compact = true;

        // The header's buttons, and Tests, go to the window's title bar as
        // small flat icons (their names stay, for screen readers and UI
        // Automation).
        uint32_t index = 0;
        if (Header().Children().IndexOf(Actions(), index)) Header().Children().RemoveAt(index);
        if (Taskbar().Children().IndexOf(TestsButton(), index)) Taskbar().Children().RemoveAt(index);
        Actions().Children().InsertAt(0, TestsButton());
        Actions().Spacing(0);
        for (auto text : { StartText(), StopText(), PauseText() }) text.Visibility(Visibility::Collapsed);
        ToolTipService::SetToolTip(StopButton(), box_value(L"Stop"));
        auto clear = Media::SolidColorBrush(Windows::UI::Colors::Transparent());
        for (auto const& child : Actions().Children())
            if (auto control = child.try_as<Control>())
            {
                control.MinWidth(0);
                control.Height(28);
                control.VerticalAlignment(VerticalAlignment::Center);
                control.Padding(ThicknessHelper::FromLengths(10, 0, 10, 0));
                control.BorderThickness(ThicknessHelper::FromUniformLength(0));
                if (control != StartButton())
                {
                    control.Background(clear);
                    control.BorderBrush(clear);
                }
            }
        Header().Visibility(Visibility::Collapsed);
        Root().RowSpacing(0);
        ViewArea().BorderThickness(ThicknessHelper::FromUniformLength(0));
        // The view reaches the window's edges, so an app filling it lines up
        // with the window: its edges, its title bar's buttons under the
        // window's.
        ViewArea().CornerRadius(CornerRadiusHelper::FromUniformRadius(0));

        // The taskbar becomes the dock: dark, see-through, rounded.
        if (Root().Children().IndexOf(TaskbarBorder(), index)) Root().Children().RemoveAt(index);
        auto dock = TaskbarBorder();
        dock.RequestedTheme(ElementTheme::Dark);
        dock.Background(Media::SolidColorBrush(Microsoft::UI::ColorHelper::FromArgb(0xB8, 0x16, 0x16, 0x16)));
        dock.BorderBrush(Media::SolidColorBrush(Microsoft::UI::ColorHelper::FromArgb(0x38, 0xFF, 0xFF, 0xFF)));
        dock.CornerRadius(CornerRadiusHelper::FromUniformRadius(14));
        dock.Padding(ThicknessHelper::FromLengths(6, 3, 6, 3));
        Dock().Child(dock);

        m_dockTimer = DispatcherQueue().CreateTimer();
        m_dockTimer.Interval(std::chrono::milliseconds(80));
        m_dockTimer.Tick([weak = get_weak()](auto&&, auto&&)
        {
            if (auto self = weak.get()) self->UpdateDock();
        });
        m_dockTimer.Start();
        return Actions();
    }

    RECT InstancePage::ViewOnScreen()
    {
        RECT r{};
        if (!m_window || !XamlRoot()) return r;
        POINT client{ 0, 0 };
        ClientToScreen(m_window, &client);
        double scale = XamlRoot().RasterizationScale();
        auto at = ViewArea().TransformToVisual(nullptr).TransformPoint({ 0, 0 });
        r.left = client.x + static_cast<int>(std::lround(at.X * scale));
        r.top = client.y + static_cast<int>(std::lround(at.Y * scale));
        r.right = r.left + static_cast<int>(std::lround(ViewArea().ActualWidth() * scale));
        r.bottom = r.top + static_cast<int>(std::lround(ViewArea().ActualHeight() * scale));
        return r;
    }

    bool InstancePage::PlaceDock()
    {
        // In the middle, a little above the view's bottom edge.
        auto dock = TaskbarBorder();
        double room = std::max(0.0, ViewArea().ActualWidth() - 32);
        if (dock.MaxWidth() != room) dock.MaxWidth(room);
        dock.Measure({ static_cast<float>(room), std::numeric_limits<float>::infinity() });
        auto size = dock.DesiredSize();
        // Whole DIPs, and a move only for a real change: the dock measures a
        // fraction wider or narrower open than closed, and an open pop-up is
        // closed and opened again to move it - every tick, a flickering dock.
        double x = std::round(std::max(0.0, (ViewArea().ActualWidth() - size.Width) / 2));
        double y = std::round(std::max(0.0, ViewArea().ActualHeight() - size.Height - 8));
        if (std::abs(Dock().HorizontalOffset() - x) < 1.5 && std::abs(Dock().VerticalOffset() - y) < 1.5) return false;
        Dock().HorizontalOffset(x);
        Dock().VerticalOffset(y);
        return true;
    }

    void InstancePage::UpdateDock()
    {
        if (!m_compact || !XamlRoot() || !m_window) return;
        auto view = Services::Get().Find(m_id);
        // Not before the view has its size: the dock would go to its corner.
        bool can = view && m_active && ShowsView() && IsWindowVisible(m_window) && !IsIconic(m_window) &&
                   ViewArea().ActualWidth() > 100 && ViewArea().ActualHeight() > 60;
        // Nothing of the instance's where the dock goes (no windows, none
        // reaching the bottom middle, paused, the Tests panel, a dialog): the
        // dock just stays, under nothing.
        double scale = XamlRoot().RasterizationScale();
        bool covered = false;
        bool moved = false;
        if (can && !view->Instance.Paused && !m_testsOpen && !m_dialogOpen && !view->Windows.empty())
        {
            moved = PlaceDock();
            auto area = ViewOnScreen();
            auto size = TaskbarBorder().DesiredSize();
            RECT spot{ area.left + static_cast<int>(Dock().HorizontalOffset() * scale),
                       area.top + static_cast<int>(Dock().VerticalOffset() * scale), 0, 0 };
            spot.right = spot.left + static_cast<int>(size.Width * scale);
            spot.bottom = spot.top + static_cast<int>(size.Height * scale);
            for (auto const& kept : view->Windows)
            {
                if (kept.Minimized || !IsWindowVisible(kept.Hwnd)) continue;
                RECT frame{}, overlap{};
                if (FAILED(DwmGetWindowAttribute(kept.Hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))))
                    GetWindowRect(kept.Hwnd, &frame);
                if (IntersectRect(&overlap, &frame, &spot))
                {
                    covered = true;
                    break;
                }
            }
        }
        bool want = can && !covered;
        auto now = GetTickCount64();

        if (covered)
        {
            POINT cursor{};
            GetCursorPos(&cursor);
            auto area = ViewOnScreen();
            RECT window{};
            GetWindowRect(m_window, &window);
            // The bottom edge: the view's last few pixels and the window's
            // edge below it - where the mouse stops at the bottom of the
            // screen, maximized or full screen.
            bool edge = cursor.x >= area.left && cursor.x < area.right && cursor.y >= area.bottom - 3 &&
                        cursor.y < std::max(window.bottom, area.bottom + 1);
            if (edge)
            {
                // Only where this window or its apps are what is under the
                // mouse, not something else covering them.
                // A dialog counts by its owner, up to the instance's window.
                HWND at = GetAncestor(WindowFromPoint(cursor), GA_ROOT);
                bool ours = at && GetWindowThreadProcessId(at, nullptr) == GetCurrentThreadId();
                for (HWND w = at; w && !ours; w = GetWindow(w, GW_OWNER))
                    ours = w == m_window || std::any_of(view->Windows.begin(), view->Windows.end(),
                                                        [&](auto const& kept) { return kept.Hwnd == w; });
                edge = ours;
            }
            // Tests can't move the mouse (spike/harness.py): MULTIVY_DOCK=up
            // holds the dock up as if it were at the edge.
            static bool const held = [] { wchar_t v[8]{}; return GetEnvironmentVariableW(L"MULTIVY_DOCK", v, 8) && !wcscmp(v, L"up"); }();
            m_dockHover = edge || held ? m_dockHover + 1 : 0;

            bool keep = false;
            if (Dock().IsOpen())
            {
                // Open, it stays while the mouse is on it (give or take) or
                // one of its menus is open.
                auto margin = static_cast<int>(24 * scale);
                RECT dock{ area.left + static_cast<int>(Dock().HorizontalOffset() * scale) - margin,
                           area.top + static_cast<int>(Dock().VerticalOffset() * scale) - margin,
                           area.left + static_cast<int>((Dock().HorizontalOffset() + TaskbarBorder().ActualWidth()) * scale) + margin,
                           std::max(window.bottom, area.bottom) };
                keep = PtInRect(&dock, cursor) || edge ||
                       Media::VisualTreeHelper::GetOpenPopupsForXamlRoot(XamlRoot()).Size() > 1;
            }
            if (m_dockHover >= 2 || keep) m_dockLeftAt = 0;
            else if (Dock().IsOpen() && !m_dockLeftAt) m_dockLeftAt = now;
            want = m_dockHover >= 2 || (Dock().IsOpen() && (keep || now - m_dockLeftAt < 500));
        }
        else m_dockHover = 0;

        if (!want)
        {
            if (Dock().IsOpen()) ::Multivy::Trace::Log(L"ui: dock down");
            if (Dock().IsOpen()) Dock().IsOpen(false);
            m_dockLeftAt = 0;
            return;
        }
        // An open pop-up doesn't follow a new offset: opened again there.
        moved = PlaceDock() || moved;
        if (moved && Dock().IsOpen()) Dock().IsOpen(false);
        if (!Dock().IsOpen())
        {
            Dock().IsOpen(true);
            ::Multivy::Trace::Log(L"ui: dock up" + std::wstring(covered ? L", over the apps" : L"") + L" at " +
                                  std::to_wstring(static_cast<int>(Dock().HorizontalOffset())) + L"," +
                                  std::to_wstring(static_cast<int>(Dock().VerticalOffset())));
        }

        // The instance's windows lie over this window: the dock - and its
        // menus and tooltips - go above them, as top-most windows, while it
        // is up. Under nothing, they stay as they are.
        struct Find { HWND Window; RECT Area; bool Covered; };
        Find find{ m_window, ViewOnScreen(), covered };
        EnumThreadWindows(GetCurrentThreadId(), [](HWND hwnd, LPARAM param) -> BOOL
        {
            auto& f = *reinterpret_cast<Find*>(param);
            if (hwnd == f.Window || !IsWindowVisible(hwnd) || !(GetWindowLongW(hwnd, GWL_STYLE) & WS_POPUP)) return TRUE;
            RECT r{}, overlap{};
            GetWindowRect(hwnd, &r);
            if (!IntersectRect(&overlap, &r, &f.Area)) return TRUE;
            bool topmost = (GetWindowLongW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
            if (f.Covered != topmost)
                SetWindowPos(hwnd, f.Covered ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&find));
    }

    bool InstancePage::ShowsView() const
    {
        if (m_id.empty() || !Services::Get().Find(m_id)) return false;
        if (m_ownWindow) return true;
        auto& own = Services::Get().InOwnWindow;
        return !(own && own(m_id));
    }

    void InstancePage::ReportView()
    {
        auto& report = Services::Get().ReportView;
        if (!report || !m_window || m_id.empty() || !ShowsView()) return;

        int left = 0, top = 0, right = 0, bottom = 0;
        bool visible = m_active && !m_dialogOpen && !m_testsOpen && XamlRoot() && ViewArea().ActualWidth() > 2 &&
                       ViewArea().ActualHeight() > 2;
        if (visible)
        {
            // From DIPs inside the window's content to pixels from the
            // window's own top-left corner: what the host adds to where the
            // window is to find the view.
            RECT window{};
            GetWindowRect(m_window, &window);
            POINT client{ 0, 0 };
            ClientToScreen(m_window, &client);
            double scale = XamlRoot().RasterizationScale();
            auto at = ViewArea().TransformToVisual(nullptr).TransformPoint({ 0, 0 });
            // Inside the view's border (none in the instance's own window).
            double edge = ViewArea().BorderThickness().Left;
            left = client.x - window.left + static_cast<int>(std::lround((at.X + edge) * scale));
            top = client.y - window.top + static_cast<int>(std::lround((at.Y + edge) * scale));
            right = client.x - window.left + static_cast<int>(std::lround((at.X + ViewArea().ActualWidth() - edge) * scale));
            bottom = client.y - window.top + static_cast<int>(std::lround((at.Y + ViewArea().ActualHeight() - edge) * scale));
        }

        auto now = std::make_tuple(m_window, left, top, right, bottom, visible);
        if (m_lastReport == now) return;
        m_lastReport = now;
        report(m_id, m_window, left, top, right, bottom, visible);
    }

    void InstancePage::Fill()
    {
        auto view = Services::Get().Find(m_id);
        if (!view) return;
        auto const& instance = view->Instance;

        InstanceMark().Glyph(view->Running ? L"" : L"");
        InstanceMark().Foreground(BrushOf(instance.Color));
        InstanceName().Text(instance.Name);
        auto status = ::Multivy::StatusText(*view);
        if (!instance.Folder.empty()) status += L"  ·  " + instance.Folder;
        InstanceStatus().Text(status);

        // Stopped: Start reopens what was open when it stopped.
        bool stopped = !view->Running && !view->Launching;
        StopButton().Visibility(stopped ? Visibility::Collapsed : Visibility::Visible);
        StartButton().Visibility(stopped ? Visibility::Visible : Visibility::Collapsed);
        StopButton().IsEnabled(view->Running && !view->Stopping);
        bool paused = view->Instance.Paused;
        RestartItem().IsChecked(instance.RestartAfterReboot);
        PauseButton().Visibility(stopped ? Visibility::Collapsed : Visibility::Visible);
        PauseButton().IsEnabled(view->Running && !view->Stopping);
        PauseGlyph().Glyph(paused ? L"\uE768" : L"\uE769");
        PauseText().Text(paused ? L"Resume" : L"Pause");
        Automation::AutomationProperties::SetName(PauseButton(), paused ? L"Resume" : L"Pause");
        ToolTipService::SetToolTip(PauseButton(), box_value(paused ? L"Bring its apps back, as they were"
                                                                   : L"Put its apps aside: hidden, almost no processor time, "
                                                                     L"memory handed back"));
        auto reopen = ::Multivy::Core::Instances::ReopenText(instance);
        StartButton().IsEnabled(!reopen.empty());
        ToolTipService::SetToolTip(StartButton(), box_value(reopen.empty() ? L"Nothing to reopen: start an app from the taskbar"
                                                                           : L"Reopens " + reopen));
        DeleteButton().IsEnabled(!view->Running && !view->Launching);
        ToolTipService::SetToolTip(DeleteButton(), box_value(view->Running ? L"Stop the instance first" : L"Delete this instance"));

        // The view became this page's to show, or stopped being: whatever it
        // last reported no longer says where the view is.
        bool shows = ShowsView();
        if (shows != m_showedView)
        {
            m_showedView = shows;
            m_lastReport.reset();
        }
        bool elsewhere = !shows;
        // The test desktop: its button while anything is there, its panel
        // while open (DESIGN.md section 12).
        bool tests = view->Running && (view->TestWindows > 0 || view->TestRuns > 0);
        if (m_testsOpen && !view->Running) SetTestsOpen(false);
        TestsButton().Visibility(tests || m_testsOpen ? Visibility::Visible : Visibility::Collapsed);
        TestsText().Text(view->TestWindows > 0 ? L"Tests · " + std::to_wstring(view->TestWindows) : std::wstring(L"Tests"));
        ElsewherePanel().Visibility(elsewhere && !m_testsOpen ? Visibility::Visible : Visibility::Collapsed);
        ViewHint().Visibility(!elsewhere && !m_testsOpen && (view->Windows.empty() || paused) ? Visibility::Visible
                                                                                              : Visibility::Collapsed);
        std::wstring bar = m_compact ? L"dock" : L"taskbar";
        ViewHint().Text(paused ? L"Paused. Its apps are held to almost no processor time and their memory is handed "
                                 L"back to Windows; they stay open, connections and all. Resume brings them back as they "
                                 L"were. Until the PC restarts: Stop keeps what's open for another day."
                        : stopped && !reopen.empty()
                            ? L"Start reopens what was open: " + reopen + L". Or start an app from the " + bar + L" below."
                            : L"Start an app from the instance's " + bar + L" below. Its windows stay in here.");
        OwnWindowButton().IsEnabled(m_ownWindow || !elsewhere);

        BuildPins();
        BuildWindows();
        ReportView();
    }

    void InstancePage::BuildPins()
    {
        using ::Multivy::Core::Instances::App;
        auto view = Services::Get().Find(m_id);
        if (!view) return;
        auto const& instance = view->Instance;

        // The same pins as last time: nothing to build.
        std::wstring key = instance.Id;
        for (auto const& pin : instance.Taskbar) key += L"|" + pin.Name + L"|" + pin.Path + L"|" + pin.AppId;
        if (key == m_pinsFor) return;
        m_pinsFor = key;

        auto bar = Pins().Children();
        bar.Clear();
        double scale = XamlRoot() ? XamlRoot().RasterizationScale() : 1.0;
        for (size_t i = 0; i < instance.Taskbar.size(); ++i)
        {
            auto const& pin = instance.Taskbar[i];
            auto app = ::Multivy::Core::Instances::AppOf(pin);
            auto iconOf = !pin.Shortcut.empty() ? pin.Shortcut
                          : !pin.Path.empty()   ? pin.Path
                                                : L"shell:AppsFolder\\" + pin.AppId;
            auto button = MakeTaskbarButton(iconOf, pin.Name, scale, app == App::None);
            std::wstring tip = app == App::None    ? pin.Name + L" can't run in an instance"
                               : app == App::Unity ? L"Unity – open a project in this instance"
                               : app == App::Folders ? L"File Explorer – Multivy's folder view, in this instance"
                                                     : pin.Name;
            ToolTipService::SetToolTip(button, box_value(tip));

            if (app == App::Unity)
            {
                // A project first (DESIGN.md section 8).
                MenuFlyout projects;
                projects.Placement(Primitives::FlyoutPlacementMode::TopEdgeAlignedLeft);
                projects.Opening([this, i](IInspectable const& sender, auto&&) { FillUnityMenu(sender.as<MenuFlyout>(), i); });
                button.Flyout(projects);
            }
            else
            {
                button.Click([this, i, app, name = pin.Name](auto&&, auto&&)
                {
                    LaunchProblem().IsOpen(false);
                    if (app == App::None)
                    {
                        ShowProblem(name + L" can't run in an instance",
                                    L"It's a Store app or a place in Windows: there is no program Multivy can start in here.");
                        return;
                    }
                    if (auto& launch = Services::Get().Launch) launch(m_id, i, L"");
                });
            }

            // Right-click: another folder for the apps that open one, and
            // taking the pin off this taskbar.
            MenuFlyout context;
            if (app == App::VsCode || app == App::Folders)
            {
                MenuFlyoutItem other;
                other.Text(L"Open another folder…");
                other.Click([this, i](auto&&, auto&&)
                {
                    if (auto folder = Pick(true, L"Open a folder in this instance"))
                        if (auto& launch = Services::Get().Launch) launch(m_id, i, *folder);
                });
                context.Items().Append(other);
                context.Items().Append(MenuFlyoutSeparator());
            }
            MenuFlyoutItem remove;
            remove.Text(L"Remove from this taskbar");
            remove.Click([this, i](auto&&, auto&&)
            {
                if (auto& removePin = Services::Get().RemovePin)
                    removePin(m_id, i, [weak = get_weak()](std::wstring const& problem, std::wstring const&)
                    {
                        if (auto self = weak.get(); self && !problem.empty()) self->ShowProblem(L"Not removed", problem);
                    });
            });
            context.Items().Append(remove);
            button.ContextFlyout(context);
            bar.Append(button);
        }
    }

    void InstancePage::FillUnityMenu(MenuFlyout const& menu, size_t pin)
    {
        namespace Hub = ::Multivy::Native::UnityHub;
        auto items = menu.Items();
        items.Clear();
        auto view = Services::Get().Find(m_id);
        if (!view) return;

        auto launch = [this, pin](std::wstring const& project)
        {
            LaunchProblem().IsOpen(false);
            if (auto& start = Services::Get().Launch) start(m_id, pin, project);
        };
        auto add = [&](std::wstring const& title, std::wstring const& path, wchar_t const* glyph)
        {
            MenuFlyoutItem item;
            item.Text(title);
            ToolTipService::SetToolTip(item, box_value(path));
            Automation::AutomationProperties::SetHelpText(item, path);
            if (glyph)
            {
                FontIcon icon;
                icon.Glyph(glyph);
                item.Icon(icon);
            }
            item.Click([launch, path](auto&&, auto&&) { launch(path); });
            items.Append(item);
        };

        // The instance's own project, then Hub's latest.
        auto const& folder = view->Instance.Folder;
        bool own = Hub::IsProject(folder);
        if (own) add(Hub::TitleOf(folder), folder, L"");
        int listed = 0;
        bool separated = !own;
        for (auto const& project : Hub::Projects())
        {
            if (own && _wcsicmp(project.Path.c_str(), folder.c_str()) == 0) continue;
            if (!separated)
            {
                items.Append(MenuFlyoutSeparator());
                separated = true;
            }
            add(project.Title, project.Path, nullptr);
            if (++listed == 10) break;
        }

        if (items.Size() > 0) items.Append(MenuFlyoutSeparator());
        MenuFlyoutItem other;
        other.Text(L"Open another project…");
        other.Click([this, launch](auto&&, auto&&)
        {
            if (auto project = Pick(true, L"Open a Unity project in this instance")) launch(*project);
        });
        items.Append(other);
    }

    void InstancePage::FillAddMenu(MenuFlyout const& menu)
    {
        using ::Multivy::Core::Instances::App;
        auto items = menu.Items();
        items.Clear();
        auto view = Services::Get().Find(m_id);
        if (!view) return;

        bool unity = false, folders = false;
        for (auto const& pin : view->Instance.Taskbar)
        {
            auto app = ::Multivy::Core::Instances::AppOf(pin);
            unity |= app == App::Unity;
            folders |= app == App::Folders;
        }

        auto added = [weak = get_weak()](std::wstring const& problem, std::wstring const&)
        {
            if (auto self = weak.get(); self && !problem.empty()) self->ShowProblem(L"Not added", problem);
        };
        auto item = [&](wchar_t const* text, std::function<void()> click)
        {
            MenuFlyoutItem entry;
            entry.Text(text);
            entry.Click([click](auto&&, auto&&) { click(); });
            items.Append(entry);
        };

        if (!unity && !::Multivy::Native::UnityHub::HubExecutable().empty())
            item(L"Unity", [this, added] { Services::Get().AddPin(m_id, L"", L"unity", added); });
        if (!folders)
            item(L"File Explorer (folder view)", [this, added] { Services::Get().AddPin(m_id, L"", L"folders", added); });
        if (items.Size() > 0) items.Append(MenuFlyoutSeparator());
        item(L"A Store app…", [this, added] { PickStoreApp(added); });
        item(L"A program…", [this, added]
        {
            if (auto path = Pick(false, L"Add a program to this instance's taskbar"))
                Services::Get().AddPin(m_id, *path, L"", added);
        });
    }

    winrt::fire_and_forget InstancePage::PickStoreApp(::Multivy::Services::Answered added)
    {
        // Start's packaged apps - Store apps and the user's own MSIX apps -
        // with a filter.
        auto lifetime = get_strong();
        // Start's list takes seconds to read: the dialog opens at once and
        // the list fills when it's in.
        auto apps = std::make_shared<std::vector<::Multivy::Native::Programs::StoreApp>>();

        TextBox filter;
        filter.PlaceholderText(L"Search");
        ListView list;
        list.Height(360);
        list.SelectionMode(ListViewSelectionMode::Single);
        Automation::AutomationProperties::SetName(list, L"Store apps");
        auto fill = [apps, list](std::wstring const& text)
        {
            list.Items().Clear();
            for (auto const& app : *apps)
            {
                auto name = app.Name;
                auto lower = [](std::wstring t) { for (auto& c : t) c = static_cast<wchar_t>(towlower(c)); return t; };
                if (!text.empty() && lower(name).find(lower(text)) == std::wstring::npos) continue;
                ListViewItem item;
                item.Content(box_value(name));
                item.Tag(box_value(app.AppUserModelId));
                Automation::AutomationProperties::SetName(item, name);
                list.Items().Append(item);
            }
        };
        filter.TextChanged([fill, filter](auto&&, auto&&) { fill(std::wstring(filter.Text())); });
        std::thread([apps, fill, filter, queue = Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread()]
        {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            auto found = ::Multivy::Native::Programs::StoreApps();
            CoUninitialize();
            queue.TryEnqueue([apps, fill, filter, found = std::move(found)]
            {
                *apps = found;
                fill(std::wstring(filter.Text()));
            });
        }).detach();
        StackPanel body;
        body.Spacing(8);
        body.Width(420);
        body.Children().Append(filter);
        body.Children().Append(list);

        ContentDialog dialog;
        dialog.XamlRoot(XamlRoot());
        dialog.Title(box_value(L"Add a Store app"));
        dialog.Content(body);
        dialog.PrimaryButtonText(L"Add");
        dialog.CloseButtonText(L"Cancel");
        dialog.DefaultButton(ContentDialogButton::Primary);
        auto picked = std::make_shared<bool>(false);
        list.DoubleTapped([dialog, picked](auto&&, auto&&)
        {
            *picked = true;
            dialog.Hide();
        });

        m_dialogOpen = true;
        ReportView();
        auto result = co_await dialog.ShowAsync();
        m_dialogOpen = false;
        ReportView();
        auto chosen = list.SelectedItem().try_as<ListViewItem>();
        if (!chosen || (result != ContentDialogResult::Primary && !*picked)) co_return;
        auto id = unbox_value_or<hstring>(chosen.Tag(), L"");
        if (!id.empty() && Services::Get().AddPin) Services::Get().AddPin(m_id, std::wstring(id), L"packaged", added);
    }

    std::optional<std::wstring> InstancePage::Pick(bool folder, wchar_t const* title)
    {
        // The shell's picker, as the main window's Browse: not
        // Windows.Storage's, which an unpackaged app must first initialise.
        com_ptr<IFileOpenDialog> picker;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(picker.put()))))
            return std::nullopt;
        DWORD options = 0;
        picker->GetOptions(&options);
        if (folder)
        {
            picker->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        }
        else
        {
            picker->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NODEREFERENCELINKS);
            COMDLG_FILTERSPEC types[]{ { L"Programs and shortcuts", L"*.exe;*.lnk" } };
            picker->SetFileTypes(1, types);
        }
        picker->SetTitle(title);
        if (FAILED(picker->Show(m_window))) return std::nullopt;

        com_ptr<IShellItem> item;
        PWSTR path = nullptr;
        if (FAILED(picker->GetResult(item.put())) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
            return std::nullopt;
        std::wstring result = path;
        CoTaskMemFree(path);
        return result;
    }

    void InstancePage::ShowProblem(std::wstring const& title, std::wstring const& message)
    {
        LaunchProblem().ActionButton(nullptr);
        LaunchProblem().Title(title);
        LaunchProblem().Message(message);
        LaunchProblem().IsOpen(true);
    }

    void InstancePage::BuildWindows()
    {
        auto view = Services::Get().Find(m_id);
        auto list = OpenWindows().Children();
        list.Clear();
        Divider().Visibility(view && !view->Windows.empty() ? Visibility::Visible : Visibility::Collapsed);
        if (!view) return;

        double scale = XamlRoot() ? XamlRoot().RasterizationScale() : 1.0;
        for (auto const& window : view->Windows)
        {
            auto title = window.Title.empty() ? std::wstring(L"(untitled)") : window.Title;
            // Multivy's own window in an instance is the folder view: File
            // Explorer's icon.
            auto icon = window.Executable;
            if (_wcsicmp(icon.c_str(), ::Multivy::Native::Shell::ExecutablePath().c_str()) == 0)
                icon = ::Multivy::Native::Pins::Folders().Path;
            // A minimized window looks like any other: it is still open.
            auto button = MakeTaskbarButton(icon, title, scale, false);
            ToolTipService::SetToolTip(button, box_value(title));
            auto hwnd = window.Hwnd;
            button.IsEnabled(!view->Instance.Paused);
            button.Click([this, hwnd](auto&&, auto&&)
            {
                if (auto& activate = Services::Get().ActivateWindow) activate(m_id, hwnd);
            });

            // Right-click: what a taskbar button's menu has, and Fill the
            // view - for windows without a maximize button of their own.
            MenuFlyout menu;
            menu.ShouldConstrainToRootBounds(false);
            MenuFlyoutItem fill;
            fill.Text(L"Fill the view");
            fill.Click([hwnd](auto&&, auto&&)
            {
                if (auto& fillWindow = Services::Get().FillWindow) fillWindow(hwnd);
            });
            MenuFlyoutItem close;
            if (window.Borrowed)
            {
                // Not the instance's: it goes back where it came from.
                close.Text(L"Give it back");
                close.Click([hwnd](auto&&, auto&&)
                {
                    if (auto& giveBack = Services::Get().ReturnWindow) giveBack(hwnd);
                });
            }
            else
            {
                close.Text(L"Close window");
                close.Click([hwnd](auto&&, auto&&)
                {
                    if (auto& closeWindow = Services::Get().CloseWindow) closeWindow(hwnd);
                });
            }
            menu.Items().Append(fill);
            menu.Items().Append(close);
            button.ContextFlyout(menu);
            list.Append(button);
        }
    }

    // ------------------------------------------------------------ the test desktop

    void InstancePage::SetTestsOpen(bool open)
    {
        if (open == m_testsOpen)
        {
            TestsButton().IsChecked(open);
            return;
        }
        m_testsOpen = open;
        TestsButton().IsChecked(open);
        TestsPanel().Visibility(open ? Visibility::Visible : Visibility::Collapsed);
        if (open)
        {
            if (!m_testsTimer)
            {
                m_testsTimer = DispatcherQueue().CreateTimer();
                m_testsTimer.Interval(std::chrono::milliseconds(500));
                m_testsTimer.Tick([this](auto&&, auto&&) { CaptureTests(); });
            }
            m_testsTimer.Start();
            CaptureTests();
        }
        else
        {
            if (m_testsTimer) m_testsTimer.Stop();
            TestCards().Children().Clear();
            m_cards.clear();
        }
        Fill();
    }

    void InstancePage::CaptureTests()
    {
        if (m_capturing || !m_testsOpen) return;
        m_capturing = true;
        std::thread([weak = get_weak(), id = m_id, queue = DispatcherQueue()]
        {
            std::vector<TestShot> shots;
            if (auto desktop = ::Multivy::Native::TestDesktop::Open(id))
                ::Multivy::Native::TestDesktop::Run(desktop, [&]
                {
                    namespace W = ::Multivy::Native::Windows;
                    for (auto hwnd : ::Multivy::Native::TestDesktop::Windows(desktop))
                    {
                        TestShot shot;
                        shot.Hwnd = hwnd;
                        shot.Title = W::TitleOf(hwnd);
                        auto exe = W::ExecutableOf(W::ProcessOf(hwnd));
                        shot.Program = exe.substr(exe.find_last_of(L"\\/") + 1);
                        shot.Dialog = W::IsDialog(hwnd);
                        Picture(hwnd, shot);
                        // A question's answers - not every button of an
                        // app built as a dialog (Character Map).
                        if (shot.Dialog) shot.Buttons = DialogButtons(hwnd);
                        if (shot.Buttons.size() > 4) shot.Buttons.clear();
                        shots.push_back(std::move(shot));
                    }
                });
            queue.TryEnqueue([weak, id, shots = std::move(shots)]
            {
                auto self = weak.get();
                if (!self) return;
                self->m_capturing = false;
                if (self->m_testsOpen && self->m_id == id) self->ShowTests(shots);
            });
        }).detach();
    }

    void InstancePage::ShowTests(std::vector<TestShot> const& shots)
    {
        // Cards for windows that went, gone; the rest updated in place.
        for (auto i = m_cards.begin(); i != m_cards.end();)
        {
            bool still = std::any_of(shots.begin(), shots.end(), [&](auto const& s) { return s.Hwnd == i->first; });
            if (still)
            {
                ++i;
                continue;
            }
            uint32_t index = 0;
            if (TestCards().Children().IndexOf(i->second.Root, index)) TestCards().Children().RemoveAt(index);
            i = m_cards.erase(i);
        }
        TestsEmpty().Visibility(shots.empty() ? Visibility::Visible : Visibility::Collapsed);

        for (auto const& shot : shots)
        {
            auto& card = m_cards[shot.Hwnd];
            auto hwnd = shot.Hwnd;
            auto id = m_id;
            if (!card.Root)
            {
                card.Root = Border();
                card.Root.Width(340);
                card.Root.Margin(ThicknessHelper::FromLengths(0, 0, 12, 12));
                card.Root.Padding(ThicknessHelper::FromUniformLength(8));
                card.Root.CornerRadius(CornerRadiusHelper::FromUniformRadius(8));
                card.Root.BorderThickness(ThicknessHelper::FromUniformLength(1));
                auto resources = Application::Current().Resources();
                card.Root.Background(resources.Lookup(box_value(L"CardBackgroundFillColorDefaultBrush")).as<Media::Brush>());
                card.Root.BorderBrush(resources.Lookup(box_value(L"CardStrokeColorDefaultBrush")).as<Media::Brush>());
                StackPanel body;
                body.Spacing(6);
                card.Picture = Image();
                card.Picture.Width(ThumbnailWidth);
                card.Picture.Height(ThumbnailHeight);
                card.Picture.Stretch(Media::Stretch::Uniform);
                card.Title = TextBlock();
                card.Title.TextTrimming(TextTrimming::CharacterEllipsis);
                card.Buttons = StackPanel();
                card.Buttons.Orientation(Orientation::Horizontal);
                card.Buttons.Spacing(6);
                body.Children().Append(card.Picture);
                body.Children().Append(card.Title);
                body.Children().Append(card.Buttons);
                card.Root.Child(body);
                TestCards().Children().Append(card.Root);
            }

            auto title = (shot.Title.empty() ? std::wstring(L"(untitled)") : shot.Title) + L"  ·  " + shot.Program;
            card.Title.Text(title);
            Automation::AutomationProperties::SetName(card.Root, shot.Title.empty() ? hstring{ shot.Program } : hstring{ shot.Title });
            ToolTipService::SetToolTip(card.Title, box_value(title));

            if (shot.Width > 0 && shot.Height > 0)
            {
                if (!card.Bitmap || card.Bitmap.PixelWidth() != shot.Width || card.Bitmap.PixelHeight() != shot.Height)
                {
                    card.Bitmap = Media::Imaging::WriteableBitmap(shot.Width, shot.Height);
                    card.Picture.Source(card.Bitmap);
                }
                auto buffer = card.Bitmap.PixelBuffer();
                memcpy(buffer.data(), shot.Pixels.data(), std::min<size_t>(buffer.Length(), shot.Pixels.size()));
                card.Bitmap.Invalidate();
            }

            // A dialog's own buttons, then Close; built again only when they change.
            std::wstring key;
            for (auto const& b : shot.Buttons) key += b + L"\n";
            if (card.ButtonsKey == key && card.Buttons.Children().Size() > 0) continue;
            card.ButtonsKey = key;
            card.Buttons.Children().Clear();
            for (auto const& name : shot.Buttons)
            {
                Button answer;
                answer.Content(box_value(name));
                answer.Click([id, hwnd, name](auto&&, auto&&)
                {
                    OnTestDesktop(id, [hwnd, name] { DialogButtons(hwnd, name); });
                });
                card.Buttons.Children().Append(answer);
            }
            Button close;
            close.Content(box_value(L"Close"));
            Automation::AutomationProperties::SetName(close, L"Close " + (shot.Title.empty() ? shot.Program : shot.Title));
            close.Click([id, hwnd](auto&&, auto&&)
            {
                OnTestDesktop(id, [hwnd] { PostMessageW(hwnd, WM_CLOSE, 0, 0); });
            });
            card.Buttons.Children().Append(close);
        }
    }

    winrt::fire_and_forget InstancePage::OnRename()
    {
        auto view = Services::Get().Find(m_id);
        if (!view) co_return;
        auto lifetime = get_strong();
        auto id = m_id;

        TextBox name;
        name.Text(view->Instance.Name);
        name.MaxLength(40);
        name.SelectAll();
        TextBlock problem;
        problem.Foreground(Application::Current().Resources().Lookup(box_value(L"SystemFillColorCriticalBrush")).as<Media::Brush>());
        StackPanel body;
        body.Spacing(8);
        body.Children().Append(name);
        body.Children().Append(problem);

        ContentDialog dialog;
        dialog.XamlRoot(XamlRoot());
        dialog.Title(box_value(L"Rename instance"));
        dialog.Content(body);
        dialog.PrimaryButtonText(L"Rename");
        dialog.CloseButtonText(L"Cancel");
        dialog.DefaultButton(ContentDialogButton::Primary);

        // Kept open until the host says the name is fine.
        dialog.PrimaryButtonClick([id, name, problem](ContentDialog const& sender, ContentDialogButtonClickEventArgs const& args)
        {
            auto deferral = args.GetDeferral();
            args.Cancel(true);
            if (auto& rename = Services::Get().Rename)
                rename(id, std::wstring(name.Text()), [sender, problem, deferral](std::wstring const& error, std::wstring const&)
                {
                    if (error.empty()) sender.Hide();
                    else problem.Text(error);
                    deferral.Complete();
                });
            else
                deferral.Complete();
        });

        // The instance's windows would cover a dialog over the view.
        m_dialogOpen = true;
        ReportView();
        co_await dialog.ShowAsync();
        m_dialogOpen = false;
        ReportView();
    }

    winrt::fire_and_forget InstancePage::OnDelete()
    {
        auto view = Services::Get().Find(m_id);
        if (!view) co_return;
        auto lifetime = get_strong();
        auto id = m_id;

        ContentDialog dialog;
        dialog.XamlRoot(XamlRoot());
        dialog.Title(box_value(L"Delete " + view->Instance.Name + L"?"));
        dialog.Content(box_value(L"The instance and its taskbar go. Its folder and your files stay as they are."));
        dialog.PrimaryButtonText(L"Delete");
        dialog.CloseButtonText(L"Cancel");
        dialog.DefaultButton(ContentDialogButton::Close);
        m_dialogOpen = true;
        ReportView();
        auto result = co_await dialog.ShowAsync();
        m_dialogOpen = false;
        ReportView();
        if (result != ContentDialogResult::Primary) co_return;

        if (auto& remove = Services::Get().Delete)
            remove(id, [weak = get_weak()](std::wstring const& error, std::wstring const&)
            {
                auto self = weak.get();
                if (!self || error.empty()) return;
                self->LaunchProblem().Title(L"Not deleted");
                self->LaunchProblem().Message(error);
                self->LaunchProblem().IsOpen(true);
            });
    }

    void InstancePage::UpdateStartMenuButton()
    {
        if (m_id.empty()) return;
        bool in = !::Multivy::Native::StartMenu::Find(m_id).empty();
        // Pinned: the filled pin; not: the outline.
        StartMenuGlyph().Glyph(in ? L"\uE841" : L"\uE718");
        hstring what = in ? L"Remove from Start menu" : L"Add to Start menu";
        Microsoft::UI::Xaml::Automation::AutomationProperties::SetName(StartMenuButton(), what);
        ToolTipService::SetToolTip(StartMenuButton(),
                                   box_value(in ? hstring{ L"Remove from Start menu" }
                                                : hstring{ L"Add to Start menu: opens this instance in a window of its own" }));
    }
}
