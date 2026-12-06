// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "camawesome/core/Captions.hpp"
#include "camawesome/core/Chapters.hpp"
#include "camawesome/core/Crop.hpp"
#include "camawesome/core/Look.hpp"
#include "camawesome/core/Timeline.hpp"
#include "camawesome/core/Keyframes.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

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

static bool clipJsonHasNo(const Json& project, const char* key)
{
    for (const auto& t : project["tracks"])
        for (const auto& c : t["clips"])
            if (c.contains(key)) return false;
    return true;
}

TEST_CASE("clips are placed, moved, trimmed, split and deleted through commands", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);

    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 10.0}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {{"name", "Screen"}})["id"].get<std::string>();
    const auto c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 2.0}, {"in", 1.0}})["id"].get<std::string>();
    CHECK(m == "m1");
    CHECK(t == "t2");
    CHECK(c == "c3");
    REQUIRE(p.tracks[0].clips.size() == 1);
    CHECK(p.tracks[0].clips[0].duration == 9'000'000); // the rest of the media after the in point
    CHECK(p.duration() == 11'000'000);

    bus.execute("clip.move", {{"clip", c}, {"start", 0.5}});
    CHECK(p.tracks[0].clips[0].start == 500'000);

    bus.execute("clip.trim", {{"clip", c}, {"edge", "start"}, {"to", 1.5}}); // cut the first second
    CHECK(p.tracks[0].clips[0].start == 1'500'000);
    CHECK(p.tracks[0].clips[0].in == 2'000'000);
    CHECK(p.tracks[0].clips[0].end() == 9'500'000); // the end stays put

    bus.execute("clip.trim", {{"clip", c}, {"edge", "end"}, {"to", 5.0}});
    CHECK(p.tracks[0].clips[0].duration == 3'500'000);

    const Json halves = bus.execute("clip.split", {{"clip", c}, {"at", 3.0}});
    CHECK(halves == Json{{"left", "c3"}, {"right", "c4"}});
    REQUIRE(p.tracks[0].clips.size() == 2);
    CHECK(p.tracks[0].clips[1].start == 3'000'000);
    CHECK(p.tracks[0].clips[1].in == 3'500'000); // continues where the left half stops
    CHECK(p.tracks[0].clips[1].end() == 5'000'000);

    bus.execute("clip.delete", {{"clip", "c3"}});
    CHECK(p.tracks[0].clips.size() == 1);

    // Undo walks back through every step, to an empty project; redo replays them with the same ids.
    const Json finalState = p.toJson();
    int steps = 0;
    while (bus.canUndo()) {
        bus.undo();
        ++steps;
    }
    CHECK(steps == 8);
    CHECK(p.media.empty());
    CHECK(p.tracks.empty());
    while (bus.canRedo()) bus.redo();
    CHECK(p.toJson() == finalState);
}

TEST_CASE("the timeline refuses overlaps and edits outside the media, leaving the project as it was", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    bus.execute("media.add", {{"path", "a.mkv"}, {"duration", 4.0}});
    bus.execute("track.add", {});
    bus.execute("clip.add", {{"track", "t2"}, {"media", "m1"}, {"start", 0}});      // c3: 0 to 4 s
    bus.execute("clip.add", {{"track", "t2"}, {"media", "m1"}, {"start", 6}, {"duration", 2}}); // c4: 6 to 8 s
    const Json before = p.toJson();

    CHECK(failure(bus, "clip.add", {{"track", "t2"}, {"media", "m1"}, {"start", 3}}).rfind("clip.add: clip would overlap c3", 0) == 0);
    CHECK(failure(bus, "clip.move", {{"clip", "c4"}, {"start", 3.5}}).rfind("clip.move: clip would overlap c3", 0) == 0);
    CHECK(failure(bus, "clip.trim", {{"clip", "c3"}, {"edge", "end"}, {"to", 5}}) == "clip.trim: the media ends at 4.000000 s");
    CHECK(failure(bus, "clip.trim", {{"clip", "c3"}, {"edge", "start"}, {"to", 4}}) == "clip.trim: trim would leave less than 1 ms");
    CHECK(failure(bus, "clip.split", {{"clip", "c3"}, {"at", 5}}) == "clip.split: split point must be inside the clip");
    CHECK(failure(bus, "clip.add", {{"track", "t9"}, {"media", "m1"}, {"start", 9}}) == "clip.add: no track t9");
    CHECK(failure(bus, "clip.add", {{"track", "t2"}, {"media", "m1"}, {"start", 9}, {"in", 5}}) ==
          "clip.add: in point is past the end of m1");
    CHECK(failure(bus, "track.add", {{"kind", "subtitle"}}) == "params.kind: must be one of [\"video\",\"audio\",\"overlay\",\"zoom\",\"caption\"]");
    CHECK(p.toJson() == before);
    CHECK(bus.undoLabel() == "Add clip");

    // Moving to another track is fine where there is room.
    bus.execute("track.add", {{"kind", "audio"}});
    bus.execute("clip.move", {{"clip", "c4"}, {"start", 1}, {"track", "t5"}});
    CHECK(p.tracks[1].clips.size() == 1);
    CHECK(p.tracks[0].clips.size() == 1);
}

TEST_CASE("a project round-trips through JSON and bad documents are refused", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    bus.execute("media.add", {{"path", "C:/Videos/take 1.mkv"}, {"duration", 12.5}, {"audio", true}});
    bus.execute("track.add", {{"name", "Screen"}});
    bus.execute("clip.add", {{"track", "t2"}, {"media", "m1"}, {"start", 1.25}, {"in", 0.5}, {"duration", 3}});

    const Json saved = bus.execute("project.get");
    CHECK(saved["duration"] == 4.25);
    const Project loaded = Project::fromJson(p.toJson());
    CHECK(loaded.toJson() == p.toJson());
    CHECK(loaded.nextId == 4);

    Json bad = p.toJson();
    bad["tracks"][0]["clips"][0]["media"] = "m9";
    CHECK_THROWS_AS(Project::fromJson(bad), std::invalid_argument);
    Json overlapping = p.toJson();
    overlapping["tracks"][0]["clips"].push_back(overlapping["tracks"][0]["clips"][0]);
    overlapping["tracks"][0]["clips"][1]["id"] = "c9";
    CHECK_THROWS_AS(Project::fromJson(overlapping), std::invalid_argument);
    CHECK_THROWS_AS(Project::fromJson(Json{{"format", "something-else"}}), std::invalid_argument);
    CHECK_THROWS_AS(Project::fromJson(Json::object()), std::invalid_argument);
}

TEST_CASE("keyframes move a clip's picture, stay on their frames through a split and are undoable", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 20.0}, {"video", true}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    const std::string c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 2.0}, {"in", 1.0}, {"duration", 10.0}})["id"].get<std::string>();

    bus.execute("clip.set-keyframe", {{"clip", c}, {"at", 3.0}});                                      // as it is: x 0, scale 1
    bus.execute("clip.set-keyframe", {{"clip", c}, {"at", 7.0}, {"x", 400.0}, {"scale", 0.5}});
    auto keys = keyframesOf(p.tracks[0].clips[0]);
    REQUIRE(keys.size() == 2);
    CHECK(keys[0].at == 2'000'000); // timed in the file: 1 s in + 1 s into the clip
    CHECK(keys[1].at == 6'000'000);
    // Halfway, eased: halfway there.
    const Motion mid = motionAt(keys, 4'000'000);
    CHECK(mid.x == Catch::Approx(200.0));
    CHECK(mid.scale == Catch::Approx(0.75));
    CHECK(motionAt(keys, 0).x == 0.0);           // held before the first
    CHECK(motionAt(keys, 9'000'000).x == 400.0); // and after the last
    // A value not given keeps what the keyframe had; one at the same time is changed, not added.
    bus.execute("clip.set-keyframe", {{"clip", c}, {"at", 7.0}, {"opacity", 0.5}});
    keys = keyframesOf(p.tracks[0].clips[0]);
    REQUIRE(keys.size() == 2);
    CHECK(keys[1].motion.x == 400.0);
    CHECK(keys[1].motion.opacity == 0.5);
    CHECK(!failure(bus, "clip.set-keyframe", {{"clip", c}, {"at", 13.0}}).empty()); // past the clip
    CHECK(Project::fromJson(p.toJson()).toJson() == p.toJson());

    // A split keeps every keyframe on both halves, still on the frames they were set on.
    bus.execute("clip.split", {{"clip", c}, {"at", 5.0}});
    const Clip& right = p.tracks[0].clips[1];
    CHECK(motionAt(keyframesOf(right), right.in).x == Catch::Approx(mid.x));

    CHECK(!failure(bus, "clip.delete-keyframe", {{"clip", c}, {"at", 4.0}}).empty()); // none there
    bus.execute("clip.delete-keyframe", {{"clip", c}, {"at", 3.0}});
    CHECK(keyframesOf(p.tracks[0].clips[0]).size() == 1);
    bus.undo();
    bus.undo();
    bus.undo();
    bus.undo();
    CHECK(keyframesOf(p.tracks[0].clips[0]).size() == 1);
    bus.undo();
    CHECK(keyframesOf(p.tracks[0].clips[0]).empty());
}

