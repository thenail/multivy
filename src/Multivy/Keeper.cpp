#include "pch.h"
#include "Keeper.h"
#include "Instances.h"
#include "Native/Shell.h"
#include "Native/Windows.h"
#include "Trace.h"

namespace Multivy
{
    namespace W = Native::Windows;
    using Core::Layout::Rect;

    namespace
    {
        std::wstring Describe(HWND hwnd)
        {
            wchar_t text[32];
            swprintf_s(text, L"%p", hwnd);
            return W::ClassOf(hwnd) + L" " + text;
        }
    }

    Keeper::Keeper(Instances& instances) : m_instances(instances)
    {
        TakeOver();
    }

    void Keeper::TakeOver()
    {
        // Instance windows from before - this host was restarted, or Windows
        // didn't shut down after all - are taken over as they are: those
        // hidden by Multivy stay hidden until their view is shown, the rest
        // are hidden now unless their view is on screen.
        struct Found
        {
            Keeper* Self;
            std::vector<std::pair<HWND, std::wstring>> Windows;
        } found{ this, {} };
        EnumWindows([](HWND hwnd, LPARAM context) -> BOOL
        {
            auto f = reinterpret_cast<Found*>(context);
            if (!W::IsHiddenByMultivy(hwnd) && !IsWindowVisible(hwnd)) return TRUE;
            auto id = f->Self->m_instances.InstanceOf(W::ProcessOf(hwnd));
            if (!id.empty() && W::IsPlaceable(hwnd)) f->Windows.emplace_back(hwnd, id);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&found));
        for (auto const& [hwnd, id] : found.Windows) Adopt(hwnd, id, true);
        if (!found.Windows.empty())
            Trace::Log(L"keeper: took over " + std::to_wstring(found.Windows.size()) + L" windows");
    }

    // ------------------------------------------------------------ views

    Rect Keeper::AreaOf(View const& view) const
    {
        auto window = W::WindowRectOf(view.Owner);
        return view.Offset.Offset(window.Left, window.Top);
    }

    std::optional<Rect> Keeper::VisibleArea(std::wstring const& id) const
    {
        // A paused instance's windows stay hidden: their apps are frozen, and
        // a window of a frozen app must not be touched at all - anything that
        // waits for its thread would wait for ever.
        if (m_paused.contains(id)) return std::nullopt;
        auto found = m_views.find(id);
        if (found == m_views.end() || !found->second.Visible || !IsWindow(found->second.Owner)) return std::nullopt;
        return found->second.Area;
    }

    void Keeper::SetPaused(std::wstring const& id, bool paused)
    {
        if (paused == m_paused.contains(id)) return;
        if (paused)
        {
            HideInstance(id);
            m_paused.insert(id);
        }
        else
        {
            m_paused.erase(id);
            ShowInstance(id);
        }
        Notify();
    }

    std::vector<WindowPlace> Keeper::Places(std::wstring const& id) const
    {
        std::vector<WindowPlace> places;
        auto view = m_views.find(id);
        auto area = view == m_views.end() ? Rect{} : view->second.Area;
        for (auto const& [hwnd, kept] : m_windows)
        {
            if (kept.Instance != id || kept.Borrowed || !IsWindow(hwnd)) continue;
            WindowPlace place;
            place.Hwnd = hwnd;
            place.Process = kept.Process;
            place.Fills = kept.Fills;
            place.Main = !kept.Dialog && W::IsResizable(hwnd);
            place.Relative = kept.Hidden || kept.Minimized ? kept.Relative
                                                           : W::FrameOf(hwnd).Offset(-area.Left, -area.Top);
            places.push_back(place);
        }
        return places;
    }

