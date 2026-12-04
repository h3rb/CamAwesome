// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "camawesome/core/Timeline.hpp"

#include "camawesome/core/Captions.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace camawesome::core {

namespace {

Micros toMicros(const Json& seconds)
{
    return static_cast<Micros>(std::llround(seconds.get<double>() * 1e6));
}

double toSeconds(Micros us)
{
    return static_cast<double>(us) / 1e6;
}

// A refusal for something the schema cannot see (no such clip, an overlap): the bus reports it as failed.
[[noreturn]] void refuse(const std::string& why)
{
    throw std::runtime_error(why);
}

Track& trackById(Project& p, const std::string& id)
{
    for (auto& t : p.tracks)
        if (t.id == id) return t;
    refuse("no track " + id);
}

struct ClipRef {
    Track* track;
    std::size_t index;
    Clip& clip() const { return track->clips[index]; }
};

ClipRef clipById(Project& p, const std::string& id)
{
    for (auto& t : p.tracks)
        for (std::size_t i = 0; i < t.clips.size(); ++i)
            if (t.clips[i].id == id) return {&t, i};
    refuse("no clip " + id);
}

const Media& mediaFor(const Project& p, const Clip& c)
{
    const Media* m = p.findMedia(c.media);
    if (m == nullptr) refuse("no media " + c.media);
    return *m;
}

// Puts `c` on `t` in start order, refusing an overlap with any other clip there.
void place(Track& t, Clip c)
{
    if (c.start < 0) refuse("a clip cannot start before 0 s");
    const bool zoom = c.plugin == "zoom";
    const bool caption = c.plugin == "caption";
    const bool plugin = !c.plugin.empty() && !zoom && !caption;
    if (zoom && t.kind != "zoom") refuse("a zoom goes on the zoom track, not " + t.id);
    if (!zoom && t.kind == "zoom") refuse(t.id + " is the zoom track: only zooms go there");
    if (caption && t.kind != "caption") refuse("a caption goes on the caption track, not " + t.id);
    if (!caption && t.kind == "caption") refuse(t.id + " is the caption track: only captions go there");
    if (plugin && t.kind != "overlay") refuse("a " + c.plugin + " goes on an overlay track, not " + t.id);
    if (!plugin && !zoom && !caption && t.kind == "overlay") refuse(t.id + " is an overlay track: only callouts go there");
    for (const auto& other : t.clips) {
        if (other.id != c.id && c.start < other.end() && other.start < c.end()) {
            refuse("clip would overlap " + other.id + " on " + t.id + " (" + std::to_string(toSeconds(other.start)) + " s to " +
                   std::to_string(toSeconds(other.end())) + " s)");
        }
    }
    const auto at = std::lower_bound(t.clips.begin(), t.clips.end(), c.start, [](const Clip& a, Micros s) { return a.start < s; });
    t.clips.insert(at, std::move(c));
}

std::string newId(Project& p, char prefix)
{
    return std::string(1, prefix) + std::to_string(p.nextId++);
}

Json clipJson(const Clip& c)
{
    Json j = {{"id", c.id}, {"media", c.media}, {"start", toSeconds(c.start)}, {"in", toSeconds(c.in)}, {"duration", toSeconds(c.duration)}};
    if (!c.plugin.empty()) j["plugin"] = c.plugin;
    // A plugin's params, or a recording's cursor settings (clip.set-cursor).
    if (!c.plugin.empty() || (c.params.is_object() && !c.params.empty())) j["params"] = c.params;
    if (c.volume != 1.0) j["volume"] = c.volume;
    if (c.fadeIn != 0) j["fadeIn"] = toSeconds(c.fadeIn);
    if (c.fadeOut != 0) j["fadeOut"] = toSeconds(c.fadeOut);
    return j;
}

// The overlay track a callout from `start` to `end` goes on when none is named: the lowest overlay track
// with room, or a new one on top (callouts that overlap in time stack on separate tracks).
Track& overlayTrack(Project& p, Micros start, Micros end)
{
    for (auto& t : p.tracks) {
        if (t.kind != "overlay") continue;
        const bool free = std::none_of(t.clips.begin(), t.clips.end(), [&](const Clip& c) { return start < c.end() && c.start < end; });
        if (free) return t;
    }
    Track t;
    t.id = newId(p, 't');
    t.kind = "overlay";
    t.name = "Callouts";
    p.tracks.push_back(std::move(t));
    return p.tracks.back();
}

// The project's zoom track: zooms never overlap, so there is one, on top of every other track.
Track& zoomTrack(Project& p)
{
    for (auto& t : p.tracks)
        if (t.kind == "zoom") return t;
    Track t;
    t.id = newId(p, 't');
    t.kind = "zoom";
    t.name = "Zoom";
    p.tracks.push_back(std::move(t));
    return p.tracks.back();
}

// The project's caption track: captions follow one another, so there is one.
Track& captionTrack(Project& p)
{
    for (auto& t : p.tracks)
        if (t.kind == "caption") return t;
    Track t;
    t.id = newId(p, 't');
    t.kind = "caption";
    t.name = "Captions";
    p.tracks.push_back(std::move(t));
    return p.tracks.back();
}

// Zoom params: how far in (`scale`, 1 is the whole canvas), the point to zoom on (`x`, `y`, canvas units on
// a 1920x1080 canvas) and the seconds spent zooming in and out at each end (`ease`).
constexpr const char* kZoomParams = R"("scale":{"type":"number","minimum":1,"maximum":8},"x":{"type":"number","minimum":0,"maximum":1920},
    "y":{"type":"number","minimum":0,"maximum":1080},"ease":{"type":"number","minimum":0,"maximum":5})";