TEST_CASE("a motion preset spans the whole clip and replaces its keyframes", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 20.0}, {"video", true}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    const std::string c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 2.0}, {"in", 1.0}, {"duration", 10.0}})["id"].get<std::string>();
    bus.execute("clip.set-keyframe", {{"clip", c}, {"at", 5.0}, {"rotation", 30.0}});

    bus.execute("clip.motion-preset", {{"clip", c}, {"preset", "zoom-in"}});
    auto keys = keyframesOf(p.tracks[0].clips[0]);
    REQUIRE(keys.size() == 2);
    CHECK(keys[0].at == 1'000'000); // the clip's first frame in the file
    CHECK(keys[1].at == 11'000'000); // and its last
    CHECK(keys[0].motion == Motion{});
    CHECK(keys[1].motion.scale == Catch::Approx(1.15));
    CHECK(keys[1].motion.rotation == 0.0); // the old keyframe is gone

    // A pan keeps the enlarged picture's edges outside the frame the whole way.
    bus.execute("clip.motion-preset", {{"clip", c}, {"preset", "pan-left"}, {"amount", 0.2}});
    keys = keyframesOf(p.tracks[0].clips[0]);
    REQUIRE(keys.size() == 2);
    CHECK(keys[0].motion.scale == Catch::Approx(1.2));
    CHECK(keys[0].motion.x == Catch::Approx(192.0));
    CHECK(keys[1].motion.x == Catch::Approx(-192.0));

    CHECK(!failure(bus, "clip.motion-preset", {{"clip", c}, {"preset", "spin"}}).empty());
    bus.undo();
    CHECK(keyframesOf(p.tracks[0].clips[0])[1].motion.scale == Catch::Approx(1.15));
}

TEST_CASE("the markers in an exported part become its chapters", "[core][timeline]")
{
    const std::vector<Marker> markers = {{"k1", 5'000'000, "Setup"}, {"k2", 20'000'000, ""}, {"k3", 40'000'000, "Wrap-up"}};
    // The whole timeline: an intro before the first marker, each to the next, the last to the end.
    auto c = chaptersFor(markers, 0, 60'000'000);
    REQUIRE(c.size() == 4);
    CHECK(c[0].title == "Intro");
    CHECK(c[0].end == 5'000'000);
    CHECK(c[1].title == "Setup");
    CHECK(c[1].start == 5'000'000);
    CHECK(c[1].end == 20'000'000);
    CHECK(c[2].title == "Chapter 2");
    CHECK(c[3].end == 60'000'000);
    // A part: times from its start, markers outside it left out, and the first chapter starting at 0.
    c = chaptersFor(markers, 19'500'000, 45'000'000);
    REQUIRE(c.size() == 2);
    CHECK(c[0].start == 0);
    CHECK(c[0].title == "Chapter 2");
    CHECK(c[1].start == 20'500'000);
    CHECK(c[1].end == 25'500'000);
    // Two markers at one moment: one chapter, named by the later.
    c = chaptersFor({{"a", 0, "One"}, {"b", 0, "Two"}, {"c", 3'000'000, "Three"}}, 0, 9'000'000);
    REQUIRE(c.size() == 2);
    CHECK(c[0].title == "Two");
    CHECK(c[0].end == 3'000'000);
    CHECK(chaptersFor({}, 0, 9'000'000).empty());
    CHECK(chaptersFor(markers, 50'000'000, 60'000'000).empty());
}

TEST_CASE("a crop cuts the picture's edges away and leaves the rest in place", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 20.0}, {"video", true}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    const std::string c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 0.0}, {"duration", 10.0}})["id"].get<std::string>();
    CHECK(cropOf(p.tracks[0].clips[0].params).none());

    bus.execute("clip.set-crop", {{"clip", c}, {"left", 0.25}, {"bottom", 0.1}});
    CHECK(bus.undoLabel() == "Crop clip");
    Crop crop = cropOf(p.tracks[0].clips[0].params);
    CHECK(crop.left == 0.25);
    CHECK(crop.bottom == 0.1);
    const auto kept = crop.kept();
    CHECK(kept[0] == 0.25);
    CHECK(kept[2] == Catch::Approx(0.75));
    CHECK(kept[3] == Catch::Approx(0.9));

    // Only the edges given change; a split keeps the crop on both halves; saving keeps it.
    bus.execute("clip.set-crop", {{"clip", c}, {"right", 0.25}});
    CHECK(cropOf(p.tracks[0].clips[0].params).left == 0.25);
    CHECK(cropOf(p.tracks[0].clips[0].params).right == 0.25);
    bus.execute("clip.split", {{"clip", c}, {"at", 4.0}});
    CHECK(cropOf(p.tracks[0].clips[1].params).right == 0.25);
    const Json saved = p.toJson();
    CHECK(Project::fromJson(saved).toJson() == saved);
    bus.undo();

    // Too little left is refused; all edges back to 0 removes it.
    CHECK(!failure(bus, "clip.set-crop", {{"clip", c}, {"left", 0.6}, {"right", 0.38}}).empty());
    bus.execute("clip.set-crop", {{"clip", c}, {"left", 0.0}, {"right", 0.0}, {"bottom", 0.0}});
    CHECK_FALSE(p.tracks[0].clips[0].params.contains("crop"));
    bus.undo();
    CHECK(cropOf(p.tracks[0].clips[0].params).right == 0.25);

    // Params that are not a usable crop read as none.
    CHECK(cropOf(Json{{"crop", {0.5, 0.0, 0.5, 0.0}}}).none());
    CHECK(cropOf(Json{{"crop", "all"}}).none());
}

TEST_CASE("a clip's picture can be mirrored or turned upside down, apart from its crop", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "webcam.mkv"}, {"duration", 20.0}, {"video", true}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    const std::string c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 0.0}, {"duration", 10.0}})["id"].get<std::string>();
    bus.execute("clip.set-flip", {{"clip", c}, {"horizontal", true}});
    CHECK(bus.undoLabel() == "Flip clip");
    CHECK(p.tracks[0].clips[0].params["flip"] == "h");
    // A crop keeps the flip, and the flip the crop.
    bus.execute("clip.set-crop", {{"clip", c}, {"left", 0.25}});
    bus.execute("clip.set-flip", {{"clip", c}, {"vertical", true}});
    const Crop read = cropOf(Project::fromJson(p.toJson()).tracks[0].clips[0].params);
    CHECK(read.flipH);
    CHECK(read.flipV);
    CHECK(read.left == Catch::Approx(0.25));
    bus.execute("clip.set-flip", {{"clip", c}, {"horizontal", false}, {"vertical", false}});
    CHECK_FALSE(p.tracks[0].clips[0].params.contains("flip"));
    CHECK(cropOf(p.tracks[0].clips[0].params).left == Catch::Approx(0.25));
    // Malformed in a hand-edited file: no flip.
    CHECK_FALSE(cropOf(Json{{"flip", 3}}).flipH);
}

TEST_CASE("a clip's shape: as it is, rounded, or a circle", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "webcam.mkv"}, {"duration", 20.0}, {"video", true}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    const std::string c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 0.0}, {"duration", 10.0}})["id"].get<std::string>();
    CHECK(shapeOf(p.tracks[0].clips[0].params) == "rect");
    bus.execute("clip.set-shape", {{"clip", c}, {"shape", "circle"}});
    CHECK(bus.undoLabel() == "Change clip shape");
    CHECK(shapeOf(p.tracks[0].clips[0].params) == "circle");
    CHECK(Project::fromJson(p.toJson()).tracks[0].clips[0].params["shape"] == "circle");
    bus.execute("clip.set-shape", {{"clip", c}, {"shape", "rect"}});
    CHECK_FALSE(p.tracks[0].clips[0].params.contains("shape")); // the default is not saved
    bus.undo();
    CHECK(shapeOf(p.tracks[0].clips[0].params) == "circle");
    CHECK(!failure(bus, "clip.set-shape", {{"clip", c}, {"shape", "star"}}).empty());
    CHECK(shapeOf(Json{{"shape", "star"}}) == "rect");
}

