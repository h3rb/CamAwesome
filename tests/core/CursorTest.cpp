// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "camawesome/core/Cursor.hpp"
#include "camawesome/core/CursorFollow.hpp"
#include "camawesome/plugins/CursorShapes.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <stdexcept>

using namespace camawesome::core;
using Catch::Approx;

namespace {

// A 2560x1440 capture: the cursor rests at the centre, jumps right at 1 s, and clicks there at 1.5 s.
const char* const kLog = R"({"format":"camawesome-input/0","originX":0,"originY":0,"width":2560,"height":1440}
{"t":100000,"e":"move","x":1280,"y":720}
{"t":1000000,"e":"move","x":2560,"y":720}
{"t":1500000,"e":"down","x":2560,"y":720,"b":1}
{"t":1580000,"e":"up","x":2560,"y":720,"b":1}
{"t":1700000,"e":"down","x":2560,"y":720,"b":2}
)";

} // namespace

TEST_CASE("an input log gives the cursor's path in canvas units", "[core][cursor]")
{
    const CursorPath path = parseCursorPath(kLog);
    REQUIRE(path.samples.size() == 5);
    REQUIRE(path.clicks.size() == 1); // the right click is not a click ring
    CHECK(path.clicks[0].x == 1920);
    CHECK_THROWS_AS(parseCursorPath("{\"format\":\"other\"}\n"), std::invalid_argument);

    CHECK_FALSE(cursorAt(path, 50'000).visible); // before the first event
    const CursorState rest = cursorAt(path, 500'000);
    CHECK(rest.visible);
    CHECK(rest.x == Approx(960));
    CHECK(rest.y == Approx(540));
    CHECK(cursorAt(path, 1'000'000).x == Approx(1920)); // a jump, unsmoothed

    // Smoothed, the jump becomes a glide: halfway at the jump, there a while after.
    CHECK(cursorAt(path, 1'000'000, 0.4).x == Approx(1440).margin(70));
    CHECK(cursorAt(path, 900'000, 0.4).x < cursorAt(path, 1'000'000, 0.4).x);
    CHECK(cursorAt(path, 1'300'000, 0.4).x == Approx(1920));
}

TEST_CASE("a click shows a ring that grows and fades for half a second", "[core][cursor]")
{
    const CursorPath path = parseCursorPath(kLog);
    CHECK(clickRingsAt(path, 1'400'000).empty());
    const auto rings = clickRingsAt(path, 1'750'000);
    REQUIRE(rings.size() == 1);
    CHECK(rings[0].progress == Approx(0.5));
    CHECK(clickRingsAt(path, 2'000'000).empty());
}

TEST_CASE("a clip's params say how its cursor is drawn", "[core][cursor]")
{
    CHECK(CursorStyle::fromParams(Json::object()).show);
    const CursorStyle s = CursorStyle::fromParams({{"cursor", false}, {"cursorScale", 20.0}, {"cursorSmooth", 0.25}, {"clickRings", false}});
    CHECK_FALSE(s.show);
    CHECK(s.scale == 8); // clamped
    CHECK(s.smooth == 0.25);
    CHECK_FALSE(s.rings);
    CHECK_FALSE(s.highlight);
    CHECK(CursorStyle::fromParams({{"cursorHighlight", true}}).highlight);
}

TEST_CASE("the cursor is drawn as an outlined arrow over its click rings, on its recording's layer", "[core][cursor]")
{
    using namespace camawesome::plugins;
    const CursorPath path = parseCursorPath(kLog);
    std::vector<Shape> shapes;
    CursorStyle style;
    appendCursorShapes(shapes, cursorAt(path, 1'600'000), clickRingsAt(path, 1'600'000), style);
    REQUIRE(shapes.size() == 5); // a ring, then the outline and fill of the head and tail
    CHECK(shapes[0].kind == ShapeKind::Ellipse);
    CHECK(shapes[1].kind == ShapeKind::Triangle);
    CHECK(shapes[1].x == Approx(1920)); // the tip on the point
    CHECK(shapes[3].fill.r == 1);       // the fill pass is white

    // A picture-in-picture recording: the tip lands inside its tile, the arrow a third the size.
    shapes.clear();
    style.rings = false;
    appendCursorShapes(shapes, cursorAt(path, 500'000), {}, style, 100, 50, 640, 360);
    REQUIRE(shapes.size() == 4);
    CHECK(shapes[0].x == Approx(100 + 320));
    CHECK(shapes[0].y == Approx(50 + 180));
    CHECK(shapes[0].y2 - shapes[0].y == Approx(21.0 / 3));

    // A highlight is a disc drawn first, under the arrow.
    shapes.clear();
    style.highlight = true;
    appendCursorShapes(shapes, cursorAt(path, 500'000), {}, style);
    REQUIRE(shapes.size() == 5);
    CHECK(shapes[0].kind == ShapeKind::Ellipse);
    CHECK(shapes[0].fill.a < 1);
    CHECK(shapes[1].kind == ShapeKind::Triangle);

    // A spotlight is drawn before everything else: rings round the pointer, clear inside, reaching past the
    // canvas outside.
    shapes.clear();
    style.highlight = false;
    style.spotlight = true;
    appendCursorShapes(shapes, cursorAt(path, 500'000), {}, style);
    REQUIRE(shapes.size() == static_cast<std::size_t>(kSpotlightSteps) + 4);
    for (int i = 0; i < kSpotlightSteps; ++i) {
        const Shape& s = shapes[static_cast<std::size_t>(i)];
        CHECK(s.kind == ShapeKind::Ellipse);
        CHECK(s.fill.a == 0);
        CHECK(s.x + s.w / 2 == Approx(shapes[kSpotlightSteps].x)); // centred on the tip
        const float inner = s.w / 2 - s.strokeWidth / 2;
        CHECK(inner > kSpotlightRadius - kSpotlightSoftness);
        CHECK(inner < kSpotlightRadius + kSpotlightSoftness);
        CHECK(s.w / 2 + s.strokeWidth / 2 > 1920 + 1080);
    }
    CHECK(CursorStyle::fromParams({{"cursorSpotlight", true}}).spotlight);
    style.spotlight = false;
    style.highlight = true;

    // Before the first event, nothing, not even the highlight.
    shapes.clear();
    appendCursorShapes(shapes, cursorAt(path, 0), {}, style);
    CHECK(shapes.empty());
}

TEST_CASE("a recording that is not 16:9 has its cursor drawn where its picture is", "[core][cursor]")
{
    using namespace camawesome::plugins;
    // Here 4:3: pillarboxed in its layer, so the right edge of the recording is at the right edge of the
    // 1440-wide picture centred in the 1920 frame.
    CursorPath narrow = parseCursorPath(kLog);
    CHECK(narrow.aspect == Approx(16.0 / 9.0)); // as captured: 2560 x 1440
    narrow.aspect = 4.0 / 3.0;
    std::vector<Shape> shapes;
    CursorStyle style;
    style.rings = false;
    appendCursorShapes(shapes, cursorAt(narrow, 1'000'000), {}, style, 0, 0, 1920, 1080, narrow.aspect);
    REQUIRE(shapes.size() == 4);
    CHECK(shapes[0].x == Approx(240 + 1440));
    CHECK(shapes[0].y2 - shapes[0].y == Approx(21.0)); // the arrow keeps its size
}

TEST_CASE("a clip hears the clicks in the part of the recording it shows, at their place on the timeline", "[core][cursor]")
{
    CursorPath path;
    path.clicks = {{1'000'000, 0, 0}, {3'000'000, 0, 0}, {6'000'000, 0, 0}};
    // Showing 2 s to 7 s of the recording at double speed (2.5 s on the timeline), from 10 s.
    const auto at = clickTimes(path, 10'000'000, 2'000'000, 2'500'000, 2.0);
    REQUIRE(at.size() == 2);
    CHECK(at[0] == 10'500'000); // the click at 3 s, 1 s in at double speed
    CHECK(at[1] == 12'000'000); // the click at 6 s
    CHECK(clickTimes(path, 0, 0, 10'000'000).size() == 3);
    CHECK(CursorStyle::fromParams(Json{{"clickSound", true}}).clickSound);
    CHECK_FALSE(CursorStyle::fromParams(Json::object()).clickSound);
}

TEST_CASE("a following crop holds still near the middle, then glides after the cursor", "[core][cursor]")
{
    using camawesome::core::CursorFollow;
    CursorFollow f;
    f.visibleX = 0.3; // a 9:16 crop shows about a third of the 16:9 canvas across
    f.visibleY = 1;
    f.update(0.5, 0.9, 0);
    CHECK(f.x == 0.5);
    CHECK(f.y == 0.5); // nothing is cut top to bottom
    // Inside the dead zone (0.075 each side): the crop stays put.
    f.update(0.56, 0.5, 100'000'000);
    CHECK(f.x == 0.5);
    // Far to the right: it moves towards the cursor, eased, not in one jump.
    f.update(0.9, 0.5, 200'000'000);
    CHECK(f.x > 0.5);
    CHECK(f.x < 0.9 - 0.075);
    double last = f.x;
    for (int i = 3; i < 60; ++i) {
        f.update(0.9, 0.5, i * 100'000'000LL);
        CHECK(f.x >= last);
        last = f.x;
    }
    // Settled with the cursor at the dead zone's edge.
    CHECK(std::abs(f.x - (0.9 - 0.075)) < 0.01);
    // It never shows past the canvas's edge, however far the cursor goes.
    for (int i = 60; i < 120; ++i) f.update(1.0, 0.5, i * 100'000'000LL);
    CHECK(f.x <= 1 - 0.15 + 1e-9);
    // The first reading puts the crop on the cursor at once, clamped to the canvas.
    CursorFollow g;
    g.visibleX = 0.3;
    g.update(0.02, 0.5, 5'000'000'000LL);
    CHECK(g.x == 0.15);
}