Json zoomParams(const Json& a)
{
    Json params = Json::object();
    for (const char* k : {"scale", "x", "y", "ease"})
        if (a.contains(k)) params[k] = a[k];
    return params;
}

// The callout params a command may set (the plugin's own manifest supplies defaults for the rest).
constexpr const char* kCalloutParams = R"("text":{"type":"string"},"x":{"type":"number"},"y":{"type":"number"},
    "targetX":{"type":"number"},"targetY":{"type":"number"},"color":{"type":"string"},"textColor":{"type":"string"},
    "size":{"type":"number","minimum":4,"maximum":400})";

Json calloutParams(const Json& a)
{
    Json params = Json::object();
    for (const char* k : {"text", "x", "y", "targetX", "targetY", "color", "textColor", "size"})
        if (a.contains(k)) params[k] = a[k];
    return params;
}

// Runs `change` on the project; on success the step's undo puts the whole project back as it was.
// Snapshots are simple and always right; per-command inverses can replace them if projects grow large.
template <typename F>
CommandResult changing(Project& p, F change)
{
    Project before = p;
    CommandResult r;
    try {
        r.value = change();
    } catch (...) {
        p = std::move(before); // a refused change leaves nothing half-done
        throw;
    }
    r.undo = [&p, before = std::move(before)] { p = before; };
    return r;
}

Json schema(const char* text)
{
    return Json::parse(text);
}

} // namespace

Micros Project::duration() const
{
    Micros end = 0;
    for (const auto& t : tracks)
        if (!t.clips.empty()) end = std::max(end, t.clips.back().end());
    return end;
}

const Media* Project::findMedia(const std::string& id) const
{
    for (const auto& m : media)
        if (m.id == id) return &m;
    return nullptr;
}

Json Project::toJson() const
{
    Json j = {{"format", "camawesome-project/0"}, {"nextId", nextId}, {"media", Json::array()}, {"tracks", Json::array()}};
    for (const auto& m : media) {
        j["media"].push_back({{"id", m.id}, {"path", m.path}, {"duration", toSeconds(m.duration)}, {"video", m.video}, {"audio", m.audio}});
    }
    for (const auto& t : tracks) {
        Json clips = Json::array();
        for (const auto& c : t.clips) clips.push_back(clipJson(c));
        j["tracks"].push_back({{"id", t.id}, {"kind", t.kind}, {"name", t.name}, {"clips", std::move(clips)}});
    }
    return j;
}