TEST_CASE("a clip's border follows its shape and is saved in its params", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "webcam.mkv"}, {"duration", 20.0}, {"video", true}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    const std::string c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 0.0}, {"duration", 10.0}})["id"].get<std::string>();
    CHECK(borderOf(p.tracks[0].clips[0].params).none());
    bus.execute("clip.set-border", {{"clip", c}, {"width", 0.03}, {"color", "#3B82F6"}});
    CHECK(bus.undoLabel() == "Change clip border");
    const Border b = borderOf(Project::fromJson(p.toJson()).tracks[0].clips[0].params);
    CHECK(b.width == Catch::Approx(0.03));
    CHECK(b.rgb[0] == Catch::Approx(0x3b / 255.0));
    CHECK(b.rgb[2] == Catch::Approx(0xf6 / 255.0));
    bus.execute("clip.set-border", {{"clip", c}, {"width", 0.0}});
    CHECK_FALSE(p.tracks[0].clips[0].params.contains("border"));
    bus.undo();
    CHECK_FALSE(borderOf(p.tracks[0].clips[0].params).none());
    CHECK(!failure(bus, "clip.set-border", {{"clip", c}, {"width", 0.5}}).empty());
    CHECK(!failure(bus, "clip.set-border", {{"clip", c}, {"width", 0.02}, {"color", "white"}}).empty());
    CHECK(borderOf(Json{{"border", {{"width", 0.02}, {"color", "#zzzzzz"}}}}).none());
    CHECK(borderOf(Json{{"border", {{"width", 9.0}}}}).width == Catch::Approx(kMaxBorder));
}

TEST_CASE("a clip's colour key takes a backdrop out, and is saved in its params", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "webcam.mkv"}, {"duration", 20.0}, {"video", true}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    const std::string c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 0.0}, {"duration", 10.0}})["id"].get<std::string>();
    CHECK(keyOf(p.tracks[0].clips[0].params).none());
    bus.execute("clip.set-key", {{"clip", c}, {"color", "#00ff00"}});
    CHECK(bus.undoLabel() == "Change clip key");
    const ChromaKey k = keyOf(Project::fromJson(p.toJson()).tracks[0].clips[0].params);
    CHECK(k.tolerance == Catch::Approx(kDefaultKeyTolerance));
    CHECK(k.softness == Catch::Approx(kDefaultKeySoftness));
    // Green's chroma, as the shader measures it.
    CHECK(k.chroma()[0] == Catch::Approx(-0.3854));
    CHECK(k.chroma()[1] == Catch::Approx(-0.4542));
    // Grey has none.
    ChromaKey grey;
    grey.rgb = {0.5f, 0.5f, 0.5f};
    CHECK(grey.chroma()[0] == Catch::Approx(0.0).margin(1e-6));
    CHECK(grey.chroma()[1] == Catch::Approx(0.0).margin(1e-6));
    bus.execute("clip.set-key", {{"clip", c}, {"color", "none"}});
    CHECK_FALSE(p.tracks[0].clips[0].params.contains("key"));
    bus.undo();
    CHECK_FALSE(keyOf(p.tracks[0].clips[0].params).none());
    CHECK(!failure(bus, "clip.set-key", {{"clip", c}, {"color", "green"}}).empty());
    CHECK(!failure(bus, "clip.set-key", {{"clip", c}, {"color", "#00ff00"}, {"tolerance", 0.0}}).empty());
}

TEST_CASE("a clip's colour adjustment changes only what is given, and is saved in its params", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 20.0}, {"video", true}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    const std::string c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 0.0}, {"duration", 10.0}})["id"].get<std::string>();
    CHECK(adjustOf(p.tracks[0].clips[0].params).none());
    bus.execute("clip.set-color", {{"clip", c}, {"brightness", 0.2}, {"saturation", -1.0}});
    CHECK(bus.undoLabel() == "Adjust clip colour");
    bus.execute("clip.set-color", {{"clip", c}, {"contrast", 0.5}});
    const ColorAdjust a = adjustOf(Project::fromJson(p.toJson()).tracks[0].clips[0].params);
    CHECK(a.brightness == Catch::Approx(0.2));
    CHECK(a.contrast == Catch::Approx(0.5));
    CHECK(a.saturation == Catch::Approx(-1.0));
    bus.execute("clip.set-color", {{"clip", c}, {"brightness", 0.0}, {"contrast", 0.0}, {"saturation", 0.0}});
    CHECK_FALSE(p.tracks[0].clips[0].params.contains("adjust"));
    bus.undo();
    CHECK(adjustOf(p.tracks[0].clips[0].params).contrast == Catch::Approx(0.5));
    CHECK(!failure(bus, "clip.set-color", {{"clip", c}, {"brightness", 1.5}}).empty());
    // Out of range in a hand-edited file: held to -1..1.
    CHECK(adjustOf(Json{{"adjust", {{"saturation", -4.0}}}}).saturation == Catch::Approx(-1.0));
}

TEST_CASE("a keyframe's ease says how the picture goes to the next one", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 20.0}, {"video", true}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    const std::string c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 0.0}, {"duration", 10.0}})["id"].get<std::string>();
    bus.execute("clip.set-keyframe", {{"clip", c}, {"at", 0.0}, {"x", 0.0}});
    bus.execute("clip.set-keyframe", {{"clip", c}, {"at", 4.0}, {"x", 400.0}});

    // A quarter of the way: smooth is behind an even pace, linear is on it, hold has not moved.
    CHECK(motionAt(keyframesOf(p.tracks[0].clips[0]), 1'000'000).x == Catch::Approx(400 * 0.15625));
    bus.execute("clip.set-keyframe", {{"clip", c}, {"at", 0.0}, {"ease", "linear"}});
    auto keys = keyframesOf(p.tracks[0].clips[0]);
    CHECK(keys[0].ease == Ease::Linear);
    CHECK(keys[0].motion.x == 0.0); // the rest of the keyframe stays
    CHECK(motionAt(keys, 1'000'000).x == Catch::Approx(100.0));
    bus.execute("clip.set-keyframe", {{"clip", c}, {"at", 0.0}, {"ease", "hold"}});
    keys = keyframesOf(p.tracks[0].clips[0]);
    CHECK(motionAt(keys, 3'999'000).x == 0.0);
    CHECK(motionAt(keys, 4'000'000).x == 400.0);

    // Saved only when it is not the default, and read back.
    CHECK(p.tracks[0].clips[0].params["keyframes"][0]["ease"] == "hold");
    CHECK(!p.tracks[0].clips[0].params["keyframes"][1].contains("ease"));
    CHECK(Project::fromJson(p.toJson()).toJson() == p.toJson());
    CHECK(!failure(bus, "clip.set-keyframe", {{"clip", c}, {"at", 0.0}, {"ease", "bounce"}}).empty());
}

TEST_CASE("project.set-look changes only what it is given and is saved with the project", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    bus.execute("project.set-look", {{"padding", 0.06}, {"radius", 22.0}, {"shadow", true}, {"background", "ocean"}});
    bus.execute("project.set-look", {{"radius", 10.0}});
    const Look look = lookOf(p.look);
    CHECK(look.padding == 0.06);
    CHECK(look.radius == 10.0);
    CHECK(look.shadow);
    CHECK(look.active());
    CHECK(backgroundColors(look.background)[0] == "#0ea5e9");
    const auto r = look.inner();
    CHECK(r[2] / r[3] == Catch::Approx(16.0 / 9.0));
    CHECK(r[0] == Catch::Approx(1920 * 0.06));

    CHECK(Project::fromJson(p.toJson()).look == p.look);
    CHECK_FALSE(Project().toJson().contains("look")); // nothing saved until a look is set
    bus.execute("project.set-look", {{"background", "#112233"}});
    CHECK(backgroundColors(lookOf(p.look).background)[1] == "#112233");
    CHECK(failure(bus, "project.set-look", {{"background", "plaid"}}).find("no background") != std::string::npos);
    CHECK(failure(bus, "project.set-look", {{"padding", 0.5}}) != "");
    bus.execute("project.set-look", {{"captionPosition", "top"}, {"captionColor", "#FFD60A"}});
    CHECK(lookOf(p.look).captions.top);
    CHECK(lookOf(p.look).padding == 0.06); // the rest of the look stays
    CHECK(failure(bus, "project.set-look", {{"captionColor", "yellow"}}).find("#rrggbb") != std::string::npos);
    CHECK(failure(bus, "project.set-look", {{"captionPosition", "middle"}}) != "");
}