    void Keeper::SetView(std::wstring const& id, HWND owner, Rect const& offset, bool visible)
    {
        auto& view = m_views[id];
        bool wasVisible = view.Visible && IsWindow(view.Owner);
        auto before = view.Area;
        view.Owner = owner;
        view.Offset = offset;
        view.Visible = visible && IsWindow(owner) && !offset.Empty();
        if (view.Visible) view.Area = AreaOf(view);

        if (wasVisible != view.Visible)
            Trace::Log(L"keeper: " + id + L" view " + (view.Visible ? L"shown" : L"hidden") + L" in " + Describe(owner));
        if (wasVisible && !view.Visible) HideInstance(id);
        else if (!wasVisible && view.Visible) ShowInstance(id);
        else if (view.Visible && !(before == view.Area)) Follow(id, before, view.Area);
        // A window changing its presenter (full screen) or being shown again
        // comes in front of the instance's windows without being activated.
        if (view.Visible) Raise(id);
        Notify();
    }

    void Keeper::ClearViews()
    {
        std::vector<std::wstring> shown;
        for (auto const& [id, view] : m_views)
            if (view.Visible) shown.push_back(id);
        m_views.clear();
        for (auto const& id : shown) HideInstance(id);
        Notify();
    }

    // ------------------------------------------------------------ windows

    void Keeper::Adopt(HWND hwnd, std::wstring const& instance, bool atStart)
    {
        Kept kept;
        kept.Hwnd = hwnd;
        kept.Instance = instance;
        kept.Process = W::ProcessOf(hwnd);
        kept.Title = W::TitleOf(hwnd);
        kept.Executable = W::ExecutableOf(kept.Process);
        kept.Dialog = W::IsDialog(hwnd);
        W::Claim(hwnd);
        if (Watch) Watch(kept.Process);

        bool main = !kept.Dialog && W::IsResizable(hwnd);
        auto restored = atStart ? std::nullopt : m_instances.PlaceFor(instance, kept.Process, main);
        if (auto area = VisibleArea(instance))
        {
            if (W::IsHiddenByMultivy(hwnd)) W::ShowKept(hwnd);
            PlaceNew(kept, *area);
            if (restored)
            {
                if (auto frame = Core::Instances::RestoredFrame(*restored, *area))
                {
                    W::PlaceFrame(hwnd, *frame);
                    kept.Hold = frame->Offset(-area->Left, -area->Top);
                    kept.HoldUntil = GetTickCount64() + 3000;
                }
                kept.Fills = restored->Fills;
            }
        }
        else
        {
            // Its instance is not on screen: hidden, and a dialog waiting in
            // it is worth a mark on the tray icon.
            // Where it will go when the instance is shown: centred in the view
            // as it last was, or filling it for an app's main window.
            auto frame = W::FrameOf(hwnd);
            auto last = m_views.contains(instance) ? m_views[instance].Area : Rect{};
            bool first = std::none_of(m_windows.begin(), m_windows.end(),
                                      [&](auto const& entry) { return entry.second.Process == kept.Process; });
            kept.Fills = !kept.Dialog && W::IsResizable(hwnd) && first;
            kept.Relative = last.Empty() ? frame.Offset(-frame.Left, -frame.Top)
                                         : Core::Layout::CenterIn(frame, last, W::IsResizable(hwnd)).Offset(-last.Left, -last.Top);
            if (restored)
            {
                kept.Fills = restored->Fills;
                if (!restored->Fills) kept.Relative = restored->Place;
            }
            kept.Hidden = true;
            if (IsWindowVisible(hwnd)) W::HideKept(hwnd);
        }

        Trace::Log(L"keeper: " + std::wstring(atStart ? L"took over " : L"keeps ") + Describe(hwnd) + L" in " + instance +
                   (kept.Hidden ? L" (hidden)" : L""));
        bool shown = !kept.Hidden;
        auto process = kept.Process;
        m_windows.insert_or_assign(hwnd, std::move(kept));
        m_instances.OnInstanceWindow(instance, process);
        // A window that opens without the foreground - the host starts apps
        // without it - goes behind the foreground window, which is often the
        // view's own: it joins the instance's windows above the view.
        if (shown) Raise(instance);
        Notify();
    }

