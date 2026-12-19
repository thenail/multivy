#include "pch.h"
#include "AgentCursors.h"

#include <d2d1.h>
#include <dwrite.h>

namespace Multivy
{
    namespace
    {
        constexpr wchar_t CursorClass[] = L"Multivy.AgentCursor";
        constexpr wchar_t ControlClass[] = L"Multivy.AgentCursors";
        constexpr UINT WM_DRAIN = WM_APP + 1;
        constexpr UINT_PTR FrameTimer = 1;
        constexpr UINT FrameMs = 15;
        /// A cursor nobody moved for this long goes away: its agent stopped
        /// working, or its MCP server is gone.
        constexpr ULONGLONG IdleHideMs = 8000;
        constexpr ULONGLONG PressMs = 180;
        /// Resting, a cursor is placed again this often, in case a window
        /// came between it and its window.
        constexpr ULONGLONG RestingPlaceMs = 250;

        constexpr COLORREF Palette[] = { RGB(232, 116, 59), RGB(59, 130, 232), RGB(46, 160, 90), RGB(160, 90, 220),
                                         RGB(214, 64, 110), RGB(18, 146, 156), RGB(196, 142, 18), RGB(104, 112, 228) };

        UINT DpiAt(POINT at)
        {
            UINT x = 96, y = 96;
            if (HMONITOR monitor = MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST))
                GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y);
            return x ? x : 96;
        }

        /// Direct2D and DirectWrite for the cursor thread, made once.
        struct Drawing
        {
            winrt::com_ptr<ID2D1Factory> D2d;
            winrt::com_ptr<IDWriteFactory> Write;
            bool Ready()
            {
                if (!D2d && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, D2d.put()))) return false;
                if (!Write && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                                         reinterpret_cast<IUnknown**>(Write.put()))))
                    return false;
                return true;
            }
        };
        thread_local Drawing drawing;

        D2D1_COLOR_F ColorOf(COLORREF c, float alpha)
        {
            return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f, alpha);
        }
    }

    struct AgentCursors::Cursor
    {
        HWND Hwnd{};
        std::wstring Instance;
        std::wstring Label;
        COLORREF Color{};
        HWND Above{};
        POINT From{}, To{}, Now{};
        ULONGLONG GlideStart{ 0 };
        int GlideMs{ 0 };
        bool Gliding{ false };
        bool PressPending{ false };
        bool Pressed{ false };
        ULONGLONG PressedUntil{ 0 };
        ULONGLONG LastUpdate{ 0 };
        ULONGLONG LastPlaced{ 0 };
        bool Shown{ false };
        UINT Dpi{ 0 };
        int Width{ 0 }, Height{ 0 }, Tip{ 0 };
    };

    COLORREF AgentCursors::ColorFor(std::wstring const& instanceId)
    {
        size_t hash = 0;
        for (wchar_t ch : instanceId) hash = hash * 31 + ch;
        return Palette[hash % std::size(Palette)];
    }

    AgentCursors::AgentCursors() : m_thread([this] { Run(); }) {}

    AgentCursors::~AgentCursors()
    {
        for (int i = 0; i < 100 && !m_control.load(); ++i) Sleep(10);
        if (HWND control = m_control.load()) PostMessageW(control, WM_CLOSE, 0, 0);
        if (m_thread.joinable()) m_thread.join();
    }

    void AgentCursors::Apply(Update update)
    {
        {
            std::lock_guard lock(m_lock);
            m_queue.push_back(std::move(update));
        }
        if (HWND control = m_control.load()) PostMessageW(control, WM_DRAIN, 0, 0);
    }

    void AgentCursors::HideInstance(std::wstring const& instanceId)
    {
        {
            std::lock_guard lock(m_lock);
            m_hideInstances.push_back(instanceId);
        }
        if (HWND control = m_control.load()) PostMessageW(control, WM_DRAIN, 0, 0);
    }

    void AgentCursors::Run()
    {
        // Physical pixels, as the MCP server's points are.
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSEXW cursor{ sizeof(cursor) };
        cursor.lpfnWndProc = DefWindowProcW;
        cursor.hInstance = instance;
        cursor.lpszClassName = CursorClass;
        RegisterClassExW(&cursor);
        WNDCLASSEXW control{ sizeof(control) };
        control.lpfnWndProc = ControlProc;
        control.hInstance = instance;
        control.lpszClassName = ControlClass;
        RegisterClassExW(&control);
        HWND hwnd = CreateWindowExW(0, ControlClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, this);
        m_control = hwnd;
        Drain();   // what came before the window

        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0)
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        for (auto& [key, c] : m_cursors)
            if (c->Hwnd) DestroyWindow(c->Hwnd);
        m_cursors.clear();
        drawing = {};
    }

    LRESULT CALLBACK AgentCursors::ControlProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_NCCREATE)
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams));
        auto self = reinterpret_cast<AgentCursors*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (message)
        {
        case WM_DRAIN:
            if (self) self->Drain();
            return 0;
        case WM_TIMER:
            if (self && wParam == FrameTimer) self->Tick();
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    void AgentCursors::Drain()
    {
        std::deque<Update> updates;
        std::deque<std::wstring> hides;
        {
            std::lock_guard lock(m_lock);
            updates.swap(m_queue);
            hides.swap(m_hideInstances);
        }
        for (auto const& id : hides)
            for (auto& [key, c] : m_cursors)
                if (c->Instance == id) HideCursor(*c);

        auto now = GetTickCount64();
        for (auto& u : updates)
        {
            auto& slot = m_cursors[u.Key];
            if (u.Hide)
            {
                if (slot) HideCursor(*slot);
                continue;
            }
            if (!slot)
            {
                slot = std::make_unique<Cursor>();
                slot->Instance = u.Key.substr(0, u.Key.find(L':'));
                slot->Hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                             CursorClass, u.Label.c_str(), WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                                             GetModuleHandleW(nullptr), nullptr);
            }
            auto& c = *slot;
            if (!c.Hwnd) continue;
            UINT dpi = DpiAt(u.At);
            bool repaint = c.Label != u.Label || c.Color != u.Color || c.Dpi != dpi;
            c.Label = u.Label;
            c.Color = u.Color;
            c.Dpi = dpi;
            c.Above = u.Above;
            c.LastUpdate = now;
            // A cursor that wasn't shown appears where it points.
            if (!c.Shown) c.Now = u.At;
            c.From = c.Now;
            c.To = u.At;
            c.GlideStart = now;
            c.GlideMs = c.Shown ? std::max(0, u.GlideMs) : 0;
            c.Gliding = true;
            if (u.Press) c.PressPending = true;
            if (repaint || !c.Width) Paint(c);
            if (!c.Shown)
            {
                Place(c);
                ShowWindow(c.Hwnd, SW_SHOWNOACTIVATE);
                c.Shown = true;
            }
        }
        if (!m_ticking && m_control.load())
        {
            SetTimer(m_control.load(), FrameTimer, FrameMs, nullptr);
            m_ticking = true;
        }
        Tick();
    }

    void AgentCursors::Tick()
    {
        auto now = GetTickCount64();
        bool any = false;
        for (auto& [key, cursor] : m_cursors)
        {
            auto& c = *cursor;
            if (!c.Shown) continue;
            // Its window gone, hidden (the instance's view closed, the
            // instance paused) or minimized; or its agent quiet for a while.
            if (!IsWindow(c.Above) || !IsWindowVisible(c.Above) || IsIconic(c.Above) ||
                (!c.Gliding && !c.Pressed && !c.PressPending && now - c.LastUpdate > IdleHideMs))
            {
                HideCursor(c);
                continue;
            }
            any = true;
            bool moved = false;
            if (c.Gliding)
            {
                double t = c.GlideMs ? std::min(1.0, static_cast<double>(now - c.GlideStart) / c.GlideMs) : 1.0;
                double e = 1 - std::pow(1 - t, 3);   // ease out
                c.Now = { c.From.x + static_cast<LONG>(std::lround((c.To.x - c.From.x) * e)),
                          c.From.y + static_cast<LONG>(std::lround((c.To.y - c.From.y) * e)) };
                moved = true;
                if (t >= 1)
                {
                    c.Gliding = false;
                    c.LastUpdate = now;
                    if (c.PressPending)
                    {
                        c.PressPending = false;
                        c.Pressed = true;
                        c.PressedUntil = now + PressMs;
                        Paint(c);
                    }
                }
            }
            if (c.Pressed && now >= c.PressedUntil)
            {
                c.Pressed = false;
                c.LastUpdate = now;
                Paint(c);
                moved = true;
            }
            if (moved || now - c.LastPlaced >= RestingPlaceMs) Place(c);
        }
        if (!any && m_ticking)
        {
            KillTimer(m_control.load(), FrameTimer);
            m_ticking = false;
        }
    }

    void AgentCursors::Place(Cursor& c)
    {
        // Just above its window: below the nearest window above that one
        // which isn't a cursor - the user's windows stay on top of it.
        auto ours = [this](HWND h)
        {
            for (auto const& [key, other] : m_cursors)
                if (other->Hwnd == h) return true;
            return false;
        };
        HWND above = c.Above ? GetWindow(c.Above, GW_HWNDPREV) : nullptr;
        while (above && ours(above)) above = GetWindow(above, GW_HWNDPREV);
        UINT flags = SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
        if (above == c.Hwnd) flags |= SWP_NOZORDER;
        SetWindowPos(c.Hwnd, above ? above : HWND_TOP, c.Now.x - c.Tip, c.Now.y - c.Tip, 0, 0, flags);
        c.LastPlaced = GetTickCount64();
    }

    void AgentCursors::HideCursor(Cursor& c)
    {
        if (c.Hwnd && c.Shown) ShowWindow(c.Hwnd, SW_HIDE);
        c.Shown = false;
        c.Gliding = false;
        c.Pressed = false;
        c.PressPending = false;
    }

    void AgentCursors::Paint(Cursor& c)
    {
        if (!drawing.Ready()) return;
        float s = c.Dpi / 96.0f;
        int tip = static_cast<int>(18 * s);
        float pad = 6 * s, tagHeight = 20 * s;

        winrt::com_ptr<IDWriteTextFormat> format;
        if (FAILED(drawing.Write->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                                   DWRITE_FONT_STRETCH_NORMAL, 12 * s, L"", format.put())))
            return;
        format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        winrt::com_ptr<IDWriteTextLayout> layout;
        float textWidth = 0;
        if (SUCCEEDED(drawing.Write->CreateTextLayout(c.Label.c_str(), static_cast<UINT32>(c.Label.size()), format.get(),
                                                      2000, tagHeight, layout.put())))
        {
            DWRITE_TEXT_METRICS metrics{};
            layout->GetMetrics(&metrics);
            textWidth = metrics.widthIncludingTrailingWhitespace;
        }
        float tagLeft = tip + 14 * s, tagTop = tip + 22 * s;
        int width = static_cast<int>(std::ceil(tagLeft + textWidth + 2 * pad + 4));
        int height = static_cast<int>(std::ceil(tagTop + tagHeight + 4));

        BITMAPINFO info{};
        info.bmiHeader = { sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB };
        void* bits = nullptr;
        HDC screen = GetDC(nullptr);
        HDC memory = CreateCompatibleDC(screen);
        HBITMAP dib = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        auto old = SelectObject(memory, dib);

        auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                                                       D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                                                       96, 96);
        winrt::com_ptr<ID2D1DCRenderTarget> target;
        RECT bounds{ 0, 0, width, height };
        if (dib && SUCCEEDED(drawing.D2d->CreateDCRenderTarget(&properties, target.put())) &&
            SUCCEEDED(target->BindDC(memory, &bounds)))
        {
            winrt::com_ptr<ID2D1SolidColorBrush> fill, white;
            target->CreateSolidColorBrush(ColorOf(c.Color, 1), fill.put());
            target->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), white.put());
            target->BeginDraw();
            target->Clear(D2D1::ColorF(0, 0, 0, 0));
            target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            if (c.Pressed)
            {
                winrt::com_ptr<ID2D1SolidColorBrush> ring;
                target->CreateSolidColorBrush(ColorOf(c.Color, 0.85f), ring.put());
                float r = 14 * s;
                target->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(static_cast<float>(tip), static_cast<float>(tip)), r, r),
                                    ring.get(), 3 * s);
            }
            // The arrow, its tip at (tip, tip).
            winrt::com_ptr<ID2D1PathGeometry> arrow;
            if (SUCCEEDED(drawing.D2d->CreatePathGeometry(arrow.put())))
            {
                winrt::com_ptr<ID2D1GeometrySink> sink;
                arrow->Open(sink.put());
                float k = 1.3f * s;
                D2D1_POINT_2F const points[] = { { 0, 17 }, { 4.5f, 13 }, { 7.5f, 20 }, { 10, 19 }, { 7, 12.5f }, { 12.5f, 12.5f } };
                sink->BeginFigure(D2D1::Point2F(static_cast<float>(tip), static_cast<float>(tip)), D2D1_FIGURE_BEGIN_FILLED);
                for (auto p : points) sink->AddLine(D2D1::Point2F(tip + p.x * k, tip + p.y * k));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                target->FillGeometry(arrow.get(), fill.get());
                target->DrawGeometry(arrow.get(), white.get(), 1.5f * s);
            }
            // The name tag.
            winrt::com_ptr<ID2D1SolidColorBrush> tag;
            target->CreateSolidColorBrush(ColorOf(c.Color, 0.92f), tag.put());
            auto tagRect = D2D1::RectF(tagLeft, tagTop, tagLeft + textWidth + 2 * pad, tagTop + tagHeight);
            target->FillRoundedRectangle(D2D1::RoundedRect(tagRect, tagHeight / 2, tagHeight / 2), tag.get());
            target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
            if (layout)
                target->DrawTextLayout(D2D1::Point2F(tagLeft + pad, tagTop), layout.get(), white.get());
            target->EndDraw();

            POINT position{ c.Now.x - tip, c.Now.y - tip };
            SIZE size{ width, height };
            POINT origin{ 0, 0 };
            BLENDFUNCTION blend{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(c.Hwnd, screen, &position, &size, memory, &origin, 0, &blend, ULW_ALPHA);
            c.Width = width;
            c.Height = height;
            c.Tip = tip;
        }
        SelectObject(memory, old);
        if (dib) DeleteObject(dib);
        DeleteDC(memory);
        ReleaseDC(nullptr, screen);
    }
}