TEST_CASE("a word cut from a transcript caption takes its time out and closes the caption up", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "talk.mkv"}, {"duration", 10.0}, {"audio", true}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 0.0}});
    const Json words = Json::array({Json{{"start", 1.0}, {"end", 1.5}, {"text", "So"}}, Json{{"start", 1.5}, {"end", 2.0}, {"text", "um,"}},
                                     Json{{"start", 2.0}, {"end", 3.0}, {"text", "welcome."}}});
    const Json r = bus.execute("captions.import", {{"captions", Json::array({Json{{"start", 1.0}, {"end", 3.0}, {"text", "So um, welcome."}, {"words", words}}})}});
    CHECK(r["added"] == 1);
    const Clip* caption = &p.tracks.back().clips.at(0);
    REQUIRE(captionWords(*caption).size() == 3);
    CHECK(captionWords(*caption)[2].start == 2'000'000);
    CHECK(caption->params["text"] == "So um, welcome.");

    // Saved and opened again, the words are still there.
    CHECK(captionWords(Project::fromJson(p.toJson()).tracks.back().clips.at(0)).size() == 3);

    // Cut "um,": half a second leaves the video and the caption, which reads on without it.
    bus.execute("timeline.cut", {{"from", 1.5}, {"to", 2.0}});
    REQUIRE(p.tracks.back().clips.size() == 1);
    caption = &p.tracks.back().clips.at(0);
    CHECK(caption->start == 1'000'000);
    CHECK(caption->duration == 1'500'000);
    CHECK(caption->params["text"] == "So welcome.");
    const auto left = captionWords(*caption);
    REQUIRE(left.size() == 2);
    CHECK(left[1].start == 1'500'000);
    CHECK(left[1].end == 2'500'000);
    CHECK(p.tracks[0].clips.size() == 2); // the video, cut around the word
    CHECK(p.tracks[0].clips[1].start == 1'500'000);

    // A split shares the words out; typing new text drops them (they no longer match).
    const std::string id = caption->id;
    bus.execute("clip.split", {{"clip", id}, {"at", 1.5}});
    CHECK(p.tracks.back().clips[0].params["text"] == "So");
    CHECK(p.tracks.back().clips[1].params["text"] == "welcome.");
    bus.execute("caption.set", {{"clip", id}, {"text", "Hello"}});
    CHECK(captionWords(p.tracks.back().clips[0]).empty());

    bus.undo();
    bus.undo();
    bus.undo();
    CHECK(p.tracks.back().clips.at(0).params["text"] == "So um, welcome.");
    CHECK(!failure(bus, "captions.import", {{"srt", "x"}, {"captions", Json::array()}}).empty()); // one or the other
}

TEST_CASE("callouts are plugin clips on an overlay track, edited like any clip", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 10.0}})["id"].get<std::string>();
    const auto video = bus.execute("track.add", {{"name", "Screen"}})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", video}, {"media", m}, {"start", 0.0}});

    // The first callout makes an overlay track on top; the next one joins it.
    const Json a = bus.execute("callout.add", {{"start", 1.0}, {"text", "Click Save"}, {"x", 300.0}});
    const std::string c = a["id"].get<std::string>();
    REQUIRE(p.tracks.size() == 2);
    CHECK(p.tracks[1].kind == "overlay");
    CHECK(a["track"] == p.tracks[1].id);
    CHECK(a["plugin"] == "callout");
    CHECK(p.tracks[1].clips[0].duration == 3'000'000); // default length
    bus.execute("callout.add", {{"start", 5.0}, {"duration", 1.0}});
    CHECK(p.tracks.size() == 2);
    CHECK(p.tracks[1].clips[1].params["text"] == "Note");
    // One at the same time as the first stacks on a new overlay track.
    const Json stacked = bus.execute("callout.add", {{"start", 2.0}});
    REQUIRE(p.tracks.size() == 3);
    CHECK(stacked["track"] == p.tracks[2].id);
    bus.execute("clip.delete", {{"clip", stacked["id"]}});

    // Params merge; the rest stay.
    bus.execute("callout.set", {{"clip", c}, {"text", "Click Save as"}, {"y", 90.0}});
    CHECK(p.tracks[1].clips[0].params["text"] == "Click Save as");
    CHECK(p.tracks[1].clips[0].params["x"] == 300.0);
    CHECK(p.tracks[1].clips[0].params["y"] == 90.0);

    // Trims have no media to run out of. An earlier start starts the animation there.
    bus.execute("clip.trim", {{"clip", c}, {"edge", "end"}, {"to", 4.5}});
    bus.execute("clip.trim", {{"clip", c}, {"edge", "start"}, {"to", 0.5}});
    CHECK(p.tracks[1].clips[0].start == 500'000);
    CHECK(p.tracks[1].clips[0].duration == 4'000'000);
    CHECK(p.tracks[1].clips[0].in == 0);
    const Json halves = bus.execute("clip.split", {{"clip", c}, {"at", 2.0}});
    CHECK(p.tracks[1].clips[1].in == 1'500'000); // the second half carries on mid-animation
    CHECK(p.tracks[1].clips[1].plugin == "callout");

    // Callouts and media never share a track.
    CHECK(failure(bus, "clip.move", {{"clip", c}, {"start", 0.0}, {"track", video}}).find("overlay track") != std::string::npos);
    CHECK(failure(bus, "clip.add", {{"track", p.tracks[1].id}, {"media", m}, {"start", 8.0}}).find("only callouts") != std::string::npos);
    const std::string videoClip = p.tracks[0].clips[0].id;
    CHECK(failure(bus, "callout.set", {{"clip", videoClip}, {"text", "x"}}).find("not a callout") != std::string::npos);

    // Saved and opened again, unchanged.
    const Json saved = p.toJson();
    const Project back = Project::fromJson(saved);
    CHECK(back.toJson() == saved);
    CHECK(back.tracks[1].clips[0].params["text"] == "Click Save as");
    (void)halves;
}

TEST_CASE("a clip's volume and fades are undoable, survive splits and round-trip", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "talk.mkv"}, {"duration", 10.0}, {"audio", true}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    const std::string c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 0.0}})["id"].get<std::string>();
    CHECK(clipJsonHasNo(p.toJson(), "volume")); // defaults are not saved

    bus.execute("clip.set-audio", {{"clip", c}, {"volume", 0.5}, {"fadeIn", 1.0}});
    bus.execute("clip.set-audio", {{"clip", c}, {"fadeOut", 2.0}});
    const Clip& clip = p.tracks[0].clips[0];
    CHECK(clip.volume == 0.5);
    CHECK(clip.fadeIn == 1'000'000);
    CHECK(clip.fadeOut == 2'000'000);
    CHECK(failure(bus, "clip.set-audio", {{"clip", c}, {"fadeIn", 9.0}}).find("longer than the clip") != std::string::npos);
    CHECK(!failure(bus, "clip.set-audio", {{"clip", c}, {"volume", 5.0}}).empty());

    // Saved and opened again, unchanged.
    const Json saved = p.toJson();
    CHECK(Project::fromJson(saved).toJson() == saved);

    // A split keeps the volume on both halves, the fade in on the left one and the fade out on the right one.
    bus.execute("clip.split", {{"clip", c}, {"at", 5.0}});
    CHECK(p.tracks[0].clips[0].fadeIn == 1'000'000);
    CHECK(p.tracks[0].clips[0].fadeOut == 0);
    CHECK(p.tracks[0].clips[1].fadeIn == 0);
    CHECK(p.tracks[0].clips[1].fadeOut == 2'000'000);
    CHECK(p.tracks[0].clips[1].volume == 0.5);

    bus.undo();
    bus.undo();
    CHECK(p.tracks[0].clips[0].fadeOut == 0);
    bus.undo();
    CHECK(p.tracks[0].clips[0].volume == 1.0);
    CHECK(p.tracks[0].clips[0].fadeIn == 0);
}

TEST_CASE("a clip's noise removal is saved, kept by a split and undoable", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "talk.mkv"}, {"duration", 10.0}, {"audio", true}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    const std::string c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 0.0}})["id"].get<std::string>();
    CHECK(clipJsonHasNo(p.toJson(), "denoise"));
    CHECK(bus.execute("clip.set-audio", {{"clip", c}, {"denoise", 0.5}})["denoise"] == 0.5);
    CHECK(!failure(bus, "clip.set-audio", {{"clip", c}, {"denoise", 2.0}}).empty());
    const Json saved = p.toJson();
    CHECK(Project::fromJson(saved).tracks[0].clips[0].denoise == 0.5);
    bus.execute("clip.split", {{"clip", c}, {"at", 4.0}});
    CHECK(p.tracks[0].clips[1].denoise == 0.5);
    bus.undo();
    bus.undo();
    CHECK(p.tracks[0].clips[0].denoise == 0);

    // Ducking (music under a voice) is saved the same way, only when on.
    CHECK(clipJsonHasNo(p.toJson(), "duck"));
    CHECK(bus.execute("clip.set-audio", {{"clip", c}, {"duck", true}})["duck"] == true);
    CHECK(Project::fromJson(p.toJson()).tracks[0].clips[0].duck);
    bus.undo();
    CHECK_FALSE(p.tracks[0].clips[0].duck);
}

