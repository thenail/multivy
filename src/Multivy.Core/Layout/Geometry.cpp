#include "pch.h"
#include "Layout/Geometry.h"

namespace Multivy::Core::Layout
{
    Borders BordersOf(Rect const& window, Rect const& frame)
    {
        return { std::max(0, frame.Left - window.Left), std::max(0, frame.Top - window.Top),
                 std::max(0, window.Right - frame.Right), std::max(0, window.Bottom - frame.Bottom) };
    }

    Rect WindowRectFor(Rect const& frame, Borders const& borders)
    {
        return { frame.Left - borders.Left, frame.Top - borders.Top, frame.Right + borders.Right,
                 frame.Bottom + borders.Bottom };
    }

    std::optional<Rect> FitInside(Rect const& frame, Rect const& area, bool resizable)
    {
        if (area.Contains(frame)) return std::nullopt;

        int width = resizable ? std::min(frame.Width(), area.Width()) : frame.Width();
        int height = resizable ? std::min(frame.Height(), area.Height()) : frame.Height();
        int left = std::clamp(frame.Left, area.Left, std::max(area.Left, area.Right - width));
        int top = std::clamp(frame.Top, area.Top, std::max(area.Top, area.Bottom - height));
        Rect fitted{ left, top, left + width, top + height };
        if (fitted == frame) return std::nullopt;
        return fitted;
    }

    Rect CenterIn(Rect const& frame, Rect const& area, bool resizable)
    {
        int width = resizable ? std::min(frame.Width(), area.Width()) : frame.Width();
        int height = resizable ? std::min(frame.Height(), area.Height()) : frame.Height();
        int left = area.Left + std::max(0, (area.Width() - width) / 2);
        int top = area.Top + std::max(0, (area.Height() - height) / 2);
        return { left, top, left + width, top + height };
    }

    Rect Follow(Rect const& frame, Rect const& oldArea, Rect const& newArea, bool resizable)
    {
        auto moved = frame.Offset(newArea.Left - oldArea.Left, newArea.Top - oldArea.Top);
        return FitInside(moved, newArea, resizable).value_or(moved);
    }

    bool Fills(Rect const& frame, Rect const& area, int tolerance)
    {
        return std::abs(frame.Left - area.Left) <= tolerance && std::abs(frame.Top - area.Top) <= tolerance &&
               std::abs(frame.Right - area.Right) <= tolerance && std::abs(frame.Bottom - area.Bottom) <= tolerance;
    }
}
