#pragma once

#include <optional>

/// The window keeper's arithmetic (DESIGN.md section 9), kept apart from
/// Windows so it can be tested.
///
/// Two rectangles describe a window on Windows 10 and 11: its window
/// rectangle (GetWindowRect), which includes invisible resize borders a few
/// pixels wide on the left, right and bottom, and its visible frame
/// (DWMWA_EXTENDED_FRAME_BOUNDS). Placement is decided on the frame - what
/// the user sees - and carried out on the window rectangle.
namespace Multivy::Core::Layout
{
    struct Rect
    {
        int Left{}, Top{}, Right{}, Bottom{};

        int Width() const { return Right - Left; }
        int Height() const { return Bottom - Top; }
        bool Empty() const { return Width() <= 0 || Height() <= 0; }
        bool Contains(Rect const& other) const
        {
            return other.Left >= Left && other.Top >= Top && other.Right <= Right && other.Bottom <= Bottom;
        }
        Rect Offset(int dx, int dy) const { return { Left + dx, Top + dy, Right + dx, Bottom + dy }; }
        bool operator==(Rect const&) const = default;
    };

    /// How far the window rectangle reaches past the visible frame on each
    /// side (zero or more).
    struct Borders
    {
        int Left{}, Top{}, Right{}, Bottom{};
        bool operator==(Borders const&) const = default;
    };

    Borders BordersOf(Rect const& window, Rect const& frame);

    /// The window rectangle that puts the visible frame at frame.
    Rect WindowRectFor(Rect const& frame, Borders const& borders);

    /// Where a frame must go to lie inside area: moved in by the least
    /// distance, and shrunk to the area if it is bigger. Nothing when it is
    /// inside already (or, not resizable, where it can be). A window that
    /// can't be resized keeps its size - shrunk, its content would be cut
    /// off - with its top-left corner in the area.
    std::optional<Rect> FitInside(Rect const& frame, Rect const& area, bool resizable = true);

    /// A new window's frame, centred in area at its own size, or at the
    /// area's where that is smaller (not resizable: at its corner).
    Rect CenterIn(Rect const& frame, Rect const& area, bool resizable = true);

    /// A window that keeps its place in its view while the view moves or is
    /// resized: carried by the view's move, then fitted inside the new area.
    Rect Follow(Rect const& frame, Rect const& oldArea, Rect const& newArea, bool resizable = true);

    /// Whether a frame is close enough to the area to count as filling it,
    /// for a maximized window (Windows may leave a pixel or two either way).
    bool Fills(Rect const& frame, Rect const& area, int tolerance = 2);
}