TEST_CASE("timeline.cut removes a stretch from every track and closes the gap", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 20.0}})["id"].get<std::string>();
    const auto video = bus.execute("track.add", {{"name", "Screen"}})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", video}, {"media", m}, {"start", 0.0}, {"duration", 10.0}});
    bus.execute("clip.add", {{"track", video}, {"media", m}, {"start", 12.0}, {"in", 2.0}, {"duration", 4.0}});
    bus.execute("caption.add", {{"start", 3.0}, {"duration", 2.0}, {"text", "um, so"}});
    bus.execute("caption.add", {{"start", 6.0}, {"duration", 2.0}, {"text", "here we go"}});

    // Cut the first caption's time: the video splits around it, the caption goes, the rest moves 2 s earlier.
    const Json r = bus.execute("timeline.cut", {{"from", 3.0}, {"to", 5.0}});
    CHECK(r["removed"] == 2.0);
    const auto& clips = p.tracks[0].clips;
    REQUIRE(clips.size() == 3);
    CHECK(clips[0].start == 0);
    CHECK(clips[0].duration == 3'000'000);
    CHECK(clips[1].start == 3'000'000);
    CHECK(clips[1].in == 5'000'000);
    CHECK(clips[1].duration == 5'000'000);
    CHECK(clips[2].start == 10'000'000);
    CHECK(clips[2].in == 2'000'000);
    const Track& captions = p.tracks[1];
    REQUIRE(captions.clips.size() == 1);
    CHECK(captions.clips[0].params["text"] == "here we go");
    CHECK(captions.clips[0].start == 4'000'000);
    CHECK(p.duration() == 14'000'000);

    // One undo step brings it all back.
    bus.undo();
    CHECK(p.tracks[0].clips.size() == 2);
    CHECK(p.tracks[1].clips.size() == 2);
    CHECK(failure(bus, "timeline.cut", {{"from", 5.0}, {"to", 5.0}}).find("after from") != std::string::npos);
}

TEST_CASE("a ripple delete closes the gap on the clip's own track only", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 20.0}})["id"].get<std::string>();
    const auto video = bus.execute("track.add", {{"name", "Screen"}})["id"].get<std::string>();
    const auto music = bus.execute("track.add", {{"name", "Music"}})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", video}, {"media", m}, {"start", 0.0}, {"duration", 4.0}});
    const auto middle = bus.execute("clip.add", {{"track", video}, {"media", m}, {"start", 4.0}, {"duration", 3.0}})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", video}, {"media", m}, {"start", 9.0}, {"duration", 2.0}});
    bus.execute("clip.add", {{"track", music}, {"media", m}, {"start", 8.0}, {"duration", 5.0}});

    const Json r = bus.execute("clip.delete", {{"clip", middle}, {"ripple", true}});
    CHECK(r["moved"] == 1);
    const auto& clips = p.tracks[0].clips;
    REQUIRE(clips.size() == 2);
    CHECK(clips[0].start == 0);
    CHECK(clips[1].start == 6'000'000); // keeps the 2 s gap it had after the deleted clip
    CHECK(p.tracks[1].clips[0].start == 8'000'000);
    CHECK(bus.undoLabel() == "Ripple delete clip");

    bus.undo();
    REQUIRE(p.tracks[0].clips.size() == 3);
    CHECK(p.tracks[0].clips[2].start == 9'000'000);
}

TEST_CASE("media.relink points media at a moved file, if it is long enough for its clips", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "C:/old/take.mkv"}, {"duration", 10.0}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    const std::string c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 0.0}})["id"].get<std::string>();
    bus.execute("clip.trim", {{"clip", c}, {"edge", "end"}, {"to", 8.0}});

    CHECK(failure(bus, "media.relink", {{"media", m}, {"path", "D:/new/take.mkv"}, {"duration", 5.0}}).find("needs 8") != std::string::npos);
    CHECK(p.media[0].path == "C:/old/take.mkv");
    CHECK(failure(bus, "media.relink", {{"media", "m99"}, {"path", "x.mkv"}}).find("no media m99") != std::string::npos);

    bus.execute("media.relink", {{"media", m}, {"path", "D:/new/take.mkv"}, {"duration", 9.0}, {"audio", true}});
    CHECK(p.media[0].path == "D:/new/take.mkv");
    CHECK(p.media[0].duration == 9'000'000);
    CHECK(p.media[0].audio);
    bus.undo();
    CHECK(p.media[0].path == "C:/old/take.mkv");
    CHECK(p.media[0].duration == 10'000'000);
}

TEST_CASE("media.remove takes out a file no clip uses", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto used = bus.execute("media.add", {{"path", "C:/a.mkv"}, {"duration", 10.0}})["id"].get<std::string>();
    const auto spare = bus.execute("media.add", {{"path", "C:/b.mkv"}, {"duration", 4.0}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", t}, {"media", used}, {"start", 0.0}, {"duration", 2.0}});
    bus.execute("clip.add", {{"track", t}, {"media", used}, {"start", 5.0}, {"duration", 2.0}});

    CHECK(failure(bus, "media.remove", {{"media", used}}).find("used by 2 clips") != std::string::npos);
    CHECK(failure(bus, "media.remove", {{"media", "m99"}}).find("no media m99") != std::string::npos);
    bus.execute("media.remove", {{"media", spare}});
    REQUIRE(p.media.size() == 1);
    CHECK(p.media[0].id == used);
    bus.undo();
    REQUIRE(p.media.size() == 2);
    CHECK(p.media[1].path == "C:/b.mkv");
}

TEST_CASE("overlay.add places a clip of any plugin by a plain name", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const Json c = bus.execute("overlay.add", {{"plugin", "my-badge"}, {"start", 2.0}, {"params", {{"label", "New"}}}});
    CHECK(c["plugin"] == "my-badge");
    CHECK(c["params"]["label"] == "New");
    CHECK(p.tracks[0].kind == "overlay");
    CHECK(failure(bus, "overlay.add", {{"plugin", "../evil"}, {"start", 0.0}}).find("only letters") != std::string::npos);
    CHECK(failure(bus, "overlay.add", {{"plugin", "zoom"}, {"start", 0.0}}).find("own commands") != std::string::npos);
}

TEST_CASE("markers are named points in time that save, move with a cut and undo", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 20.0}})["id"].get<std::string>();
    const auto video = bus.execute("track.add", {{"name", "Screen"}})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", video}, {"media", m}, {"start", 0.0}, {"duration", 20.0}});

    const auto demo = bus.execute("marker.add", {{"at", 12.0}, {"label", "Demo"}})["id"].get<std::string>();
    const auto intro = bus.execute("marker.add", {{"at", 2.0}})["id"].get<std::string>();
    REQUIRE(p.markers.size() == 2);
    CHECK(p.markers[0].id == intro); // kept in time order
    CHECK(p.markers[1].label == "Demo");

    bus.execute("marker.set", {{"marker", intro}, {"label", "Intro"}});
    CHECK(bus.undoLabel() == "Rename marker");
    bus.execute("marker.set", {{"marker", intro}, {"at", 15.0}});
    CHECK(bus.undoLabel() == "Move marker");
    CHECK(p.markers[0].id == demo);
    bus.undo();
    CHECK(p.markers[0].id == intro);

    // Saved and read back.
    const Project loaded = Project::fromJson(p.toJson());
    REQUIRE(loaded.markers.size() == 2);
    CHECK(loaded.markers[0].label == "Intro");
    CHECK(loaded.markers[1].at == 12'000'000);

    // A cut moves later markers earlier, and one inside it to where it was.
    bus.execute("marker.add", {{"at", 5.0}, {"label", "Inside"}});
    bus.execute("timeline.cut", {{"from", 4.0}, {"to", 6.0}});
    CHECK(p.markers[1].at == 4'000'000);
    CHECK(p.markers[2].at == 10'000'000);

    bus.execute("marker.delete", {{"marker", demo}});
    CHECK(p.markers.size() == 2);
    CHECK(failure(bus, "marker.delete", {{"marker", demo}}).find("no marker") != std::string::npos);
}