Project Project::fromJson(const Json& j)
{
    try {
        if (j.at("format") != "camawesome-project/0") throw std::invalid_argument("not a camawesome-project/0 document");
        Project p;
        p.nextId = j.at("nextId").get<int>();
        for (const auto& m : j.at("media")) {
            p.media.push_back({m.at("id").get<std::string>(), m.at("path").get<std::string>(), toMicros(m.at("duration")),
                               m.value("video", true), m.value("audio", false)});
        }
        for (const auto& tj : j.at("tracks")) {
            Track t;
            t.id = tj.at("id").get<std::string>();
            t.kind = tj.value("kind", std::string("video"));
            t.name = tj.value("name", std::string());
            for (const auto& c : tj.at("clips")) {
                Clip clip;
                clip.id = c.at("id").get<std::string>();
                clip.media = c.value("media", std::string());
                clip.start = toMicros(c.at("start"));
                clip.in = toMicros(c.at("in"));
                clip.duration = toMicros(c.at("duration"));
                clip.plugin = c.value("plugin", std::string());
                if (clip.plugin.empty() && p.findMedia(clip.media) == nullptr) {
                    throw std::invalid_argument("clip " + clip.id + " uses unknown media " + clip.media);
                }
                clip.params = c.value("params", Json::object());
                clip.volume = c.value("volume", 1.0);
                if (c.contains("fadeIn")) clip.fadeIn = toMicros(c.at("fadeIn"));
                if (c.contains("fadeOut")) clip.fadeOut = toMicros(c.at("fadeOut"));
                place(t, std::move(clip));
            }
            p.tracks.push_back(std::move(t));
        }
        return p;
    } catch (const std::invalid_argument&) {
        throw;
    } catch (const std::exception& e) {
        throw std::invalid_argument(std::string("malformed project: ") + e.what());
    }
}

