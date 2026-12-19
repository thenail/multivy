#include "Test.h"
#include "Layout/Geometry.h"

using namespace Multivy::Core::Layout;

namespace Test
{
    template <>
    inline std::string Show<Rect>(Rect const& r)
    {
        return "(" + std::to_string(r.Left) + "," + std::to_string(r.Top) + "," + std::to_string(r.Right) + "," +
               std::to_string(r.Bottom) + ")";
    }
}

// A maximized window whose window rectangle reaches 11 px past its visible
// frame on the left, right and bottom (a high-DPI screen), its frame at the
// top of the work area - the frame as spike 7 saw it.
TEST(Geometry_BordersAndBack)
{
    Rect window{ -11, 0, 3851, 2099 };
    Rect frame{ 0, 0, 3840, 2088 };
    auto borders = BordersOf(window, frame);
    CHECK_EQ((Borders{ 11, 0, 11, 11 }), borders);
    CHECK_EQ(window, WindowRectFor(frame, borders));

    // Maximized into a view: the frame is the view, the borders outside it.
    Rect view{ 2064, 57, 3826, 2074 };
    CHECK_EQ((Rect{ 2053, 57, 3837, 2085 }), WindowRectFor(view, borders));
}

TEST(Geometry_FitInside_LeavesAWindowThatFits)
{
    CHECK(!FitInside({ 10, 10, 100, 100 }, { 0, 0, 200, 200 }).has_value());
}

TEST(Geometry_FitInside_MovesTheLeastDistance)
{
    // Hanging off the right: moved left until its right edge is the area's.
    CHECK_EQ((Rect{ 150, 20, 200, 70 }), *FitInside({ 180, 20, 230, 70 }, { 0, 0, 200, 200 }));
    // Above and to the left: moved down and right.
    CHECK_EQ((Rect{ 0, 0, 50, 50 }), *FitInside({ -30, -10, 20, 40 }, { 0, 0, 200, 200 }));
}

TEST(Geometry_FitInside_ShrinksABiggerWindow)
{
    // VS Code opening across both halves of the screen (spike 8).
    Rect area{ 0, 0, 1920, 2088 };
    CHECK_EQ((Rect{ 0, 12, 1920, 2076 }), *FitInside({ 12, 12, 2052, 2076 }, area));
    CHECK_EQ(area, *FitInside({ -100, -100, 4000, 4000 }, area));
}

TEST(Geometry_FitInside_KeepsTheSizeOfAWindowThatCantBeResized)
{
    // SketchUp's welcome dialog, shrunk, had its content cut off: moved in
    // only, its top-left corner inside the view.
    Rect area{ 0, 0, 1000, 800 };
    CHECK_EQ((Rect{ 0, 0, 1260, 1020 }), *FitInside({ 50, 40, 1310, 1060 }, area, false));
    CHECK(!FitInside({ 0, 0, 1260, 1020 }, area, false).has_value());
    CHECK_EQ((Rect{ 100, 300, 600, 800 }), *FitInside({ 100, 400, 600, 900 }, area, false));
    CHECK_EQ((Rect{ 0, 0, 1260, 1020 }), CenterIn({ 500, 500, 1760, 1520 }, area, false));
}

TEST(Geometry_CenterIn)
{
    // A dialog centred on the screen, moved to the middle of the left half.
    CHECK_EQ((Rect{ 717, 918, 1203, 1169 }), CenterIn({ 1688, 960, 2174, 1211 }, { 0, 0, 1920, 2088 }));
    // Bigger than the area: the area.
    CHECK_EQ((Rect{ 0, 0, 100, 100 }), CenterIn({ 0, 0, 500, 500 }, { 0, 0, 100, 100 }));
}

TEST(Geometry_Follow_CarriesWindowsWithTheView)
{
    Rect oldArea{ 100, 100, 900, 700 };
    Rect newArea{ 400, 250, 1200, 850 };
    CHECK_EQ((Rect{ 420, 270, 820, 570 }), Follow({ 120, 120, 520, 420 }, oldArea, newArea));
}

TEST(Geometry_Follow_FitsWhenTheViewShrinks)
{
    Rect oldArea{ 0, 0, 1000, 800 };
    Rect newArea{ 0, 0, 600, 800 };
    // Its right part would be outside: moved left, then shrunk to the width.
    CHECK_EQ((Rect{ 0, 100, 600, 500 }), Follow({ 300, 100, 1000, 500 }, oldArea, newArea));
}

TEST(Geometry_Fills)
{
    Rect area{ 2064, 57, 3826, 2074 };
    CHECK(Fills({ 2064, 57, 3826, 2074 }, area));
    CHECK(Fills({ 2063, 58, 3826, 2075 }, area));
    // Spike 7's first pass, 11 px short at the top.
    CHECK(!Fills({ 2064, 46, 3826, 2074 }, area));
}