TEST_CASE("zooms live on one zoom track and are edited like clips", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 10.0}})["id"].get<std::string>();
    const auto video = bus.execute("track.add", {})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", video}, {"media", m}, {"start", 0.0}});

    const Json z = bus.execute("zoom.add", {{"start", 1.0}, {"x", 300.0}, {"y", 200.0}});
    REQUIRE(p.tracks.size() == 2);
    CHECK(p.tracks[1].kind == "zoom");
    CHECK(z["plugin"] == "zoom");
    CHECK(z["params"]["scale"] == 2.0);
    CHECK(z["params"]["x"] == 300.0);
    CHECK(p.tracks[1].clips[0].duration == 3'000'000);
    // Zooms never overlap: the second one at the same time is refused, a later one joins the track.
    CHECK(failure(bus, "zoom.add", {{"start", 2.0}}).find("overlap") != std::string::npos);
    bus.execute("zoom.add", {{"start", 5.0}, {"duration", 2.0}, {"scale", 3.0}});
    CHECK(p.tracks.size() == 2);
    CHECK(p.tracks[1].clips.size() == 2);

    bus.execute("zoom.set", {{"clip", z["id"]}, {"scale", 1.5}, {"ease", 0.0}});
    CHECK(p.tracks[1].clips[0].params["scale"] == 1.5);
    CHECK(p.tracks[1].clips[0].params["x"] == 300.0);
    CHECK(!failure(bus, "zoom.set", {{"clip", z["id"]}, {"scale", 9.0}}).empty());
    const std::string videoClip = p.tracks[0].clips[0].id;
    CHECK(failure(bus, "zoom.set", {{"clip", videoClip}, {"scale", 2.0}}).find("not a zoom") != std::string::npos);
    CHECK(failure(bus, "callout.set", {{"clip", z["id"]}, {"text", "x"}}).find("not a callout") != std::string::npos);

    // Trim, split and move work; zooms stay off other tracks and other clips stay off the zoom track.
    bus.execute("clip.trim", {{"clip", z["id"]}, {"edge", "end"}, {"to", 3.5}});
    CHECK(p.tracks[1].clips[0].duration == 2'500'000);
    CHECK(failure(bus, "clip.move", {{"clip", z["id"]}, {"start", 0.0}, {"track", video}}).find("zoom track") != std::string::npos);
    CHECK(failure(bus, "clip.add", {{"track", p.tracks[1].id}, {"media", m}, {"start", 8.0}}).find("only zooms") != std::string::npos);
    CHECK(failure(bus, "clip.set-audio", {{"clip", z["id"]}, {"volume", 0.5}}).find("no sound") != std::string::npos);

    const Json saved = p.toJson();
    CHECK(Project::fromJson(saved).toJson() == saved);
}

TEST_CASE("a video clip's sound can go on an audio track of its own", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "talk.mp4"}, {"duration", 20.0}, {"audio", true}})["id"].get<std::string>();
    const auto silent = bus.execute("media.add", {{"path", "screen.mp4"}, {"duration", 20.0}})["id"].get<std::string>();
    const auto video = bus.execute("track.add", {{"name", "Talk"}})["id"].get<std::string>();
    const auto c = bus.execute("clip.add", {{"track", video}, {"media", m}, {"start", 1.0}, {"in", 2.0}, {"duration", 5.0}})["id"].get<std::string>();
    bus.execute("clip.set-audio", {{"clip", c}, {"volume", 1.5}, {"fadeIn", 0.5}});

    const Json r = bus.execute("clip.separate-audio", {{"clip", c}});
    CHECK(bus.undoLabel() == "Separate audio");
    REQUIRE(p.tracks.size() == 2);
    CHECK(p.tracks[1].kind == "audio");
    CHECK(p.tracks[1].name == "Talk sound");
    const Clip& sound = p.tracks[1].clips.at(0);
    CHECK(sound.id == r["clip"].get<std::string>());
    CHECK(sound.start == 1'000'000);
    CHECK(sound.in == 2'000'000);
    CHECK(sound.volume == 1.5);
    CHECK(sound.fadeIn == 500'000);
    CHECK(p.tracks[0].clips[0].volume == 0);
    CHECK(failure(bus, "clip.separate-audio", {{"clip", c}}).find("silent") != std::string::npos);

    // A second one goes on the same audio track when it is free there.
    const auto later = bus.execute("clip.add", {{"track", video}, {"media", m}, {"start", 8.0}, {"duration", 2.0}})["id"].get<std::string>();
    bus.execute("clip.separate-audio", {{"clip", later}});
    CHECK(p.tracks.size() == 2);
    CHECK(p.tracks[1].clips.size() == 2);

    const auto quiet = bus.execute("clip.add", {{"track", video}, {"media", silent}, {"start", 12.0}, {"duration", 2.0}})["id"].get<std::string>();
    CHECK(failure(bus, "clip.separate-audio", {{"clip", quiet}}).find("no sound") != std::string::npos);
    for (int i = 0; i < 4; ++i) bus.undo(); // the silent clip, the second separation and its clip, the first
    CHECK(p.tracks.size() == 1);
    CHECK(p.tracks[0].clips[0].volume == 1.5);
}

TEST_CASE("a recording's cursor settings are saved in its clip and kept by a split", "[core][timeline][cursor]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 10.0}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {{"name", "Screen"}})["id"].get<std::string>();
    const std::string c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 0.0}})["id"].get<std::string>();
    CHECK(clipJsonHasNo(p.toJson(), "params")); // nothing set, nothing saved

    bus.execute("clip.set-cursor", {{"clip", c}, {"smooth", 0.25}, {"clickRings", false}});
    CHECK(p.tracks[0].clips[0].params["cursorSmooth"] == 0.25);
    CHECK(p.tracks[0].clips[0].params["clickRings"] == false);
    bus.execute("clip.set-cursor", {{"clip", c}, {"highlight", true}});
    CHECK(p.tracks[0].clips[0].params["cursorHighlight"] == true);
    const Json saved = p.toJson();
    CHECK(Project::fromJson(saved).toJson() == saved);

    bus.execute("clip.split", {{"clip", c}, {"at", 5.0}});
    CHECK(p.tracks[0].clips[1].params["cursorSmooth"] == 0.25);
    bus.undo();
    bus.undo();
    bus.undo();
    CHECK(p.tracks[0].clips[0].params.empty());

    const auto callout = bus.execute("callout.add", {{"start", 1.0}})["id"].get<std::string>();
    CHECK(failure(bus, "clip.set-cursor", {{"clip", callout}, {"show", false}}).find("no cursor") != std::string::npos);
}

namespace {
Json paramsOf(const Project& p, const Json& id)
{
    for (const auto& t : p.tracks)
        for (const auto& c : t.clips)
            if (c.id == id.get<std::string>()) return c.params;
    return {};
}
} // namespace

TEST_CASE("clip speed changes its length, moves the clips after it, and maps splits and trims", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 30.0}})["id"].get<std::string>();
    const auto video = bus.execute("track.add", {{"name", "Screen"}})["id"].get<std::string>();
    const auto c = bus.execute("clip.add", {{"track", video}, {"media", m}, {"start", 0.0}, {"in", 2.0}, {"duration", 10.0}})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", video}, {"media", m}, {"start", 12.0}, {"duration", 3.0}});

    // Twice as fast: half as long, and the next clip keeps its 2 s gap.
    bus.execute("clip.set-speed", {{"clip", c}, {"speed", 2.0}});
    // A refused command puts the whole project back, so look the clips up each time.
    const auto clips = [&p]() -> std::vector<Clip>& { return p.tracks[0].clips; };
    CHECK(clips()[0].duration == 5'000'000);
    CHECK(clips()[0].sourceEnd() == 12'000'000);
    CHECK(clips()[1].start == 7'000'000);

    // A split at 1 s on the timeline is 2 s into the media.
    const Json halves = bus.execute("clip.split", {{"clip", c}, {"at", 1.0}});
    REQUIRE(clips().size() == 3);
    CHECK(clips()[1].in == 4'000'000);
    CHECK(clips()[1].speed == 2.0);
    CHECK(clips()[1].duration == 4'000'000);

    // Trimming the right half's start by 1 s skips 2 s of media; its end can't pass the media's end.
    bus.execute("clip.trim", {{"clip", halves["right"]}, {"edge", "start"}, {"to", 2.0}});
    CHECK(clips()[1].in == 6'000'000);
    CHECK(failure(bus, "clip.trim", {{"clip", halves["right"]}, {"edge", "end"}, {"to", 20.0}}).find("media ends at 14") != std::string::npos);

    // Saved and read back; slower again, and refused on a plugin clip.
    const Project loaded = Project::fromJson(p.toJson());
    CHECK(loaded.tracks[0].clips[1].speed == 2.0);
    bus.execute("clip.set-speed", {{"clip", halves["right"]}, {"speed", 0.5}});
    CHECK(clips()[1].duration == 12'000'000);
    CHECK(clips()[2].start == 16'000'000);
    const auto caption = bus.execute("caption.add", {{"start", 0.0}, {"text", "hi"}})["id"].get<std::string>();
    CHECK(failure(bus, "clip.set-speed", {{"clip", caption}, {"speed", 2.0}}).find("not a media clip") != std::string::npos);

    while (bus.canUndo()) bus.undo();
    CHECK(p.tracks.empty());
}

