#pragma once

#include <string>
#include <vector>
#include "Layout/Geometry.h"

/// Small facts about other apps' top-level windows, and the few things
/// Multivy does to them (DESIGN.md section 9).
namespace Multivy::Native::Windows
{
    using Core::Layout::Rect;

    DWORD ProcessOf(HWND hwnd);
    std::wstring ClassOf(HWND hwnd);
    std::wstring TitleOf(HWND hwnd);
    /// The program a process runs, for its icon.
    std::wstring ExecutableOf(DWORD processId);
    /// When a process started: with its id, what tells it from a later
    /// process given the same id.
    uint64_t StartTimeOf(DWORD processId);
    /// The process with this id and start time is still running - not just
    /// still there because something holds a handle to it.
    bool IsRunning(DWORD processId, uint64_t startTime);

    /// The folder Multivy's folder view (its window) shows: its address box,
    /// when that is a folder on disk; empty otherwise.
    std::wstring FolderViewPath(HWND hwnd);
    /// The processes running this program (a full path, any case).
    std::vector<DWORD> ProcessesRunning(std::wstring const& executable);

    Rect WindowRectOf(HWND hwnd);
    /// The visible frame (DWMWA_EXTENDED_FRAME_BOUNDS), without the
    /// invisible resize borders.
    Rect FrameOf(HWND hwnd);

    bool IsTopLevel(HWND hwnd);
    bool IsCloaked(HWND hwnd);

    /// A window the keeper places: a top-level window with a caption, or a
    /// dialog. Menus, tooltips and drop-downs - popups without a caption -
    /// open next to what was clicked and are left alone.
    bool IsPlaceable(HWND hwnd);

    /// A dialog: something that waits for an answer. In a hidden instance it
    /// is what makes the instance need attention.
    bool IsDialog(HWND hwnd);

    /// Resizable, so it can be made to fill a view.
    bool IsResizable(HWND hwnd);

    /// The taskbar, Start, the desktop: never given the foreground back.
    bool IsShell(HWND hwnd);

    /// Makes an instance's window owned by a hidden window of Multivy's (and
    /// takes WS_EX_APPWINDOW off): off the user's taskbar and Alt+Tab, left
    /// alone by window managers, and looking just as it does outside (spike
    /// R10). Unclaim undoes it: given back, or when Multivy quits. If Multivy
    /// ends without, the windows lose their owner and stay.
    void Claim(HWND hwnd);
    void Unclaim(HWND hwnd);
    bool IsClaimed(HWND hwnd);

    /// Hides a window, marking it as hidden by Multivy - a window property,
    /// so a host started again knows which hidden windows are its to show.
    void HideKept(HWND hwnd);
    /// Shows it again, without taking the foreground.
    void ShowKept(HWND hwnd);
    bool IsHiddenByMultivy(HWND hwnd);

    /// Moves a window so that its visible frame is at frame.
    void PlaceFrame(HWND hwnd, Rect const& frame);
}