    void Keeper::PlaceNew(Kept& kept, Rect const& area)
    {
        auto frame = W::FrameOf(kept.Hwnd);

        // An app's main window - resizable, and the first the process shows -
        // fills the view; dialogs and the rest are fitted in, centred if they
        // were somewhere else entirely.
        bool first = std::none_of(m_windows.begin(), m_windows.end(),
                                  [&](auto const& entry) { return entry.second.Process == kept.Process; });
        if (!kept.Dialog && W::IsResizable(kept.Hwnd) && (first || IsZoomed(kept.Hwnd)))
        {
            W::PlaceFrame(kept.Hwnd, area);
            kept.Fills = true;
            return;
        }

        Rect overlap{ std::max(frame.Left, area.Left), std::max(frame.Top, area.Top),
                      std::min(frame.Right, area.Right), std::min(frame.Bottom, area.Bottom) };
        bool resizable = W::IsResizable(kept.Hwnd);
        auto target = overlap.Empty() ? Core::Layout::CenterIn(frame, area, resizable)
                                      : Core::Layout::FitInside(frame, area, resizable).value_or(frame);
        if (!(target == frame)) W::PlaceFrame(kept.Hwnd, target);
    }

    void Keeper::StandDown(bool down)
    {
        if (down == m_standingDown) return;
        m_standingDown = down;
        if (down)
        {
            // Windows is shutting down: every window of every instance an
            // ordinary window again, shown - a "Save changes?" must be seen by
            // the user and by Windows' own shutdown screen - and new ones
            // left alone.
            Release();
            Trace::Log(L"keeper: standing down - Windows is shutting down");
        }
        else
        {
            TakeOver();
            Trace::Log(L"keeper: back - Windows didn't shut down");
        }
        Notify();
    }

    void Keeper::OnShow(HWND hwnd)
    {
        if (m_standingDown) return;
        auto found = m_windows.find(hwnd);
        if (found != m_windows.end())
        {
            // The app showed it again itself; its instance is still hidden.
            if (!VisibleArea(found->second.Instance) || found->second.Minimized) W::HideKept(hwnd);
            return;
        }
        if (!W::IsPlaceable(hwnd)) return;
        auto instance = m_instances.InstanceOf(W::ProcessOf(hwnd));
        if (!instance.empty()) Adopt(hwnd, instance, false);
    }

    void Keeper::OnHide(HWND)
    {
        // An app hiding its own window (a splash, closing to its tray icon)
        // keeps it in the list; it goes when the window does.
    }

    void Keeper::OnDestroy(HWND hwnd)
    {
        if (m_windows.erase(hwnd)) Notify();
    }

    void Keeper::OnLocation(HWND hwnd)
    {
        if (m_standingDown) return;
        // A view's window moved or was resized.
        for (auto& [id, view] : m_views)
        {
            if (view.Owner != hwnd || !view.Visible) continue;
            if (IsIconic(hwnd)) continue;
            auto area = AreaOf(view);
            if (area == view.Area) continue;
            auto before = view.Area;
            view.Area = area;
            // Not stacked again on every step of a drag: coming to the front
            // already did that (OnForeground), and KeepStacked looks twice a
            // second.
            Follow(id, before, area);
        }

        // An instance window moved by anything but the user's own drag - the
        // app restoring where it was last time, a window manager that got to
        // it first, Win+Up - goes back: filling the view, or inside it.
        auto found = m_windows.find(hwnd);
        if (found == m_windows.end() || found->second.Hidden || hwnd == m_dragging) return;
        if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return;
        auto area = VisibleArea(found->second.Instance);
        if (!area) return;
        auto frame = W::FrameOf(hwnd);
        // Its own maximize button fills the view; its restore button gives it
        // back the size it had, inside the view.
        bool zoomed = IsZoomed(hwnd) != 0;
        if (zoomed && !found->second.Zoomed) found->second.Fills = true;
        else if (!zoomed && found->second.Zoomed)
        {
            found->second.Fills = false;
            found->second.HoldUntil = 0;
        }
        found->second.Zoomed = zoomed;
        if (!found->second.Fills && GetTickCount64() < found->second.HoldUntil)
        {
            auto held = found->second.Hold.Offset(area->Left, area->Top);
            held = Core::Layout::FitInside(held, *area, W::IsResizable(hwnd)).value_or(held);
            if (!(frame == held)) W::PlaceFrame(hwnd, held);
            return;
        }
        if (found->second.Fills)
        {
            if (!Core::Layout::Fills(frame, *area)) W::PlaceFrame(hwnd, *area);
        }
        else if (auto inside = Core::Layout::FitInside(frame, *area, W::IsResizable(hwnd)))
        {
            W::PlaceFrame(hwnd, *inside);
        }
    }