TEST_CASE("annotations: step numbers count up, params are checked against the kind", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 10.0}})["id"].get<std::string>();
    const auto video = bus.execute("track.add", {{"name", "Screen"}})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", video}, {"media", m}, {"start", 0.0}});

    const Json one = bus.execute("annotation.add", {{"kind", "step"}, {"start", 1.0}, {"params", {{"x", 200.0}, {"y", 150.0}}}});
    const Json two = bus.execute("annotation.add", {{"kind", "step"}, {"start", 4.0}});
    CHECK(one["plugin"] == "step");
    CHECK(one["params"]["number"] == "1");
    CHECK(two["params"]["number"] == "2");
    CHECK(p.tracks[1].kind == "overlay");
    CHECK(p.tracks[1].clips[0].duration == 3'000'000);

    const Json h = bus.execute("annotation.add", {{"kind", "highlight"}, {"start", 0.0}, {"duration", 2.0},
                                                  {"params", {{"x", 100.0}, {"y", 100.0}, {"w", 400.0}, {"h", 300.0}, {"dim", 0.7}}}});
    CHECK(h["track"] != one["track"]); // overlaps the first step in time, so it stacks on a new overlay track
    CHECK(p.tracks[1].name == "Callouts");
    CHECK(p.tracks[2].name == "Callouts 2"); // numbered, so the strip tells them apart
    bus.execute("annotation.set", {{"clip", h["id"]}, {"params", {{"w", 500.0}}}});
    CHECK(paramsOf(p, h["id"])["w"] == 500.0);
    CHECK(paramsOf(p, h["id"])["h"] == 300.0);

    // Callouts take annotation.set too.
    const Json c = bus.execute("annotation.add", {{"kind", "callout"}, {"start", 8.0}});
    CHECK(c["params"]["text"] == "Note");
    bus.execute("annotation.set", {{"clip", c["id"]}, {"params", {{"text", "Here"}}}});
    CHECK(paramsOf(p, c["id"])["text"] == "Here");

    CHECK(failure(bus, "annotation.add", {{"kind", "arrow"}, {"start", 0.0}, {"params", {{"text", "x"}}}}).find("no \"text\"") != std::string::npos);
    CHECK(failure(bus, "annotation.add", {{"kind", "highlight"}, {"start", 0.0}, {"params", {{"dim", 2.0}}}}).find("0 to 1") != std::string::npos);
    CHECK(failure(bus, "annotation.set", {{"clip", one["id"]}, {"params", {{"x", "left"}}}}).find("must be a number") != std::string::npos);
    CHECK(failure(bus, "annotation.set", {{"clip", p.tracks[0].clips[0].id}, {"params", Json::object()}}).find("not an annotation") != std::string::npos);
}

TEST_CASE("a track can be renamed, hidden and muted, undoably, and keeps it when saved", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto t = bus.execute("track.add", {{"name", "Screen"}})["id"].get<std::string>();
    bus.execute("track.set", {{"track", t}, {"hidden", true}});
    bus.execute("track.set", {{"track", t}, {"muted", true}});
    bus.execute("track.set", {{"track", t}, {"name", "Webcam"}});
    CHECK(p.tracks[0].hidden);
    CHECK(p.tracks[0].muted);
    CHECK(p.tracks[0].name == "Webcam");
    CHECK(bus.undoLabel() == "Rename track");

    const Project back = Project::fromJson(p.toJson());
    CHECK(back.tracks[0].hidden);
    CHECK(back.tracks[0].muted);
    bus.execute("track.add", {{"name", "Sound"}, {"kind", "audio"}});
    CHECK_FALSE(p.toJson()["tracks"][1].contains("hidden")); // nothing written for an ordinary track
    bus.undo();

    bus.undo();
    bus.undo();
    CHECK(p.tracks[0].name == "Screen");
    CHECK_FALSE(p.tracks[0].muted);
    CHECK(p.tracks[0].hidden);
    CHECK(failure(bus, "track.set", {{"track", "t99"}, {"hidden", true}}).find("no track") != std::string::npos);
}

TEST_CASE("inserting time splits what plays there around a gap and moves everything later", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto sec = [](Micros v) { return static_cast<double>(v) / 1e6; };
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 20.0}, {"video", true}, {"audio", true}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 0.0}, {"duration", 10.0}});
    const Json callout = bus.execute("callout.add", {{"start", 2.0}, {"duration", 4.0}, {"text", "Hi"}});
    bus.execute("marker.add", {{"at", 7.0}, {"label", "Later"}});
    bus.execute("marker.add", {{"at", 1.0}, {"label", "Early"}});
    bus.execute("timeline.insert", {{"at", 4.0}, {"duration", 2.0}});
    CHECK(bus.undoLabel() == "Insert time");
    const auto& clips = p.tracks[0].clips;
    REQUIRE(clips.size() == 2);
    CHECK(sec(clips[0].end()) == Catch::Approx(4.0));
    CHECK(sec(clips[1].start) == Catch::Approx(6.0));
    CHECK(sec(clips[1].in) == Catch::Approx(4.0));
    CHECK(sec(clips[1].end()) == Catch::Approx(12.0));
    CHECK_FALSE(clips[1].freeze);
    // The callout showing at 4 s stays up over the gap.
    const Clip* found = nullptr;
    for (const Track& tr : p.tracks)
        for (const Clip& k : tr.clips)
            if (k.id == callout["id"].get<std::string>()) found = &k;
    REQUIRE(found != nullptr);
    const Clip& c = *found;
    CHECK(sec(c.start) == Catch::Approx(2.0));
    CHECK(sec(c.duration) == Catch::Approx(6.0));
    CHECK(sec(p.markers[0].at) == Catch::Approx(1.0));
    CHECK(sec(p.markers[1].at) == Catch::Approx(9.0));
    CHECK(sec(p.duration()) == Catch::Approx(12.0));
    bus.undo();
    CHECK(p.tracks[0].clips.size() == 1);
    CHECK(sec(p.duration()) == Catch::Approx(10.0));
    CHECK(!failure(bus, "timeline.insert", {{"at", 10.0}, {"duration", 1.0}}).empty());
}

TEST_CASE("a freeze frame holds a video's picture and puts the same time in on every track", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto v = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 10.0}, {"audio", true}})["id"].get<std::string>();
    const auto s = bus.execute("media.add", {{"path", "voice.wav"}, {"duration", 10.0}, {"audio", true}, {"video", false}})["id"].get<std::string>();
    const auto screen = bus.execute("track.add", {{"name", "Screen"}})["id"].get<std::string>();
    const auto voice = bus.execute("track.add", {{"name", "Voice"}, {"kind", "audio"}})["id"].get<std::string>();
    const auto c = bus.execute("clip.add", {{"track", screen}, {"media", v}, {"start", 1.0}, {"in", 2.0}, {"duration", 4.0}})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", screen}, {"media", v}, {"start", 6.0}, {"duration", 1.0}});
    bus.execute("clip.add", {{"track", voice}, {"media", s}, {"start", 0.0}, {"duration", 5.0}});
    bus.execute("marker.add", {{"at", 4.0}});

    const Json r = bus.execute("clip.freeze", {{"clip", c}, {"at", 3.0}, {"duration", 1.5}});
    CHECK(bus.undoLabel() == "Freeze frame");
    const auto& clips = p.tracks[0].clips;
    REQUIRE(clips.size() == 4);
    CHECK(clips[0].end() == 3'000'000);
    CHECK(clips[1].id == r["freeze"].get<std::string>());
    CHECK(clips[1].freeze);
    CHECK(clips[1].start == 3'000'000);
    CHECK(clips[1].duration == 1'500'000);
    CHECK(clips[1].in == 4'000'000); // the frame 2 s into the clip
    CHECK(clips[1].sourceAt(4'000'000) == 4'000'000);
    CHECK(clips[2].start == 4'500'000);
    CHECK(clips[2].in == 4'000'000);
    CHECK(clips[3].start == 7'500'000);
    // The voice is split around silence, not frozen.
    const auto& sound = p.tracks[1].clips;
    REQUIRE(sound.size() == 2);
    CHECK(sound[0].end() == 3'000'000);
    CHECK(sound[1].start == 4'500'000);
    CHECK(sound[1].in == 3'000'000);
    CHECK(p.markers[0].at == 5'500'000);

    // It saves, and has no speed.
    const Project back = Project::fromJson(p.toJson());
    CHECK(back.tracks[0].clips[1].freeze);
    CHECK_FALSE(back.tracks[0].clips[0].freeze);
    const std::string voiceClip = sound[0].id; // a refused command puts the project back, so no references past here
    CHECK(failure(bus, "clip.set-speed", {{"clip", r["freeze"]}, {"speed", 2.0}}).find("freeze frame") != std::string::npos);
    CHECK(failure(bus, "clip.freeze", {{"clip", voiceClip}, {"at", 1.0}}).find("no picture") != std::string::npos);
    CHECK(failure(bus, "clip.freeze", {{"clip", c}, {"at", 0.5}}).find("inside the clip") != std::string::npos);

    bus.undo();
    CHECK(p.tracks[0].clips.size() == 2);
    CHECK(p.tracks[1].clips.size() == 1);
    CHECK(p.markers[0].at == 4'000'000);
}

