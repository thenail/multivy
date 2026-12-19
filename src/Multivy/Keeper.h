#pragma once

#include <functional>
#include <map>
#include <set>
#include <optional>
#include <string>
#include <tuple>
#include "Json.h"
#include "Instances.h"
#include "Layout/Geometry.h"

namespace Multivy
{
    class Instances;

    /// The window keeper (DESIGN.md section 9): keeps each instance's windows
    /// inside the instance's view - the area of a Multivy window the UI
    /// reports - and hidden while the instance has no view on screen.
    ///
    /// Instance windows stay top-level windows of their own apps; nothing is
    /// re-parented. Each is owned by a hidden window of Multivy's, on a thread
    /// of its own (an owner joins the owned window's thread to its input, so
    /// that thread does nothing else): owned, a window leaves the user's
    /// taskbar and Alt+Tab, window managers leave it alone, and it keeps its
    /// own title bar (spike R10).
    class Keeper
    {
    public:
        using Rect = Core::Layout::Rect;

        explicit Keeper(Instances& instances);

        /// Where an instance's view is: a rectangle inside the owner window,
        /// as offsets from that window's top-left corner, so a move of the
        /// window alone needs nothing from the UI. Not visible: another page,
        /// a minimized or closed window.
        void SetView(std::wstring const& id, HWND owner, Rect const& offset, bool visible);

        /// The UI process is gone: every view with it.
        void ClearViews();

        // Window events, from the host's WinEvent hooks.
        void OnShow(HWND hwnd);
        void OnHide(HWND hwnd);
        void OnDestroy(HWND hwnd);
        void OnLocation(HWND hwnd);
        void OnMoveSizeStart(HWND hwnd);
        void OnMoveSizeEnd(HWND hwnd);
        void OnMinimize(HWND hwnd);
        void OnForeground(HWND hwnd);
        void OnTitle(HWND hwnd);

        /// Paused: the instance's windows hidden and left alone - their apps
        /// are frozen - until it is resumed.
        void SetPaused(std::wstring const& id, bool paused);

        /// Where each of the instance's own windows is in its view.
        std::vector<WindowPlace> Places(std::wstring const& id) const;

        /// Puts any shown instance's windows that have got under their view's
        /// window back above it. Cheap; the host calls it often.
        void KeepStacked();

        bool IsKept(HWND hwnd) const { return m_windows.contains(hwnd); }
        /// The instance a kept window is in; empty for one not kept.
        std::wstring InstanceOfKept(HWND hwnd) const
        {
            auto found = m_windows.find(hwnd);
            return found == m_windows.end() ? std::wstring() : found->second.Instance;
        }

        /// The instance's windows, for its taskbar.
        Core::Json::Value WindowsJson(std::wstring const& id) const;

        /// A dialog is waiting in the instance while it has no view on screen.
        bool NeedsAttention(std::wstring const& id) const;
        bool AnyNeedsAttention() const;

        /// From the instance's taskbar: to the front (restored, shown), close,
        /// fill the view.
        void Activate(HWND hwnd);
        void Close(HWND hwnd);
        void Fill(HWND hwnd);

        /// Multivy is quitting: every window shown and made an ordinary app
        /// window again, so nothing is left hidden or off the taskbar.
        void Release();

        /// Windows is shutting down (true): released, and new windows left
        /// alone; or it didn't after all (false): taken over again.
        void StandDown(bool down);

        /// The user brought a window of an app outside every instance into
        /// this one (it opened there instead): kept like the instance's own
        /// until given back - by the user, or when the instance stops.
        void Borrow(HWND hwnd, std::wstring const& id);
        void GiveBack(HWND hwnd);
        void GiveBackAll(std::wstring const& id);

        /// The windows or their attention changed.
        std::function<void()> Changed;
        /// A process now has windows Multivy keeps: its moves must be watched.
        std::function<void(DWORD)> Watch;

    private:
        struct Kept
        {
            HWND Hwnd{};
            std::wstring Instance;
            DWORD Process{};
            std::wstring Title;
            std::wstring Executable;
            bool Dialog{ false };
            /// Hidden by Multivy, with its instance.
            bool Hidden{ false };
            /// Minimized by the user: hidden until picked on the taskbar.
            bool Minimized{ false };
            /// Fills the view, and goes on filling it as the view changes.
            bool Fills{ false };
            /// Maximized by its own button: it fills the view until restored.
            bool Zoomed{ false };
            /// An app outside the instance, brought in by the user.
            bool Borrowed{ false };
            /// A place just given to it - by the user's drag, or put back from
            /// the last time - held for a moment against anything else moving
            /// it (a window manager snapping a dropped window into its zone):
            /// from the view's corner, until HoldUntil (GetTickCount64).
            Rect Hold;
            ULONGLONG HoldUntil{ 0 };
            /// Where it was in the view when hidden, from the view's corner.
            Rect Relative;
        };

        struct View
        {
            HWND Owner{};
            Rect Offset;
            bool Visible{ false };
            Rect Area;
        };

        void Adopt(HWND hwnd, std::wstring const& instance, bool atStart);
        /// Every instance window already there, taken over.
        void TakeOver();
        std::optional<Rect> VisibleArea(std::wstring const& id) const;
        Rect AreaOf(View const& view) const;
        void PlaceNew(Kept& kept, Rect const& area);
        void HideInstance(std::wstring const& id);
        void ShowInstance(std::wstring const& id);
        void Follow(std::wstring const& id, Rect const& from, Rect const& to);
        void Raise(std::wstring const& id);
        /// The shown view the mouse is over, if any.
        std::optional<std::wstring> ViewUnderCursor() const;
        void Notify();

        Instances& m_instances;
        std::map<HWND, Kept> m_windows;
        std::map<std::wstring, View> m_views;
        /// The window the user is dragging or resizing, left alone until done.
        HWND m_dragging{};
        /// The window whose move or resize started last, and its size then.
        std::tuple<HWND, int, int> m_dragStart{};
        ULONGLONG m_stackLogged{ 0 };
        std::set<std::wstring> m_paused;
        bool m_standingDown{ false };
    };
}
