// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "camawesome/core/Captions.hpp"
#include "camawesome/plugins/CaptionShapes.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <stdexcept>
#include <string>

using namespace camawesome::core;

namespace {

std::string failure(CommandBus& bus, const std::string& name, const Json& params)
{
    try {
        bus.execute(name, params);
    } catch (const CommandError& e) {
        return e.what();
    }
    return "ok";
}

} // namespace

TEST_CASE("SubRip text reads and writes", "[core][captions]")
{
    const std::string srt = "\xEF\xBB\xBF" "1\r\n00:00:01,000 --> 00:00:03,500\r\nHello\r\nthere\r\n\r\n"
                            "2\n00:01:02.250 --> 00:01:04,000\nSecond\n\n\n"
                            "3\n00:00:09,000 --> 00:00:08,000\nBackwards: dropped\n";
    const auto caps = parseSrt(srt);
    REQUIRE(caps.size() == 2);
    CHECK(caps[0].start == 1'000'000);
    CHECK(caps[0].end == 3'500'000);
    CHECK(caps[0].text == "Hello\nthere");
    CHECK(caps[1].start == 62'250'000);
    CHECK(toSrt(caps) == "1\n00:00:01,000 --> 00:00:03,500\nHello\nthere\n\n2\n00:01:02,250 --> 00:01:04,000\nSecond\n\n");
    CHECK(parseSrt(toSrt(caps)).size() == 2);
    CHECK_THROWS_AS(parseSrt("just some text\n"), std::invalid_argument);
    // Positions after the end time are ignored; a bad time drops its block.
    CHECK(parseSrt("1\n00:00:10,000 --> 00:00:11,000 X1:40 X2:600\nPositioned\n\n2\n00:00:12,000 --> 00:61:00,000\nBad\n").size() == 1);
}

TEST_CASE("captions are clips on one caption track, imported and exported as SubRip", "[core][captions]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const Json c = bus.execute("caption.add", {{"start", 1.0}, {"text", "First"}});
    REQUIRE(p.tracks.size() == 1);
    CHECK(p.tracks[0].kind == "caption");
    CHECK(failure(bus, "caption.add", {{"start", 2.0}, {"text", "Overlaps"}}).find("overlap") != std::string::npos);
    bus.execute("caption.set", {{"clip", c["id"]}, {"text", "Changed"}});
    CHECK(p.tracks[0].clips[0].params["text"] == "Changed");

    // Imported: one undo step, shifted, and skipping what lands on an existing caption.
    const Json r = bus.execute("captions.import", {{"srt", "1\n00:00:00,000 --> 00:00:01,000\nA\n\n2\n00:00:05,000 --> 00:00:06,000\nB\n"},
                                                   {"offset", 1.5}});
    CHECK(r["added"] == 1);
    CHECK(r["skipped"] == 1);
    CHECK(bus.execute("captions.srt", Json::object())["srt"] ==
          "1\n00:00:01,000 --> 00:00:04,000\nChanged\n\n2\n00:00:06,500 --> 00:00:07,500\nB\n\n");
    bus.undo();
    CHECK(p.tracks[0].clips.size() == 1);
    CHECK(!failure(bus, "captions.import", {{"srt", "nothing"}}).empty());

    // Replace drops the old ones; a save and open keeps them.
    bus.execute("captions.import", {{"srt", "1\n00:00:02,000 --> 00:00:03,000\nOnly\n"}, {"replace", true}});
    REQUIRE(p.tracks[0].clips.size() == 1);
    CHECK(p.tracks[0].clips[0].params["text"] == "Only");
    const Json saved = p.toJson();
    CHECK(Project::fromJson(saved).toJson() == saved);

    // Only captions go on the caption track, and captions go nowhere else.
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 10.0}})["id"].get<std::string>();
    CHECK(failure(bus, "clip.add", {{"track", p.tracks[0].id}, {"media", m}, {"start", 5.0}}).find("only captions") != std::string::npos);
    const auto video = bus.execute("track.add", {{"name", "Screen"}})["id"].get<std::string>();
    CHECK(failure(bus, "clip.move", {{"clip", p.tracks[0].clips[0].id}, {"start", 0.0}, {"track", video}}).find("caption track") != std::string::npos);
}

TEST_CASE("a caption is drawn as wrapped, centred lines on a box", "[core][captions]")
{
    using namespace camawesome::plugins;
    const auto lines = captionLines("A short line\nand a much longer second line that will have to wrap somewhere");
    REQUIRE(lines.size() == 3);
    CHECK(lines[0] == "A short line");
    CHECK(lines[1].size() <= kCaptionWrap);
    CHECK(captionLines("one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen seventeen eighteen nineteen twenty twenty-one twenty-two twenty-three").back().ends_with("…"));

    std::vector<Shape> shapes;
    appendCaptionShapes(shapes, "Hello");
    REQUIRE(shapes.size() == 2);
    CHECK(shapes[0].kind == ShapeKind::Rect);
    CHECK(std::abs(shapes[0].x + shapes[0].w / 2 - 960) < 0.01f);
    CHECK(shapes[0].y + shapes[0].h <= 1080);
    CHECK(shapes[1].kind == ShapeKind::Text);
    CHECK(shapes[1].text == "Hello");
    shapes.clear();
    appendCaptionShapes(shapes, "  ");
    CHECK(shapes.empty());
}