    void Keeper::OnMoveSizeStart(HWND hwnd)
    {
        if (m_windows.contains(hwnd)) m_dragging = hwnd;
        // Any window's size as a drag starts: a move keeps it, a resize doesn't.
        auto frame = W::FrameOf(hwnd);
        m_dragStart = { hwnd, frame.Width(), frame.Height() };
    }

    std::optional<std::wstring> Keeper::ViewUnderCursor() const
    {
        POINT cursor{};
        GetCursorPos(&cursor);
        for (auto const& [id, view] : m_views)
        {
            if (!view.Visible) continue;
            auto area = AreaOf(view);
            if (cursor.x >= area.Left && cursor.x < area.Right && cursor.y >= area.Top && cursor.y < area.Bottom) return id;
        }
        return std::nullopt;
    }

    void Keeper::OnMoveSizeEnd(HWND hwnd)
    {
        if (hwnd == m_dragging) m_dragging = nullptr;
        auto frame0 = W::FrameOf(hwnd);
        bool moved = std::get<0>(m_dragStart) == hwnd && std::get<1>(m_dragStart) == frame0.Width() &&
                     std::get<2>(m_dragStart) == frame0.Height();
        m_dragStart = {};
        auto found = m_windows.find(hwnd);

        // A window of the user's dropped on a view with Shift held: brought
        // into that instance, as with "Bring its window in" (DESIGN.md
        // section 9). Without Shift it was only moved across the screen.
        if (found == m_windows.end())
        {
            if (!moved || !W::IsPlaceable(hwnd) || W::IsShell(hwnd)) return;
            if (!(GetAsyncKeyState(VK_SHIFT) & 0x8000)) return;
            if (_wcsicmp(W::ExecutableOf(W::ProcessOf(hwnd)).c_str(), Native::Shell::ExecutablePath().c_str()) == 0) return;
            if (auto id = ViewUnderCursor()) Borrow(hwnd, *id);
            return;
        }

        // A window brought in, dragged back out of the view: given back.
        if (found->second.Borrowed && moved && ViewUnderCursor() != found->second.Instance)
        {
            GiveBack(hwnd);
            return;
        }

        // The user moved or resized one of the instance's windows: kept inside.
        auto area = VisibleArea(found->second.Instance);
        if (!area) return;
        auto frame = W::FrameOf(hwnd);
        if (auto inside = Core::Layout::FitInside(frame, *area, W::IsResizable(hwnd)))
        {
            W::PlaceFrame(hwnd, *inside);
            frame = *inside;
        }
        found->second.Fills = Core::Layout::Fills(frame, *area);
        found->second.Hold = frame.Offset(-area->Left, -area->Top);
        found->second.HoldUntil = GetTickCount64() + 2000;
    }

    void Keeper::OnMinimize(HWND hwnd)
    {
        // A minimized window that isn't on the Windows taskbar would sit as a
        // stub at the bottom of the screen: it is hidden instead, until it is
        // picked on the instance's taskbar.
        auto found = m_windows.find(hwnd);
        if (found == m_windows.end()) return;
        found->second.Minimized = true;
        W::HideKept(hwnd);
        Notify();
    }

    void Keeper::OnForeground(HWND hwnd)
    {
        for (auto const& [id, view] : m_views)
            if (view.Owner == hwnd && view.Visible) Raise(id);
        KeepStacked();
    }

