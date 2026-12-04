// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "camawesome/core/Timeline.hpp"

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
    const Json saved = p.toJson();
    CHECK(Project::fromJson(saved).toJson() == saved);

    bus.execute("clip.split", {{"clip", c}, {"at", 5.0}});
    CHECK(p.tracks[0].clips[1].params["cursorSmooth"] == 0.25);
    bus.undo();
    bus.undo();
    CHECK(p.tracks[0].clips[0].params.empty());

    const auto callout = bus.execute("callout.add", {{"start", 1.0}})["id"].get<std::string>();
    CHECK(failure(bus, "clip.set-cursor", {{"clip", callout}, {"show", false}}).find("no cursor") != std::string::npos);
}