TEST_CASE("a blur is an annotation with a rectangle and a block size", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 10.0}})["id"].get<std::string>();
    const auto video = bus.execute("track.add", {{"name", "Screen"}})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", video}, {"media", m}, {"start", 0.0}});
    const Json b = bus.execute("annotation.add", {{"kind", "blur"}, {"start", 1.0}, {"params", {{"x", 100.0}, {"y", 50.0}, {"w", 300.0}, {"h", 80.0}, {"block", 16.0}}}});
    CHECK(b["plugin"] == "blur");
    CHECK(b["params"]["block"] == 16.0);
    CHECK(failure(bus, "annotation.add", {{"kind", "blur"}, {"start", 0.0}, {"params", {{"text", "x"}}}}).find("no \"text\"") != std::string::npos);
}

TEST_CASE("a duplicate copies the clip after it, or where asked, and refuses to overlap", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "screen.mkv"}, {"duration", 10.0}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {{"name", "Screen"}})["id"].get<std::string>();
    const auto c = bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 1.0}, {"in", 2.0}, {"duration", 3.0}})["id"].get<std::string>();
    bus.execute("clip.set-audio", {{"clip", c}, {"volume", 0.5}});

    const Json copy = bus.execute("clip.duplicate", {{"clip", c}});
    REQUIRE(p.tracks[0].clips.size() == 2);
    const Clip& d = p.tracks[0].clips[1];
    CHECK(copy["id"] == d.id);
    CHECK(d.id != c);
    CHECK(d.start == 4'000'000); // right after the original
    CHECK(d.in == 2'000'000);
    CHECK(d.duration == 3'000'000);
    CHECK(d.volume == Catch::Approx(0.5));

    CHECK(failure(bus, "clip.duplicate", {{"clip", c}, {"start", 2.0}}).find("overlap") != std::string::npos);
    bus.execute("clip.duplicate", {{"clip", c}, {"start", 20.0}});
    CHECK(p.tracks[0].clips.size() == 3);
    CHECK(p.duration() == 23'000'000);
}

TEST_CASE("closing a track's gaps moves its clips up against each other, and nothing else", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "a.mkv"}, {"duration", 10.0}})["id"].get<std::string>();
    const auto t = bus.execute("track.add", {{"name", "Screen"}})["id"].get<std::string>();
    const auto u = bus.execute("track.add", {{"name", "Webcam"}})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 1.0}, {"duration", 2.0}}); // 1 to 3
    bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 5.0}, {"duration", 1.0}}); // 5 to 6
    bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 6.0}, {"duration", 1.0}}); // 6 to 7, touching
    bus.execute("clip.add", {{"track", t}, {"media", m}, {"start", 9.5}, {"duration", 0.5}}); // 9.5 to 10
    bus.execute("clip.add", {{"track", u}, {"media", m}, {"start", 4.0}, {"duration", 1.0}});

    const Json r = bus.execute("track.close-gaps", {{"track", t}});
    CHECK(r["moved"] == 3);
    CHECK(r["closed"].get<double>() == Catch::Approx(4.5));
    CHECK(bus.undoLabel() == "Close gaps");
    const auto& clips = p.tracks[0].clips;
    REQUIRE(clips.size() == 4);
    CHECK(clips[0].start == 1'000'000);
    CHECK(clips[1].start == 3'000'000);
    CHECK(clips[2].start == 4'000'000);
    CHECK(clips[3].start == 5'000'000);
    CHECK(p.tracks[1].clips[0].start == 4'000'000);
    CHECK(failure(bus, "track.close-gaps", {{"track", t}}).find("no gaps") != std::string::npos);

    bus.undo();
    CHECK(p.tracks[0].clips[3].start == 9'500'000);
}

TEST_CASE("a track can be moved to the front or back and deleted with its clips, undoably", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    const auto m = bus.execute("media.add", {{"path", "a.mkv"}, {"duration", 10.0}})["id"].get<std::string>();
    const auto a = bus.execute("track.add", {{"name", "A"}})["id"].get<std::string>();
    const auto b = bus.execute("track.add", {{"name", "B"}})["id"].get<std::string>();
    const auto c = bus.execute("track.add", {{"name", "C"}})["id"].get<std::string>();
    bus.execute("clip.add", {{"track", b}, {"media", m}, {"start", 0.0}});

    bus.execute("track.move", {{"track", a}, {"by", 1}});
    CHECK(bus.undoLabel() == "Move track");
    CHECK(p.tracks[0].id == b);
    CHECK(p.tracks[1].id == a);
    bus.execute("track.move", {{"track", c}, {"to", 0}});
    CHECK(p.tracks[0].id == c);
    CHECK(p.tracks[2].id == a);
    CHECK(failure(bus, "track.move", {{"track", c}, {"by", -1}}).find("already there") != std::string::npos);
    CHECK(failure(bus, "track.move", {{"track", c}}).find("either") != std::string::npos);
    bus.undo();
    CHECK(p.tracks[2].id == c);

    const Json r = bus.execute("track.delete", {{"track", b}});
    CHECK(r["clipsDeleted"] == 1);
    CHECK(bus.undoLabel() == "Delete track");
    REQUIRE(p.tracks.size() == 2);
    CHECK(p.tracks[0].id == a);
    bus.undo();
    REQUIRE(p.tracks.size() == 3);
    CHECK(p.tracks[0].id == b);
    CHECK(p.tracks[0].clips.size() == 1);
    CHECK(failure(bus, "track.delete", {{"track", "t99"}}).find("no track") != std::string::npos);
}

TEST_CASE("the canvas sets the frame's size and its part of the canvas, saved and undoable", "[core][timeline]")
{
    Project p;
    CommandBus bus;
    addTimelineCommands(bus, p);
    CHECK(p.canvas.isDefault());
    CHECK(p.canvas.frame().w == kCanvasWidth);
    CHECK_FALSE(p.toJson().contains("canvas"));

    // Vertical: the middle 607.5 x 1080 of the canvas.
    const Json r = bus.execute("project.set-canvas", {{"width", 1080}, {"height", 1920}});
    CHECK(r["frame"]["width"].get<double>() == Catch::Approx(607.5));
    CHECK(r["frame"]["x"].get<double>() == Catch::Approx((1920 - 607.5) / 2));
    CHECK(r["frame"]["height"].get<double>() == 1080);
    // Focus moves it, kept on the canvas.
    bus.execute("project.set-canvas", {{"focusX", 0.0}});
    CHECK(p.canvas.frame().x == 0);
    CHECK(p.canvas.width == 1080);
    // Wider than 16:9 cuts the top and bottom instead; the same shape larger is the whole canvas.
    Canvas wide;
    wide.width = 2560;
    wide.height = 1080;
    CHECK(wide.frame().w == kCanvasWidth);
    CHECK(wide.frame().h == Catch::Approx(810));
    Canvas uhd;
    uhd.width = 3840;
    uhd.height = 2160;
    CHECK(uhd.frame().w == kCanvasWidth);
    CHECK(uhd.frame().h == kCanvasHeight);

    const Project back = Project::fromJson(p.toJson());
    CHECK(back.canvas.width == 1080);
    CHECK(back.canvas.height == 1920);
    CHECK(back.canvas.focusX == 0);
    bus.undo();
    bus.undo();
    CHECK(p.canvas.isDefault());
}