    void Keeper::KeepStacked()
    {
        if (m_standingDown) return;
        // The view's window can come up over its instance's windows without
        // a foreground change Multivy hears of - a new window that opened
        // without the foreground and lost it again, something raising
        // Multivy's window. Whatever did it, the instance's windows go back
        // above it.
        bool any = std::any_of(m_views.begin(), m_views.end(), [](auto const& v) { return v.second.Visible; });
        if (!any || m_windows.empty()) return;

        std::map<HWND, int> position;
        EnumWindows([](HWND hwnd, LPARAM context) -> BOOL
        {
            auto& map = *reinterpret_cast<std::map<HWND, int>*>(context);
            map.emplace(hwnd, static_cast<int>(map.size()));
            return TRUE;
        }, reinterpret_cast<LPARAM>(&position));

        for (auto const& [id, view] : m_views)
        {
            if (!view.Visible || !position.contains(view.Owner)) continue;
            int owner = position[view.Owner];
            bool below = std::any_of(m_windows.begin(), m_windows.end(), [&](auto const& entry)
            {
                auto const& kept = entry.second;
                auto at = position.find(entry.first);
                return kept.Instance == id && !kept.Hidden && !kept.Minimized && at != position.end() && at->second > owner;
            });
            if (below)
            {
                // Logged now and then: a tool that keeps restacking would
                // fill the log.
                if (GetTickCount64() - m_stackLogged > 10000)
                {
                    m_stackLogged = GetTickCount64();
                    Trace::Log(L"keeper: " + id + L"'s windows were under its view - raised");
                }
                Raise(id);
            }
        }
    }

    void Keeper::OnTitle(HWND hwnd)
    {
        auto found = m_windows.find(hwnd);
        if (found == m_windows.end()) return;
        auto title = W::TitleOf(hwnd);
        if (title == found->second.Title) return;
        found->second.Title = title;
        Notify();
    }

    // ------------------------------------------------------------ an instance's windows together

    void Keeper::HideInstance(std::wstring const& id)
    {
        auto area = m_views.contains(id) ? m_views[id].Area : Rect{};
        for (auto& [hwnd, kept] : m_windows)
        {
            if (kept.Instance != id || kept.Hidden) continue;
            auto frame = W::FrameOf(hwnd);
            kept.Relative = frame.Offset(-area.Left, -area.Top);
            kept.Hidden = true;
            if (!kept.Minimized) W::HideKept(hwnd);
        }
    }

    void Keeper::ShowInstance(std::wstring const& id)
    {
        auto area = VisibleArea(id);
        if (!area) return;

        // Shown bottom first, so they keep their order.
        std::vector<HWND> order;
        EnumWindows([](HWND hwnd, LPARAM context) -> BOOL
        {
            reinterpret_cast<std::vector<HWND>*>(context)->push_back(hwnd);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&order));
        for (auto it = order.rbegin(); it != order.rend(); ++it)
        {
            auto found = m_windows.find(*it);
            if (found == m_windows.end() || found->second.Instance != id || !found->second.Hidden) continue;
            auto& kept = found->second;
            kept.Hidden = false;
            if (kept.Minimized) continue;
            auto target = kept.Fills ? *area
                                     : Core::Layout::FitInside(kept.Relative.Offset(area->Left, area->Top), *area, W::IsResizable(*it))
                                           .value_or(kept.Relative.Offset(area->Left, area->Top));
            W::PlaceFrame(*it, target);
            W::ShowKept(*it);
        }
        Raise(id);
    }

