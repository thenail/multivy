#include "pch.h"
#include "FolderView.h"

#include <ShlObj.h>
#include <ShObjIdl.h>

namespace Multivy::FolderView
{
    namespace
    {
        constexpr wchar_t ClassName[] = L"Multivy.FolderView";
        enum Control : int { BackButton = 101, ForwardButton, UpButton, AddressBox = AddressBoxId };

        /// The bar's height and its buttons', in DIPs.
        constexpr int BarHeight = 44;
        constexpr int ButtonSize = 36;

        bool AppsUseDarkMode()
        {
            DWORD light = 1, size = sizeof(light);
            RegGetValueW(HKEY_CURRENT_USER, LR"(Software\Microsoft\Windows\CurrentVersion\Themes\Personalize)",
                         L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
            return light == 0;
        }

        /// The shell's views follow the dark theme only in a process that
        /// asks: uxtheme's SetPreferredAppMode and AllowDarkModeForWindow, by
        /// ordinal - not documented, but what File Explorer itself uses.
        /// Where they are missing, the view stays light.
        void AllowDarkMode(HWND hwnd)
        {
            static HMODULE uxtheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!uxtheme) return;
            using SetPreferredAppMode = int(WINAPI*)(int);
            using AllowDarkModeForWindow = bool(WINAPI*)(HWND, bool);
            static bool const preferred = []
            {
                if (auto set = reinterpret_cast<SetPreferredAppMode>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(135))))
                    set(1);   // AllowDark: follow the Windows setting
                return true;
            }();
            (void)preferred;
            if (auto allow = reinterpret_cast<AllowDarkModeForWindow>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(133))))
                allow(hwnd, true);
        }

        struct Colors
        {
            COLORREF Background, Field, Border, Text, Dimmed, Pressed;
        };

        Colors ColorsFor(bool dark)
        {
            return dark ? Colors{ RGB(32, 32, 32), RGB(45, 45, 45), RGB(60, 60, 60), RGB(255, 255, 255), RGB(110, 110, 110), RGB(55, 55, 55) }
                        : Colors{ RGB(243, 243, 243), RGB(255, 255, 255), RGB(220, 220, 220), RGB(0, 0, 0), RGB(170, 170, 170), RGB(225, 225, 225) };
        }

        bool FontExists(wchar_t const* face)
        {
            LOGFONTW wanted{};
            wanted.lfCharSet = DEFAULT_CHARSET;
            wcscpy_s(wanted.lfFaceName, face);
            bool found = false;
            HDC dc = GetDC(nullptr);
            EnumFontFamiliesExW(dc, &wanted, [](LOGFONTW const*, TEXTMETRICW const*, DWORD, LPARAM found) -> int
            {
                *reinterpret_cast<bool*>(found) = true;
                return 0;
            }, reinterpret_cast<LPARAM>(&found), 0);
            ReleaseDC(nullptr, dc);
            return found;
        }

        std::wstring NameOf(PCIDLIST_ABSOLUTE pidl, SIGDN form)
        {
            PWSTR name = nullptr;
            std::wstring result;
            if (SUCCEEDED(SHGetNameFromIDList(pidl, form, &name))) result = name;
            CoTaskMemFree(name);
            return result;
        }

        class View : public winrt::implements<View, IExplorerBrowserEvents>
        {
        public:
            bool Create(std::wstring const& folder)
            {
                auto instance = GetModuleHandleW(nullptr);
                SHSTOCKICONINFO stock{ sizeof(stock) };
                SHGetStockIconInfo(SIID_FOLDER, SHGSI_ICON | SHGSI_LARGEICON, &stock);

                WNDCLASSEXW wc{ sizeof(wc) };
                wc.lpfnWndProc = &View::WndProc;
                wc.hInstance = instance;
                wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
                wc.hIcon = stock.hIcon;
                wc.lpszClassName = ClassName;
                RegisterClassExW(&wc);

                m_dark = AppsUseDarkMode();
                m_hwnd = CreateWindowExW(0, ClassName, L"File Explorer", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                         CW_USEDEFAULT, CW_USEDEFAULT, 960, 640, nullptr, nullptr, instance, this);
                if (!m_hwnd) return false;
                ApplyTheme();

                for (int id : { BackButton, ForwardButton, UpButton })
                {
                    HWND button = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 0, 0,
                                                  m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
                    SetWindowTextW(button, id == BackButton ? L"Back" : id == ForwardButton ? L"Forward" : L"Up");
                }
                m_address = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 0, 0,
                                            m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(AddressBox)), instance, nullptr);
                MakeFonts();

                if (FAILED(CoCreateInstance(CLSID_ExplorerBrowser, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(m_browser.put()))))
                    return false;
                RECT area = BrowserArea();
                FOLDERSETTINGS settings{ FVM_DETAILS, 0 };
                if (FAILED(m_browser->Initialize(m_hwnd, &area, &settings))) return false;
                m_browser->SetOptions(EBO_SHOWFRAMES | EBO_NOBORDER);
                m_browser->Advise(this, &m_cookie);

                Layout();
                if (!Navigate(folder))
                {
                    PWSTR home = nullptr;
                    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &home))) Navigate(home);
                    CoTaskMemFree(home);
                }
                ShowWindow(m_hwnd, SW_SHOWNORMAL);
                return true;
            }

            /// Keys for the bar, then the shell view's own (rename, delete,
            /// copy, ...), before the message loop translates them.
            bool PreTranslate(MSG& msg)
            {
                if (msg.message == WM_XBUTTONUP)
                {
                    Go(GET_XBUTTON_WPARAM(msg.wParam) == XBUTTON1 ? SBSP_NAVIGATEBACK : SBSP_NAVIGATEFORWARD);
                    return true;
                }
                if (msg.message < WM_KEYFIRST || msg.message > WM_KEYLAST) return false;

                bool control = GetKeyState(VK_CONTROL) < 0;
                if (msg.message == WM_SYSKEYDOWN)
                {
                    switch (msg.wParam)
                    {
                    case VK_LEFT: Go(SBSP_NAVIGATEBACK); return true;
                    case VK_RIGHT: Go(SBSP_NAVIGATEFORWARD); return true;
                    case VK_UP: Go(SBSP_PARENT); return true;
                    case 'D': FocusAddress(); return true;
                    }
                }
                if (msg.message == WM_KEYDOWN)
                {
                    if (msg.hwnd == m_address)
                    {
                        if (msg.wParam == VK_RETURN)
                        {
                            wchar_t text[2048]{};
                            GetWindowTextW(m_address, text, 2048);
                            if (Navigate(text)) FocusView();
                            else MessageBeep(MB_ICONWARNING);
                            return true;
                        }
                        if (msg.wParam == VK_ESCAPE)
                        {
                            SetWindowTextW(m_address, m_where.c_str());
                            FocusView();
                            return true;
                        }
                        return false;
                    }
                    if ((control && msg.wParam == 'L') || msg.wParam == VK_F4)
                    {
                        FocusAddress();
                        return true;
                    }
                    if (msg.wParam == VK_BROWSER_BACK) { Go(SBSP_NAVIGATEBACK); return true; }
                    if (msg.wParam == VK_BROWSER_FORWARD) { Go(SBSP_NAVIGATEFORWARD); return true; }
                    // Backspace goes back, as in File Explorer - except while
                    // renaming, in the view's own edit box.
                    wchar_t cls[16]{};
                    GetClassNameW(msg.hwnd, cls, 16);
                    if (msg.wParam == VK_BACK && _wcsicmp(cls, L"Edit") != 0)
                    {
                        Go(SBSP_NAVIGATEBACK);
                        return true;
                    }
                }
                if (msg.hwnd != m_address && m_browser)
                    if (auto input = m_browser.try_as<IInputObject>(); input && input->TranslateAcceleratorIO(&msg) == S_OK)
                        return true;
                return false;
            }

            // IExplorerBrowserEvents
            IFACEMETHODIMP OnNavigationPending(PCIDLIST_ABSOLUTE) override { return S_OK; }
            IFACEMETHODIMP OnViewCreated(IShellView*) override { return S_OK; }
            IFACEMETHODIMP OnNavigationFailed(PCIDLIST_ABSOLUTE) override { return S_OK; }
            IFACEMETHODIMP OnNavigationComplete(PCIDLIST_ABSOLUTE pidl) override
            {
                m_where = NameOf(pidl, SIGDN_DESKTOPABSOLUTEEDITING);
                SetWindowTextW(m_address, m_where.c_str());
                auto title = NameOf(pidl, SIGDN_NORMALDISPLAY);
                SetWindowTextW(m_hwnd, title.empty() ? L"File Explorer" : title.c_str());
                EnableWindow(GetDlgItem(m_hwnd, UpButton), !ILIsEmpty(pidl));
                return S_OK;
            }

        private:
            static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
            {
                if (message == WM_NCCREATE)
                {
                    auto self = static_cast<View*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
                    self->m_hwnd = hwnd;
                    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
                }
                auto self = reinterpret_cast<View*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
                return self ? self->Handle(message, wParam, lParam) : DefWindowProcW(hwnd, message, wParam, lParam);
            }

            LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam)
            {
                switch (message)
                {
                case WM_SIZE:
                    Layout();
                    return 0;
                case WM_DPICHANGED:
                {
                    auto r = reinterpret_cast<RECT const*>(lParam);
                    SetWindowPos(m_hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                                 SWP_NOZORDER | SWP_NOACTIVATE);
                    MakeFonts();
                    Layout();
                    return 0;
                }
                case WM_GETMINMAXINFO:
                {
                    double scale = Scale();
                    auto info = reinterpret_cast<MINMAXINFO*>(lParam);
                    info->ptMinTrackSize = { static_cast<LONG>(360 * scale), static_cast<LONG>(240 * scale) };
                    return 0;
                }
                case WM_SETTINGCHANGE:
                    if (lParam && wcscmp(reinterpret_cast<wchar_t const*>(lParam), L"ImmersiveColorSet") == 0)
                    {
                        m_dark = AppsUseDarkMode();
                        ApplyTheme();
                        InvalidateRect(m_hwnd, nullptr, TRUE);
                    }
                    break;
                case WM_SETFOCUS:
                    FocusView();
                    return 0;
                case WM_COMMAND:
                    if (HIWORD(wParam) == BN_CLICKED)
                        switch (LOWORD(wParam))
                        {
                        case BackButton: Go(SBSP_NAVIGATEBACK); return 0;
                        case ForwardButton: Go(SBSP_NAVIGATEFORWARD); return 0;
                        case UpButton: Go(SBSP_PARENT); return 0;
                        }
                    break;
                case WM_ERASEBKGND:
                    return 1;
                case WM_PAINT:
                    Paint();
                    return 0;
                case WM_CTLCOLOREDIT:
                {
                    auto colors = ColorsFor(m_dark);
                    auto dc = reinterpret_cast<HDC>(wParam);
                    SetTextColor(dc, colors.Text);
                    SetBkColor(dc, colors.Field);
                    if (!m_fieldBrush) m_fieldBrush = CreateSolidBrush(colors.Field);
                    return reinterpret_cast<LRESULT>(m_fieldBrush);
                }
                case WM_DRAWITEM:
                    DrawButton(*reinterpret_cast<DRAWITEMSTRUCT const*>(lParam));
                    return TRUE;
                case WM_DESTROY:
                    if (m_browser)
                    {
                        m_browser->Unadvise(m_cookie);
                        m_browser->Destroy();
                        m_browser = nullptr;
                    }
                    if (m_font) DeleteObject(m_font);
                    if (m_glyphs) DeleteObject(m_glyphs);
                    if (m_fieldBrush) DeleteObject(m_fieldBrush);
                    PostQuitMessage(0);
                    return 0;
                }
                return DefWindowProcW(m_hwnd, message, wParam, lParam);
            }

            double Scale() const
            {
                return GetDpiForWindow(m_hwnd) / 96.0;
            }

            int Px(double dips) const
            {
                return static_cast<int>(std::lround(dips * Scale()));
            }

            void ApplyTheme()
            {
                BOOL dark = m_dark;
                DwmSetWindowAttribute(m_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
                AllowDarkMode(m_hwnd);
                if (m_fieldBrush)
                {
                    DeleteObject(m_fieldBrush);
                    m_fieldBrush = nullptr;
                }
            }

            void MakeFonts()
            {
                if (m_font) DeleteObject(m_font);
                if (m_glyphs) DeleteObject(m_glyphs);
                m_font = CreateFontW(-Px(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                     CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
                static bool const fluent = FontExists(L"Segoe Fluent Icons");
                m_glyphs = CreateFontW(-Px(16), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                                       fluent ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets");
                SendMessageW(m_address, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
            }

            RECT BrowserArea() const
            {
                RECT client{};
                GetClientRect(m_hwnd, &client);
                client.top = std::min(client.bottom, static_cast<LONG>(Px(BarHeight)));
                return client;
            }

            /// The address field's box, around the edit control.
            RECT FieldArea() const
            {
                RECT client{};
                GetClientRect(m_hwnd, &client);
                return { Px(8 + 3 * (ButtonSize + 2) + 6), Px(6), std::max<LONG>(client.right - Px(8), Px(160)),
                         Px(BarHeight - 6) };
            }

            void Layout()
            {
                if (!m_hwnd) return;
                int top = Px((BarHeight - ButtonSize) / 2.0);
                for (int i = 0; i < 3; ++i)
                    SetWindowPos(GetDlgItem(m_hwnd, BackButton + i), nullptr, Px(8 + i * (ButtonSize + 2)), top,
                                 Px(ButtonSize), Px(ButtonSize), SWP_NOZORDER | SWP_NOACTIVATE);

                // The edit box sits centred in its field, one line high.
                auto field = FieldArea();
                HDC dc = GetDC(m_address);
                auto old = SelectObject(dc, m_font);
                TEXTMETRICW metrics{};
                GetTextMetricsW(dc, &metrics);
                SelectObject(dc, old);
                ReleaseDC(m_address, dc);
                int height = metrics.tmHeight + 2;
                SetWindowPos(m_address, nullptr, field.left + Px(10), (field.top + field.bottom - height) / 2,
                             field.right - field.left - Px(20), height, SWP_NOZORDER | SWP_NOACTIVATE);

                if (m_browser)
                {
                    auto area = BrowserArea();
                    m_browser->SetRect(nullptr, area);
                }
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }

            void Paint()
            {
                PAINTSTRUCT paint;
                HDC dc = BeginPaint(m_hwnd, &paint);
                auto colors = ColorsFor(m_dark);
                RECT client{};
                GetClientRect(m_hwnd, &client);
                RECT bar{ 0, 0, client.right, Px(BarHeight) };
                HBRUSH background = CreateSolidBrush(colors.Background);
                FillRect(dc, &bar, background);
                DeleteObject(background);

                auto field = FieldArea();
                HBRUSH fill = CreateSolidBrush(colors.Field);
                HPEN border = CreatePen(PS_SOLID, 1, colors.Border);
                auto oldBrush = SelectObject(dc, fill);
                auto oldPen = SelectObject(dc, border);
                RoundRect(dc, field.left, field.top, field.right, field.bottom, Px(8), Px(8));
                SelectObject(dc, oldBrush);
                SelectObject(dc, oldPen);
                DeleteObject(fill);
                DeleteObject(border);
                EndPaint(m_hwnd, &paint);
            }

            void DrawButton(DRAWITEMSTRUCT const& item)
            {
                auto colors = ColorsFor(m_dark);
                bool pressed = item.itemState & ODS_SELECTED;
                bool disabled = item.itemState & ODS_DISABLED;
                HBRUSH background = CreateSolidBrush(colors.Background);
                FillRect(item.hDC, &item.rcItem, background);
                DeleteObject(background);
                if (pressed)
                {
                    HBRUSH down = CreateSolidBrush(colors.Pressed);
                    auto oldBrush = SelectObject(item.hDC, down);
                    auto oldPen = SelectObject(item.hDC, GetStockObject(NULL_PEN));
                    RoundRect(item.hDC, item.rcItem.left, item.rcItem.top, item.rcItem.right + 1, item.rcItem.bottom + 1,
                              Px(8), Px(8));
                    SelectObject(item.hDC, oldBrush);
                    SelectObject(item.hDC, oldPen);
                    DeleteObject(down);
                }
                wchar_t const* glyph = item.CtlID == BackButton ? L"" : item.CtlID == ForwardButton ? L"" : L"";
                SetBkMode(item.hDC, TRANSPARENT);
                SetTextColor(item.hDC, disabled ? colors.Dimmed : colors.Text);
                auto oldFont = SelectObject(item.hDC, m_glyphs);
                RECT r = item.rcItem;
                DrawTextW(item.hDC, glyph, 1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(item.hDC, oldFont);
            }

            bool Navigate(std::wstring const& text)
            {
                if (!m_browser || text.empty()) return false;
                wchar_t expanded[2048]{};
                ExpandEnvironmentStringsW(text.c_str(), expanded, 2048);
                PIDLIST_ABSOLUTE pidl = nullptr;
                if (FAILED(SHParseDisplayName(expanded, nullptr, &pidl, 0, nullptr))) return false;
                bool ok = SUCCEEDED(m_browser->BrowseToIDList(pidl, SBSP_ABSOLUTE));
                ILFree(pidl);
                return ok;
            }

            void Go(UINT how)
            {
                if (m_browser) m_browser->BrowseToIDList(nullptr, how);
            }

            void FocusAddress()
            {
                SetFocus(m_address);
                SendMessageW(m_address, EM_SETSEL, 0, -1);
            }

            void FocusView()
            {
                winrt::com_ptr<IShellView> view;
                HWND hwnd = nullptr;
                if (m_browser && SUCCEEDED(m_browser->GetCurrentView(IID_PPV_ARGS(view.put()))) &&
                    SUCCEEDED(view->GetWindow(&hwnd)) && hwnd)
                    SetFocus(hwnd);
            }

            HWND m_hwnd{};
            HWND m_address{};
            HFONT m_font{};
            HFONT m_glyphs{};
            HBRUSH m_fieldBrush{};
            bool m_dark{ false };
            winrt::com_ptr<IExplorerBrowser> m_browser;
            DWORD m_cookie{ 0 };
            std::wstring m_where;
        };
    }

    int Run(std::wstring const& folder)
    {
        // OLE, not just COM: the view drags and drops.
        if (FAILED(OleInitialize(nullptr))) return 1;
        int code = 0;
        {
            auto view = winrt::make_self<View>();
            if (!view->Create(folder))
                code = 1;
            else
            {
                MSG msg;
                while (GetMessageW(&msg, nullptr, 0, 0))
                {
                    if (view->PreTranslate(msg)) continue;
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            }
        }
        OleUninitialize();
        return code;
    }
}