void addTimelineCommands(CommandBus& bus, Project& p)
{
    bus.add({"media.add", "Add media",
             schema(R"({"type":"object","properties":{"path":{"type":"string","minLength":1},
                        "duration":{"type":"number","minimum":0.001},"video":{"type":"boolean","default":true},
                        "audio":{"type":"boolean","default":false}},"required":["path","duration"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Media m{newId(p, 'm'), a["path"].get<std::string>(), toMicros(a["duration"]), a["video"].get<bool>(), a["audio"].get<bool>()};
                    p.media.push_back(m);
                    return Json{{"id", m.id}};
                });
            });

    bus.add({"media.relink", "Point media at another file (one that was moved or renamed); every clip using it follows",
             schema(R"({"type":"object","properties":{"media":{"type":"string"},"path":{"type":"string","minLength":1},
                        "duration":{"type":"number","minimum":0.001},"video":{"type":"boolean"},"audio":{"type":"boolean"}},
                        "required":["media","path"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    const std::string id = a["media"].get<std::string>();
                    auto m = std::find_if(p.media.begin(), p.media.end(), [&](const Media& x) { return x.id == id; });
                    if (m == p.media.end()) refuse("no media " + id);
                    if (a.contains("duration")) {
                        // The new file must hold every part of the old one that a clip shows.
                        const Micros duration = toMicros(a["duration"]);
                        for (const auto& t : p.tracks) {
                            for (const auto& c : t.clips) {
                                if (c.media == id && c.in + c.duration > duration) {
                                    refuse("the file is " + std::to_string(toSeconds(duration)) + " s long, but clip " + c.id + " needs " +
                                           std::to_string(toSeconds(c.in + c.duration)) + " s");
                                }
                            }
                        }
                        m->duration = duration;
                    }
                    m->path = a["path"].get<std::string>();
                    if (a.contains("video")) m->video = a["video"].get<bool>();
                    if (a.contains("audio")) m->audio = a["audio"].get<bool>();
                    return Json{{"id", m->id}, {"path", m->path}, {"duration", toSeconds(m->duration)}};
                });
            });

    bus.add({"track.add", "Add track",
             schema(R"({"type":"object","properties":{"kind":{"enum":["video","audio","overlay","zoom","caption"],"default":"video"},
                        "name":{"type":"string","default":""},"at":{"type":"integer","minimum":0}},"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Track t;
                    t.id = newId(p, 't');
                    t.kind = a["kind"].get<std::string>();
                    t.name = a["name"].get<std::string>();
                    const auto at = a.contains("at") ? std::min(a["at"].get<std::size_t>(), p.tracks.size()) : p.tracks.size();
                    const std::string id = t.id;
                    p.tracks.insert(p.tracks.begin() + static_cast<std::ptrdiff_t>(at), std::move(t));
                    return Json{{"id", id}, {"index", at}};
                });
            });

    bus.add({"clip.add", "Add clip",
             schema(R"({"type":"object","properties":{"track":{"type":"string"},"media":{"type":"string"},
                        "start":{"type":"number","minimum":0},"in":{"type":"number","minimum":0,"default":0},
                        "duration":{"type":"number","minimum":0.001}},"required":["track","media","start"],
                        "additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Track& t = trackById(p, a["track"].get<std::string>());
                    const Media* m = p.findMedia(a["media"].get<std::string>());
                    if (m == nullptr) refuse("no media " + a["media"].get<std::string>());
                    Clip c;
                    c.media = m->id;
                    c.start = toMicros(a["start"]);
                    c.in = toMicros(a["in"]);
                    if (c.in >= m->duration) refuse("in point is past the end of " + m->id);
                    c.duration = a.contains("duration") ? toMicros(a["duration"]) : m->duration - c.in;
                    if (c.in + c.duration > m->duration) refuse("clip runs past the end of " + m->id);
                    c.id = newId(p, 'c');
                    Json out = clipJson(c);
                    place(t, std::move(c));
                    return out;
                });
            });

    bus.add({"clip.move", "Move clip",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"start":{"type":"number","minimum":0},
                        "track":{"type":"string"}},"required":["clip","start"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    const ClipRef ref = clipById(p, a["clip"].get<std::string>());
                    Clip c = ref.clip();
                    Track& to = a.contains("track") ? trackById(p, a["track"].get<std::string>()) : *ref.track;
                    ref.track->clips.erase(ref.track->clips.begin() + static_cast<std::ptrdiff_t>(ref.index));
                    c.start = toMicros(a["start"]);
                    Json out = clipJson(c);
                    place(to, std::move(c));
                    return out;
                });
            });

    bus.add({"clip.trim", "Trim clip",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"edge":{"enum":["start","end"]},
                        "to":{"type":"number","minimum":0}},"required":["clip","edge","to"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    const ClipRef ref = clipById(p, a["clip"].get<std::string>());
                    Clip c = ref.clip();
                    const Micros to = toMicros(a["to"]);
                    if (!c.plugin.empty()) {
                        // No media to run out of: either edge moves freely. Moving the start later skips that much of
                        // the animation; moving it earlier starts the animation there (in never goes below 0).
                        const Micros start = a["edge"] == "start" ? to : c.start;
                        const Micros end = a["edge"] == "start" ? c.end() : to;
                        if (end - start < kMinClip) refuse("trim would leave less than 1 ms");
                        c.in = std::max<Micros>(0, c.in + (start - c.start));
                        c.start = start;
                        c.duration = end - start;
                        Track& t = *ref.track;
                        t.clips.erase(t.clips.begin() + static_cast<std::ptrdiff_t>(ref.index));
                        Json out = clipJson(c);
                        place(t, std::move(c));
                        return out;
                    }
                    const Media& m = mediaFor(p, c);
                    if (a["edge"] == "start") {
                        // The start edge moves on the timeline and in the media together; the end stays put.
                        const Micros shift = to - c.start;
                        if (c.in + shift < 0) refuse("the media starts " + std::to_string(toSeconds(c.in)) + " s before this clip's start");
                        if (c.duration - shift < kMinClip) refuse("trim would leave less than 1 ms");
                        c.start = to;
                        c.in += shift;
                        c.duration -= shift;
                    } else {
                        const Micros duration = to - c.start;
                        if (duration < kMinClip) refuse("trim would leave less than 1 ms");
                        if (c.in + duration > m.duration) refuse("the media ends at " + std::to_string(toSeconds(c.start + m.duration - c.in)) + " s");
                        c.duration = duration;
                    }
                    Track& t = *ref.track;
                    t.clips.erase(t.clips.begin() + static_cast<std::ptrdiff_t>(ref.index));
                    Json out = clipJson(c);
                    place(t, std::move(c));
                    return out;
                });
            });

    bus.add({"clip.split", "Split clip",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"at":{"type":"number","minimum":0}},
                        "required":["clip","at"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    const ClipRef ref = clipById(p, a["clip"].get<std::string>());
                    Clip& first = ref.clip();
                    const Micros at = toMicros(a["at"]);
                    if (at - first.start < kMinClip || first.end() - at < kMinClip) refuse("split point must be inside the clip");
                    Clip second = first;
                    second.id = newId(p, 'c');
                    second.start = at;
                    second.in = first.in + (at - first.start);
                    second.duration = first.end() - at;
                    second.fadeIn = 0;
                    first.duration = at - first.start;
                    first.fadeOut = 0;
                    Json out = {{"left", first.id}, {"right", second.id}};
                    place(*ref.track, std::move(second));
                    return out;
                });
            });

    bus.add({"clip.delete", "Delete clip",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"}},"required":["clip"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    const ClipRef ref = clipById(p, a["clip"].get<std::string>());
                    ref.track->clips.erase(ref.track->clips.begin() + static_cast<std::ptrdiff_t>(ref.index));
                    return Json();
                });
            });

    bus.add({"callout.add", "Add a callout (a speech bubble with an arrow) on an overlay track",
             schema((std::string(R"({"type":"object","properties":{"start":{"type":"number","minimum":0},
                        "duration":{"type":"number","minimum":0.001,"default":3},"track":{"type":"string"},)") +
                     kCalloutParams + R"(},"required":["start"],"additionalProperties":false})")
                        .c_str())},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Clip c;
                    c.plugin = "callout";
                    c.params = calloutParams(a);
                    if (!c.params.contains("text")) c.params["text"] = "Note";
                    c.start = toMicros(a["start"]);
                    c.duration = toMicros(a["duration"]);
                    Track& t = a.contains("track") ? trackById(p, a["track"].get<std::string>()) : overlayTrack(p, c.start, c.end());
                    c.id = newId(p, 'c');
                    Json out = clipJson(c);
                    out["track"] = t.id;
                    place(t, std::move(c));
                    return out;
                });
            });

    bus.add({"callout.set", "Change a callout's text, position, target, colours or size",
             schema((std::string(R"({"type":"object","properties":{"clip":{"type":"string"},)") + kCalloutParams +
                     R"(},"required":["clip"],"additionalProperties":false})")
                        .c_str())},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (c.plugin != "callout") refuse(c.id + " is not a callout");
                    c.params.update(calloutParams(a));
                    return clipJson(c);
                });
            });

    bus.add({"clip.set-audio", "Change a clip's volume (1 as recorded, 0 silent, up to 4) or its fade in and fade out (seconds)",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"volume":{"type":"number","minimum":0,"maximum":4},
                        "fadeIn":{"type":"number","minimum":0},"fadeOut":{"type":"number","minimum":0}},
                        "required":["clip"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (!c.plugin.empty()) refuse(c.id + " has no sound (it is a " + c.plugin + ")");
                    const Micros fadeIn = a.contains("fadeIn") ? toMicros(a["fadeIn"]) : c.fadeIn;
                    const Micros fadeOut = a.contains("fadeOut") ? toMicros(a["fadeOut"]) : c.fadeOut;
                    if (fadeIn + fadeOut > c.duration) refuse("the fades are longer than the clip (" + std::to_string(toSeconds(c.duration)) + " s)");
                    if (a.contains("volume")) c.volume = a["volume"].get<double>();
                    c.fadeIn = fadeIn;
                    c.fadeOut = fadeOut;
                    return clipJson(c);
                });
            });

    bus.add({"clip.set-cursor", "Change how a recording's cursor is drawn: shown, its size (1 as recorded), smoothing (seconds averaged, 0 off) and click rings",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"show":{"type":"boolean"},
                        "scale":{"type":"number","minimum":0.25,"maximum":8},"smooth":{"type":"number","minimum":0,"maximum":1},
                        "clickRings":{"type":"boolean"}},
                        "required":["clip"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (!c.plugin.empty()) refuse(c.id + " has no cursor (it is a " + c.plugin + ")");
                    if (!c.params.is_object()) c.params = Json::object();
                    if (a.contains("show")) c.params["cursor"] = a["show"];
                    if (a.contains("scale")) c.params["cursorScale"] = a["scale"];
                    if (a.contains("smooth")) c.params["cursorSmooth"] = a["smooth"];
                    if (a.contains("clickRings")) c.params["clickRings"] = a["clickRings"];
                    return clipJson(c);
                });
            });

    bus.add({"zoom.add", "Zoom in on a point of the picture for a while (the zoom track is made when needed)",
             schema((std::string(R"({"type":"object","properties":{"start":{"type":"number","minimum":0},
                        "duration":{"type":"number","minimum":0.1,"default":3},)") +
                     kZoomParams + R"(},"required":["start"],"additionalProperties":false})")
                        .c_str())},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Clip c;
                    c.plugin = "zoom";
                    c.params = {{"scale", 2.0}, {"x", 960.0}, {"y", 540.0}, {"ease", 0.4}};
                    c.params.update(zoomParams(a));
                    c.start = toMicros(a["start"]);
                    c.duration = toMicros(a["duration"]);
                    Track& t = zoomTrack(p);
                    c.id = newId(p, 'c');
                    Json out = clipJson(c);
                    out["track"] = t.id;
                    place(t, std::move(c));
                    return out;
                });
            });

    bus.add({"zoom.set", "Change a zoom's scale, point or ease",
             schema((std::string(R"({"type":"object","properties":{"clip":{"type":"string"},)") + kZoomParams +
                     R"(},"required":["clip"],"additionalProperties":false})")
                        .c_str())},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (c.plugin != "zoom") refuse(c.id + " is not a zoom");
                    c.params.update(zoomParams(a));
                    return clipJson(c);
                });
            });

    bus.add({"caption.add", "Add a caption: text shown at the bottom of the picture (the caption track is made when needed)",
             schema(R"({"type":"object","properties":{"start":{"type":"number","minimum":0},
                        "duration":{"type":"number","minimum":0.1,"default":3},"text":{"type":"string","minLength":1}},
                        "required":["start","text"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Clip c;
                    c.plugin = "caption";
                    c.params = {{"text", a["text"]}};
                    c.start = toMicros(a["start"]);
                    c.duration = toMicros(a["duration"]);
                    Track& t = captionTrack(p);
                    c.id = newId(p, 'c');
                    Json out = clipJson(c);
                    out["track"] = t.id;
                    place(t, std::move(c));
                    return out;
                });
            });

    bus.add({"caption.set", "Change a caption's text",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"text":{"type":"string","minLength":1}},
                        "required":["clip","text"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (c.plugin != "caption") refuse(c.id + " is not a caption");
                    c.params["text"] = a["text"];
                    return clipJson(c);
                });
            });

    bus.add({"captions.import", "Add captions from SubRip (.srt) text, shifted by `offset` seconds; with `replace`, the old captions go first",
             schema(R"({"type":"object","properties":{"srt":{"type":"string"},"offset":{"type":"number","default":0},
                        "replace":{"type":"boolean","default":false}},
                        "required":["srt"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    std::vector<Caption> captions;
                    try {
                        captions = parseSrt(a["srt"].get<std::string>());
                    } catch (const std::invalid_argument& e) {
                        refuse(e.what());
                    }
                    Track& t = captionTrack(p);
                    if (a.value("replace", false)) t.clips.clear();
                    const Micros offset = toMicros(a["offset"]);
                    int added = 0, skipped = 0;
                    for (const Caption& k : captions) {
                        Clip c;
                        c.plugin = "caption";
                        c.params = {{"text", k.text}};
                        c.start = k.start + offset;
                        c.duration = k.end - k.start;
                        if (c.start < 0) {
                            ++skipped;
                            continue;
                        }
                        // A caption over one already there (or an overlapping one in the file) is skipped.
                        bool clash = false;
                        for (const auto& o : t.clips) clash = clash || (c.start < o.end() && o.start < c.end());
                        if (clash) {
                            ++skipped;
                            continue;
                        }
                        c.id = newId(p, 'c');
                        place(t, std::move(c));
                        ++added;
                    }
                    return Json{{"added", added}, {"skipped", skipped}, {"track", t.id}};
                });
            });

    bus.add({"captions.srt", "Get the captions as SubRip (.srt) text", schema(R"({"type":"object","additionalProperties":false})"), false},
            [&p](const Json&) {
                CommandResult r;
                const auto captions = projectCaptions(p);
                r.value = {{"srt", toSrt(captions)}, {"count", captions.size()}};
                return r;
            });

    bus.add({"project.get", "Get the project", schema(R"({"type":"object","additionalProperties":false})"), false},
            [&p](const Json&) {
                CommandResult r;
                r.value = p.toJson();
                r.value["duration"] = toSeconds(p.duration());
                return r;
            });
}

} // namespace camawesome::core
