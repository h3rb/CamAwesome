// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "camawesome/core/AutoZoom.hpp"
#include "camawesome/core/Keys.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <stdexcept>

using namespace camawesome::core;
using Catch::Approx;

TEST_CASE("an input log's left clicks come out in canvas units", "[core][autozoom]")
{
    const std::string log = R"({"format":"camawesome-input/0","originX":100,"originY":50,"width":2560,"height":1440}
{"t":1000,"e":"move","x":200,"y":100}
{"t":2000000,"e":"down","x":1380,"y":770,"b":1}
{"t":2100000,"e":"up","x":1380,"y":770,"b":1}
{"t":3000000,"e":"down","x":500,"y":500,"b":2}
not json
{"t":4000000,"e":"down","x":5000,"y":-10,"b":1}
)";
    const auto clicks = parseClicks(log);
    REQUIRE(clicks.size() == 2); // the right click, the move and the junk line are skipped
    CHECK(clicks[0].t == 2'000'000);
    CHECK(clicks[0].x == Approx(960));
    CHECK(clicks[0].y == Approx(540));
    CHECK(clicks[1].x == 1920); // outside the area: on its edge
    CHECK(clicks[1].y == 0);
    CHECK_THROWS_AS(parseClicks("{\"format\":\"other\"}\n"), std::invalid_argument);
}

TEST_CASE("clicks close in time and place share a zoom; zooms never overlap", "[core][autozoom]")
{
    const std::vector<Click> clicks = {
        {2'000'000, 400, 300},  // a group of three near each other
        {3'000'000, 500, 320},
        {4'500'000, 450, 380},
        {6'000'000, 1600, 900}, // soon after, but far away: its own zoom, starting when the first ends
        {20'000'000, 960, 540}, // much later: its own zoom
    };
    const auto zooms = planZooms(clicks);
    REQUIRE(zooms.size() == 3);
    CHECK(zooms[0].start == 1'300'000);
    CHECK(zooms[0].end == 6'000'000);
    CHECK(zooms[0].x == Approx(450));
    CHECK(zooms[0].y == Approx(340));
    CHECK(zooms[1].start == zooms[0].end);
    CHECK(zooms[1].end == 7'500'000);
    CHECK(zooms[1].x == 1600);
    CHECK(zooms[2].start == 19'300'000);

    // A zoom squeezed shorter than its eases is dropped.
    const auto squeezed = planZooms({{2'000'000, 100, 100}, {2'600'000, 1800, 1000}});
    CHECK(squeezed.size() == 1);
}

TEST_CASE("an input log's keyboard shortcuts read as labels, and typing never does", "[core][keys]")
{
    using namespace camawesome::core;
    const std::string log = R"({"format":"camawesome-input/0","originX":0,"originY":0,"width":1920,"height":1080}
{"t":3000000,"e":"key","x":5,"y":5,"k":83,"m":5}
{"t":1000000,"e":"key","x":5,"y":5,"k":27,"m":0}
{"t":2000000,"e":"key","x":5,"y":5,"k":65,"m":0}
{"t":2500000,"e":"key","x":5,"y":5,"k":65,"m":4}
{"t":4000000,"e":"key","x":5,"y":5,"k":37,"m":8}
{"t":4500000,"e":"down","x":5,"y":5,"b":1}
{"t":5000000,"e":"key","x":5,"y":5,"k":255,"m":1}
)";
    const auto keys = parseKeyPresses(log);
    REQUIRE(keys.size() == 3); // "a" and Shift+A are typing; 255 has no name
    CHECK(keys[0].t == 1'000'000);
    CHECK(keys[0].label == "Esc");
    CHECK(keys[1].label == "Ctrl + Shift + S");
    CHECK(keys[2].label == "Win + \xE2\x86\x90");
    CHECK(keyLabel(0x70 + 4, 0) == "F5");
    CHECK(keyLabel(0x5A, kKeyAlt) == "Alt + Z");
    CHECK(keyLabel(0x5A, kKeyShift).empty());
    CHECK_THROWS(parseKeyPresses("{\"format\":\"other\"}\n"));
    // The cursor and clicks still read past the key lines.
    CHECK(parseClicks(log).size() == 1);
}

TEST_CASE("game controller presses read as button names, joined into combos", "[core][keys]")
{
    using namespace camawesome::core;
    const std::string onePad = R"({"format":"camawesome-input/0","originX":0,"originY":0,"width":1920,"height":1080}
{"t":1000000,"e":"pad","x":5,"y":5,"k":4096,"p":1}
{"t":1100000,"e":"pad","x":5,"y":5,"k":8192,"p":1}
{"t":1300000,"e":"pad","x":5,"y":5,"k":65536,"p":1}
{"t":3000000,"e":"key","x":5,"y":5,"k":27,"m":0}
{"t":4000000,"e":"pad","x":5,"y":5,"k":1,"p":1}
{"t":5000000,"e":"pad","x":5,"y":5,"k":1024,"p":1}
)";
    const auto presses = parseKeyPresses(onePad);
    REQUIRE(presses.size() == 3); // 1024 is not a button; A, B and LT come less than 250 ms apart
    CHECK(presses[0].t == 1'000'000);
    CHECK(presses[0].label == "A B LT");
    CHECK(presses[1].label == "Esc");
    CHECK(presses[2].label == "D-pad \xE2\x86\x91");
    CHECK(padButtonName(0x0020) == "View");
    CHECK(padButtonName(0x20000) == "RT");

    // Two controllers: each is named, and their presses never join.
    const std::string twoPads = R"({"format":"camawesome-input/0","originX":0,"originY":0,"width":1920,"height":1080}
{"t":1000000,"e":"pad","x":5,"y":5,"k":4096,"p":1}
{"t":1050000,"e":"pad","x":5,"y":5,"k":16384,"p":2}
)";
    const auto two = parseKeyPresses(twoPads);
    REQUIRE(two.size() == 2);
    CHECK(two[0].label == "P1 A");
    CHECK(two[1].label == "P2 X");

    // Mashing one button: the combo keeps at most five names.
    std::string mash = R"({"format":"camawesome-input/0","originX":0,"originY":0,"width":1920,"height":1080})";
    for (int i = 0; i < 8; ++i) mash += "\n{\"t\":" + std::to_string(1'000'000 + i * 100'000) + R"(,"e":"pad","x":5,"y":5,"k":8192,"p":1})";
    const auto mashed = parseKeyPresses(mash + "\n");
    REQUIRE(mashed.size() == 1);
    CHECK(mashed[0].label == "B B B B B");
    // Clicks are still read past the pad lines.
    CHECK(parseClicks(onePad).empty());
}