    void Keeper::Follow(std::wstring const& id, Rect const& from, Rect const& to)
    {
        std::vector<std::pair<HWND, Rect>> targets;
        for (auto const& [hwnd, kept] : m_windows)
        {
            if (kept.Instance != id || kept.Hidden) continue;
            targets.emplace_back(hwnd, kept.Fills ? to : Core::Layout::Follow(W::FrameOf(hwnd), from, to, W::IsResizable(hwnd)));
        }
        // Told, not waited for (SWP_ASYNCWINDOWPOS): a batch, or a plain
        // SetWindowPos, waits for each app to handle its move, and a busy
        // app (VS Code, the Unity Editor) held up every step of the user's
        // drag. A move alone sends no size, which apps would lay out for.
        for (auto const& [hwnd, frame] : targets)
        {
            auto now = W::WindowRectOf(hwnd);
            auto r = Core::Layout::WindowRectFor(frame, Core::Layout::BordersOf(now, W::FrameOf(hwnd)));
            UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS;
            if (r.Width() == now.Width() && r.Height() == now.Height()) flags |= SWP_NOSIZE;
            SetWindowPos(hwnd, nullptr, r.Left, r.Top, r.Width(), r.Height(), flags);
        }
    }

    void Keeper::Raise(std::wstring const& id)
    {
        // The view's window came to the front: its apps go directly above it,
        // in their own order, so the view and its apps act as one window.
        auto found = m_views.find(id);
        if (found == m_views.end()) return;
        HWND owner = found->second.Owner;

        std::vector<HWND> mine;   // top of the z-order first
        EnumWindows([](HWND hwnd, LPARAM context) -> BOOL
        {
            reinterpret_cast<std::vector<HWND>*>(context)->push_back(hwnd);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&mine));
        std::erase_if(mine, [&](HWND hwnd)
        {
            auto kept = m_windows.find(hwnd);
            return kept == m_windows.end() || kept->second.Instance != id || kept->second.Hidden;
        });
        if (mine.empty()) return;

        HWND above = GetWindow(owner, GW_HWNDPREV);
        if (std::find(mine.begin(), mine.end(), above) != mine.end()) above = HWND_TOP;
        HWND anchor = above ? above : HWND_TOP;
        HDWP batch = BeginDeferWindowPos(static_cast<int>(mine.size()));
        for (auto it = mine.rbegin(); it != mine.rend() && batch; ++it)
            batch = DeferWindowPos(batch, *it, anchor, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (!batch || !EndDeferWindowPos(batch))
            Trace::Log(L"keeper: could not raise " + id + L"'s windows (" + std::to_wstring(GetLastError()) + L")");

        // Windows doesn't let a background process put a window over the
        // foreground window (HWND_TOP does nothing), and a tool that keeps a
        // window of its own glued above the view's window - a window
        // manager's frame - puts that pair back together over the instance's
        // windows. While the user is in the view, its window steps down under
        // them instead: it keeps the foreground.
        std::vector<HWND> order;
        EnumWindows([](HWND hwnd, LPARAM context) -> BOOL
        {
            reinterpret_cast<std::vector<HWND>*>(context)->push_back(hwnd);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&order));
        auto at = [&](HWND hwnd) { return std::find(order.begin(), order.end(), hwnd) - order.begin(); };
        HWND lowest = *std::max_element(mine.begin(), mine.end(), [&](HWND a, HWND b) { return at(a) < at(b); });
        if (at(lowest) > at(owner) && GetForegroundWindow() == owner)
            SetWindowPos(owner, lowest, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    // ------------------------------------------------------------ the taskbar's requests

    void Keeper::Activate(HWND hwnd)
    {
        if (auto found = m_windows.find(hwnd); found != m_windows.end() && m_paused.contains(found->second.Instance)) return;
        auto found = m_windows.find(hwnd);
        if (found == m_windows.end()) return;
        auto& kept = found->second;
        if (kept.Minimized)
        {
            kept.Minimized = false;
            ShowWindow(hwnd, SW_RESTORE);
            if (auto area = VisibleArea(kept.Instance))
            {
                if (kept.Fills) W::PlaceFrame(hwnd, *area);
                else if (auto inside = Core::Layout::FitInside(W::FrameOf(hwnd), *area, W::IsResizable(hwnd)))
                    W::PlaceFrame(hwnd, *inside);
            }
            else
            {
                W::HideKept(hwnd);
            }
        }
        if (!kept.Hidden && !IsWindowVisible(hwnd)) W::ShowKept(hwnd);
        SetForegroundWindow(hwnd);
        Notify();
    }

    void Keeper::Close(HWND hwnd)
    {
        if (m_windows.contains(hwnd)) PostMessageW(hwnd, WM_CLOSE, 0, 0);
    }

    void Keeper::Fill(HWND hwnd)
    {
        auto found = m_windows.find(hwnd);
        if (found == m_windows.end()) return;
        if (auto area = VisibleArea(found->second.Instance))
        {
            if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
            W::PlaceFrame(hwnd, *area);
            found->second.Fills = true;
        }
    }

    void Keeper::Release()
    {
        for (auto& [hwnd, kept] : m_windows)
        {
            // A paused instance's stay as they are, hidden: their apps are
            // frozen until Multivy resumes them.
            if (!IsWindow(hwnd) || m_paused.contains(kept.Instance)) continue;
            W::Unclaim(hwnd);
            if (kept.Hidden || kept.Minimized) W::ShowKept(hwnd);
        }
        m_windows.clear();
    }

    void Keeper::Borrow(HWND hwnd, std::wstring const& id)
    {
        if (!IsWindow(hwnd) || m_windows.contains(hwnd) || !m_views.contains(id)) return;
        // Shown again first if the app had hidden it (a tray app's window).
        if (!IsWindowVisible(hwnd)) ShowWindow(hwnd, SW_SHOWNA);
        if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
        Adopt(hwnd, id, false);
        if (auto found = m_windows.find(hwnd); found != m_windows.end()) found->second.Borrowed = true;
        Trace::Log(L"keeper: borrowed " + Describe(hwnd) + L" into " + id);
        Notify();
    }

    void Keeper::GiveBack(HWND hwnd)
    {
        auto found = m_windows.find(hwnd);
        if (found == m_windows.end() || !found->second.Borrowed) return;
        bool hidden = found->second.Hidden || found->second.Minimized;
        m_windows.erase(found);
        if (IsWindow(hwnd))
        {
            W::Unclaim(hwnd);
            if (hidden) W::ShowKept(hwnd);
        }
        Trace::Log(L"keeper: gave back " + Describe(hwnd));
        Notify();
    }

    void Keeper::GiveBackAll(std::wstring const& id)
    {
        std::vector<HWND> borrowed;
        for (auto const& [hwnd, kept] : m_windows)
            if (kept.Instance == id && kept.Borrowed) borrowed.push_back(hwnd);
        for (auto hwnd : borrowed) GiveBack(hwnd);
    }

    // ------------------------------------------------------------ for the UI

    Core::Json::Value Keeper::WindowsJson(std::wstring const& id) const
    {
        auto list = Core::Json::Value::MakeArray();
        for (auto const& [hwnd, kept] : m_windows)
        {
            if (kept.Instance != id) continue;
            auto o = Core::Json::Value::MakeObject();
            o.Set(L"hwnd", static_cast<double>(reinterpret_cast<uintptr_t>(hwnd)));
            o.Set(L"title", kept.Title);
            o.Set(L"executable", kept.Executable);
            o.Set(L"dialog", kept.Dialog);
            o.Set(L"minimized", kept.Minimized);
            o.Set(L"borrowed", kept.Borrowed);
            list.Append(o);
        }
        return list;
    }

    bool Keeper::NeedsAttention(std::wstring const& id) const
    {
        if (VisibleArea(id) || m_paused.contains(id)) return false;
        return std::any_of(m_windows.begin(), m_windows.end(),
                           [&](auto const& entry) { return entry.second.Instance == id && entry.second.Dialog; });
    }

    bool Keeper::AnyNeedsAttention() const
    {
        return std::any_of(m_windows.begin(), m_windows.end(),
                           [&](auto const& entry) { return entry.second.Dialog && !VisibleArea(entry.second.Instance); });
    }

    void Keeper::Notify()
    {
        if (Changed) Changed();
    }
}
