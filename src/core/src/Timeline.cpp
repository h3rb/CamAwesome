// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "camawesome/core/Timeline.hpp"
#include "camawesome/core/Look.hpp"

#include "camawesome/core/Captions.hpp"
#include "camawesome/core/Crop.hpp"
#include "camawesome/core/Keyframes.hpp"
#include "camawesome/core/Zoom.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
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
    if (c.duck) j["duck"] = true;
    if (c.fadeIn != 0) j["fadeIn"] = toSeconds(c.fadeIn);
    if (c.fadeOut != 0) j["fadeOut"] = toSeconds(c.fadeOut);
    if (c.denoise != 0) j["denoise"] = c.denoise;
    if (c.clarity != 0) j["clarity"] = c.clarity;
    if (c.speed != 1.0) j["speed"] = c.speed;
    if (c.freeze) j["freeze"] = true;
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
    // "Callouts", then "Callouts 2", "Callouts 3", ... so the strip tells them apart.
    const auto overlays = std::count_if(p.tracks.begin(), p.tracks.end(), [](const Track& o) { return o.kind == "overlay"; });
    Track t;
    t.id = newId(p, 't');
    t.kind = "overlay";
    t.name = overlays == 0 ? "Callouts" : "Callouts " + std::to_string(overlays + 1);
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

// The annotations: built-in overlay plugins the annotation commands add, with the params each takes (the
// plugin's own manifest supplies defaults for the rest). Callouts have their own commands too.
struct AnnotationKind {
    const char* plugin;
    std::vector<std::pair<const char*, const char*>> params; // name, JSON type
};
const std::vector<AnnotationKind>& annotationKinds()
{
    static const std::vector<AnnotationKind> kinds = {
        {"callout", {{"text", "string"}, {"x", "number"}, {"y", "number"}, {"targetX", "number"}, {"targetY", "number"},
                     {"color", "string"}, {"textColor", "string"}, {"size", "number"}}},
        {"step", {{"number", "string"}, {"x", "number"}, {"y", "number"}, {"size", "number"}, {"color", "string"}, {"textColor", "string"}}},
        {"highlight", {{"x", "number"}, {"y", "number"}, {"w", "number"}, {"h", "number"}, {"dim", "number"}, {"color", "string"}}},
        {"arrow", {{"x", "number"}, {"y", "number"}, {"targetX", "number"}, {"targetY", "number"}, {"width", "number"}, {"color", "string"}}},
        // Not a script: the editor pixelates the picture under it (render/Blur.hpp).
        {"blur", {{"x", "number"}, {"y", "number"}, {"w", "number"}, {"h", "number"}, {"block", "number"}}},
        {"title", {{"text", "string"}, {"subtitle", "string"}, {"x", "number"}, {"y", "number"}, {"size", "number"},
                   {"color", "string"}, {"background", "string"}}},
        {"lower-third", {{"text", "string"}, {"subtitle", "string"}, {"x", "number"}, {"y", "number"}, {"size", "number"},
                         {"color", "string"}, {"textColor", "string"}, {"background", "string"}}},
    };
    return kinds;
}

const AnnotationKind& annotationKind(const std::string& plugin)
{
    for (const auto& k : annotationKinds())
        if (plugin == k.plugin) return k;
    refuse("no annotation called \"" + plugin + "\" (try step, highlight, arrow or callout)");
}

// `given` checked against what `kind` takes: unknown names and wrong types are refused, numbers kept in reason.
Json annotationParams(const AnnotationKind& kind, const Json& given)
{
    Json out = Json::object();
    if (!given.is_object()) return out;
    for (const auto& [name, value] : given.items()) {
        const char* type = nullptr;
        for (const auto& [n, t] : kind.params)
            if (name == n) type = t;
        if (type == nullptr) refuse(std::string("a ") + kind.plugin + " has no \"" + name + "\"");
        const bool number = std::string(type) == "number";
        if (number ? !value.is_number() : !value.is_string()) refuse(name + " must be a " + type);
        if (number && (value.get<double>() < -100000 || value.get<double>() > 100000)) refuse(name + " is out of range");
        if (name == "dim" && (value.get<double>() < 0 || value.get<double>() > 1)) refuse("dim goes from 0 to 1");
        if ((name == "size" || name == "w" || name == "h" || name == "width") && value.get<double>() <= 0) refuse(name + " must be above 0");
        out[name] = value;
    }
    return out;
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

namespace {

void sortMarkers(Project& p)
{
    std::stable_sort(p.markers.begin(), p.markers.end(), [](const Marker& a, const Marker& b) { return a.at < b.at; });
}

Marker& markerById(Project& p, const std::string& id)
{
    for (auto& k : p.markers)
        if (k.id == id) return k;
    refuse("no marker " + id);
}

Json markerJson(const Marker& k)
{
    return {{"id", k.id}, {"at", toSeconds(k.at)}, {"label", k.label}};
}

} // namespace

Json Project::toJson() const
{
    Json j = {{"format", "camawesome-project/0"}, {"nextId", nextId}, {"media", Json::array()}, {"tracks", Json::array()}};
    for (const auto& m : media) {
        j["media"].push_back({{"id", m.id}, {"path", m.path}, {"duration", toSeconds(m.duration)}, {"video", m.video}, {"audio", m.audio}});
    }
    for (const auto& t : tracks) {
        Json clips = Json::array();
        for (const auto& c : t.clips) clips.push_back(clipJson(c));
        Json tj = {{"id", t.id}, {"kind", t.kind}, {"name", t.name}, {"clips", std::move(clips)}};
        if (t.hidden) tj["hidden"] = true;
        if (t.muted) tj["muted"] = true;
        j["tracks"].push_back(std::move(tj));
    }
    if (!look.empty()) j["look"] = look;
    if (!canvas.isDefault()) {
        j["canvas"] = {{"width", canvas.width}, {"height", canvas.height}, {"focusX", canvas.focusX}, {"focusY", canvas.focusY}};
    }
    if (!markers.empty()) {
        j["markers"] = Json::array();
        for (const auto& k : markers) j["markers"].push_back({{"id", k.id}, {"at", toSeconds(k.at)}, {"label", k.label}});
    }
    return j;
}

Project Project::fromJson(const Json& j)
{
    try {
        if (j.at("format") != "camawesome-project/0") throw std::invalid_argument("not a camawesome-project/0 document");
        Project p;
        p.nextId = j.at("nextId").get<int>();
        if (j.contains("look") && j["look"].is_object()) p.look = j["look"];
        if (j.contains("canvas") && j["canvas"].is_object()) {
            const Json& c = j["canvas"];
            p.canvas.width = std::clamp(c.value("width", 1920), 16, 7680);
            p.canvas.height = std::clamp(c.value("height", 1080), 16, 4320);
            p.canvas.focusX = std::clamp(c.value("focusX", 0.5), 0.0, 1.0);
            p.canvas.focusY = std::clamp(c.value("focusY", 0.5), 0.0, 1.0);
        }
        for (const auto& k : j.value("markers", Json::array())) {
            p.markers.push_back({k.at("id").get<std::string>(), toMicros(k.at("at")), k.value("label", std::string())});
        }
        sortMarkers(p);
        for (const auto& m : j.at("media")) {
            p.media.push_back({m.at("id").get<std::string>(), m.at("path").get<std::string>(), toMicros(m.at("duration")),
                               m.value("video", true), m.value("audio", false)});
        }
        for (const auto& tj : j.at("tracks")) {
            Track t;
            t.id = tj.at("id").get<std::string>();
            t.kind = tj.value("kind", std::string("video"));
            t.name = tj.value("name", std::string());
            t.hidden = tj.value("hidden", false);
            t.muted = tj.value("muted", false);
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
                clip.duck = c.value("duck", false);
                if (c.contains("fadeIn")) clip.fadeIn = toMicros(c.at("fadeIn"));
                if (c.contains("fadeOut")) clip.fadeOut = toMicros(c.at("fadeOut"));
                clip.denoise = std::clamp(c.value("denoise", 0.0), 0.0, 1.0);
                clip.clarity = std::clamp(c.value("clarity", 0.0), 0.0, 1.0);
                clip.speed = std::clamp(c.value("speed", 1.0), kMinSpeed, kMaxSpeed);
                clip.freeze = clip.plugin.empty() && c.value("freeze", false);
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

namespace {

// Puts `d` of time in at `at` on every track: what starts there or later moves later; callouts, captions and
// zooms showing there stay up longer; media clips playing there are split, with a freeze frame of the picture
// between the parts when `holdPictures` (video clips on video tracks), else a gap. Markers there or later move
// too. Returns the id of the freeze frame made on `holdOn`, if any.
std::string insertTime(Project& p, Micros at, Micros d, bool holdPictures, const Track* holdOn)
{
    const auto showsVideo = [&p](const Clip& c) {
        const Media* m = c.plugin.empty() ? p.findMedia(c.media) : nullptr;
        return m != nullptr && m->video;
    };
    std::string frozen;
    for (Track& t : p.tracks) {
        std::vector<Clip> out;
        for (Clip& c : t.clips) {
            if (c.start >= at) {
                c.start += d;
                out.push_back(std::move(c));
            } else if (c.end() <= at) {
                out.push_back(std::move(c));
            } else if (!c.plugin.empty()) {
                // A callout, caption or zoom stays up; a caption's later words wait for the picture.
                if (std::vector<CaptionWord> words = captionWords(c); !words.empty()) {
                    for (CaptionWord& w : words) {
                        if (w.start >= at) {
                            w.start += d;
                            w.end += d;
                        } else if (w.end > at) {
                            w.end += d;
                        }
                    }
                    c.duration += d;
                    setCaptionWords(c, words, false);
                } else {
                    c.duration += d;
                }
                out.push_back(std::move(c));
            } else {
                // Split: the part before, a freeze frame (pictures) or nothing (sound), the rest.
                Clip right = c;
                right.id = newId(p, 'c');
                right.in = c.sourceAt(at);
                right.start = at + d;
                right.duration = c.end() - at;
                right.fadeIn = 0;
                if (right.params.is_object()) right.params.erase("transition");
                const bool picture = holdPictures && t.kind == "video" && showsVideo(c);
                Clip hold = c;
                Clip left = std::move(c);
                left.duration = at - left.start;
                left.fadeOut = 0;
                if (left.params.is_object()) left.params.erase("transitionOut");
                out.push_back(std::move(left));
                if (picture) {
                    hold.id = newId(p, 'c');
                    hold.in = right.in;
                    hold.start = at;
                    hold.duration = d;
                    hold.freeze = true;
                    hold.fadeIn = 0;
                    hold.fadeOut = 0;
                    if (hold.params.is_object()) {
                        hold.params.erase("transition");
                        hold.params.erase("transitionOut");
                    }
                    if (&t == holdOn) frozen = hold.id;
                    out.push_back(std::move(hold));
                }
                out.push_back(std::move(right));
            }
        }
        t.clips = std::move(out);
    }
    for (Marker& k : p.markers) {
        if (k.at >= at) k.at += d;
    }
    return frozen;
}

} // namespace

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
                                if (c.media == id && c.sourceEnd() > duration) {
                                    refuse("the file is " + std::to_string(toSeconds(duration)) + " s long, but clip " + c.id + " needs " +
                                           std::to_string(toSeconds(c.sourceEnd())) + " s");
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

    bus.add({"media.remove", "Take a file out of the project's media; refused while a clip uses it",
             schema(R"({"type":"object","properties":{"media":{"type":"string"}},"required":["media"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    const std::string id = a["media"].get<std::string>();
                    auto m = std::find_if(p.media.begin(), p.media.end(), [&](const Media& x) { return x.id == id; });
                    if (m == p.media.end()) refuse("no media " + id);
                    std::size_t uses = 0;
                    for (const auto& t : p.tracks)
                        for (const auto& c : t.clips)
                            if (c.media == id) ++uses;
                    if (uses > 0) refuse(id + " is used by " + std::to_string(uses) + (uses == 1 ? " clip" : " clips"));
                    Json out{{"id", m->id}, {"path", m->path}};
                    p.media.erase(m);
                    return out;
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

    bus.add({"track.set", "Rename a track, hide it (its pictures, callouts, captions or zooms are left out of the preview and "
                          "the export) or mute it (its sound is left out)",
             schema(R"({"type":"object","properties":{"track":{"type":"string"},"name":{"type":"string"},
                        "hidden":{"type":"boolean"},"muted":{"type":"boolean"}},"required":["track"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    Track& t = trackById(p, a["track"].get<std::string>());
                    if (a.contains("name")) t.name = a["name"].get<std::string>();
                    if (a.contains("hidden")) t.hidden = a["hidden"].get<bool>();
                    if (a.contains("muted")) t.muted = a["muted"].get<bool>();
                    return Json{{"id", t.id}, {"name", t.name}, {"hidden", t.hidden}, {"muted", t.muted}};
                });
                r.label = a.contains("name") ? "Rename track" : a.contains("hidden") ? (a["hidden"].get<bool>() ? "Hide track" : "Show track")
                                                                                  : (a.value("muted", false) ? "Mute track" : "Unmute track");
                return r;
            });

    bus.add({"track.close-gaps", "Close the gaps between a track's clips: each clip moves earlier to start where the one "
                                 "before it ends. The first clip stays where it is; other tracks do not move",
             schema(R"({"type":"object","properties":{"track":{"type":"string"}},"required":["track"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    Track& t = trackById(p, a["track"].get<std::string>());
                    std::vector<Clip*> order;
                    for (Clip& c : t.clips) order.push_back(&c);
                    std::stable_sort(order.begin(), order.end(), [](const Clip* x, const Clip* y) { return x->start < y->start; });
                    int moved = 0;
                    Micros before = 0; // where the track ended, so the time closed is how much earlier it ends now
                    for (const Clip* c : order) before = std::max(before, c->end());
                    Micros end = order.empty() ? 0 : order.front()->start;
                    for (Clip* c : order) {
                        if (c->start > end) {
                            c->start = end;
                            ++moved;
                        }
                        end = std::max(end, c->end());
                    }
                    if (moved == 0) refuse("this track has no gaps between its clips");
                    return Json{{"moved", moved}, {"closed", toSeconds(before - end)}};
                });
                r.label = "Close gaps";
                return r;
            });

    bus.add({"track.delete", "Delete a track and every clip on it",
             schema(R"({"type":"object","properties":{"track":{"type":"string"}},"required":["track"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    const std::string id = a["track"].get<std::string>();
                    const Track& t = trackById(p, id);
                    const auto it = std::find_if(p.tracks.begin(), p.tracks.end(), [&](const Track& x) { return &x == &t; });
                    const std::size_t clips = it->clips.size();
                    p.tracks.erase(it);
                    return Json{{"clipsDeleted", clips}};
                });
                r.label = "Delete track";
                return r;
            });

    bus.add({"track.move", "Move a track to index `to` (0 is drawn at the back), or one place `by` -1 (back) or 1 (front)",
             schema(R"({"type":"object","properties":{"track":{"type":"string"},"to":{"type":"integer","minimum":0},
                        "by":{"enum":[-1,1]}},"required":["track"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    const std::string id = a["track"].get<std::string>();
                    const Track& t = trackById(p, id);
                    const auto from = static_cast<std::size_t>(&t - p.tracks.data());
                    if (a.contains("to") == a.contains("by")) refuse("give either to or by");
                    std::int64_t to = a.contains("to") ? a["to"].get<std::int64_t>() : static_cast<std::int64_t>(from) + a["by"].get<int>();
                    to = std::clamp<std::int64_t>(to, 0, static_cast<std::int64_t>(p.tracks.size()) - 1);
                    if (static_cast<std::size_t>(to) == from) refuse("the track is already there");
                    Track moving = std::move(p.tracks[from]);
                    p.tracks.erase(p.tracks.begin() + static_cast<std::ptrdiff_t>(from));
                    p.tracks.insert(p.tracks.begin() + static_cast<std::ptrdiff_t>(to), std::move(moving));
                    return Json{{"id", p.tracks[static_cast<std::size_t>(to)].id}, {"index", to}};
                });
                r.label = "Move track";
                return r;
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

    bus.add({"clip.duplicate", "Duplicate clip: a copy with everything the clip has (its keyframes, sound, callout text ...), "
                               "starting where the clip ends unless `start` says otherwise, on the same track unless `track` does",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"start":{"type":"number","minimum":0},
                        "track":{"type":"string"}},"required":["clip"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    const ClipRef ref = clipById(p, a["clip"].get<std::string>());
                    Clip c = ref.clip();
                    Track& to = a.contains("track") ? trackById(p, a["track"].get<std::string>()) : *ref.track;
                    c.start = a.contains("start") ? toMicros(a["start"]) : c.end();
                    c.id = newId(p, 'c');
                    Json out = clipJson(c);
                    place(to, std::move(c));
                    return out;
                });
                r.label = "Duplicate clip";
                return r;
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
                        if (c.in + c.sourceSpan(shift) < 0) refuse("the media starts " + std::to_string(toSeconds(c.in)) + " s before this clip's start");
                        if (c.duration - shift < kMinClip) refuse("trim would leave less than 1 ms");
                        c.in += c.sourceSpan(shift);
                        c.start = to;
                        c.duration -= shift;
                    } else {
                        const Micros duration = to - c.start;
                        if (duration < kMinClip) refuse("trim would leave less than 1 ms");
                        if (c.in + c.sourceSpan(duration) > m.duration) {
                            refuse("the media ends at " + std::to_string(toSeconds(c.start + static_cast<Micros>(std::llround(static_cast<double>(m.duration - c.in) / c.speed)))) + " s");
                        }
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
                    second.in = first.sourceAt(at);
                    second.duration = first.end() - at;
                    second.fadeIn = 0;
                    if (second.params.is_object()) second.params.erase("transition"); // it stays at the clip's start
                    if (first.params.is_object()) first.params.erase("transitionOut"); // and this one at its end
                    // A caption's timed words go with the half they are spoken in.
                    if (const std::vector<CaptionWord> words = captionWords(first); !words.empty()) {
                        std::vector<CaptionWord> left, right;
                        for (const CaptionWord& w : words) (w.start < at ? left : right).push_back(w);
                        if (!left.empty() && !right.empty()) {
                            setCaptionWords(second, right);
                            setCaptionWords(first, left);
                        }
                    }
                    first.duration = at - first.start;
                    first.fadeOut = 0;
                    Json out = {{"left", first.id}, {"right", second.id}};
                    place(*ref.track, std::move(second));
                    return out;
                });
            });

    bus.add({"clip.delete", "Delete clip; with ripple, the clips after it on its track move earlier to close the gap",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"ripple":{"type":"boolean","default":false}},
                        "required":["clip"],"additionalProperties":false})")},
            [&p](const Json& a) {
                const bool ripple = a.value("ripple", false);
                CommandResult r = changing(p, [&] {
                    const ClipRef ref = clipById(p, a["clip"].get<std::string>());
                    const Micros end = ref.track->clips[ref.index].end();
                    const Micros length = ref.track->clips[ref.index].duration;
                    ref.track->clips.erase(ref.track->clips.begin() + static_cast<std::ptrdiff_t>(ref.index));
                    int moved = 0;
                    if (ripple) {
                        for (Clip& c : ref.track->clips) {
                            if (c.start < end) continue;
                            c.start -= length;
                            ++moved;
                        }
                    }
                    return Json{{"moved", moved}};
                });
                if (ripple) r.label = "Ripple delete clip";
                return r;
            });

    bus.add({"timeline.cut",
             "Cut a stretch of time out of the whole timeline and close the gap: on every track (video, sound, callouts, "
             "zooms, captions) what lies between from and to is removed and everything after moves earlier. Cutting "
             "out a caption's time is how to edit by transcript",
             schema(R"({"type":"object","properties":{"from":{"type":"number","minimum":0},"to":{"type":"number","minimum":0}},
                        "required":["from","to"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    const Micros from = toMicros(a["from"]);
                    const Micros to = toMicros(a["to"]);
                    if (to - from < kMinClip) refuse("to must be after from");
                    const Micros gap = to - from;
                    int cut = 0;
                    for (auto& track : p.tracks) {
                        std::vector<Clip> kept;
                        for (Clip& c : track.clips) {
                            if (c.end() <= from) {
                                kept.push_back(std::move(c));
                                continue;
                            }
                            if (c.start >= to) {
                                c.start -= gap;
                                kept.push_back(std::move(c));
                                continue;
                            }
                            ++cut;
                            // A caption with timed words stays one caption: the words spoken in the cut go, the
                            // rest close up, and its text follows. With no word left, it goes.
                            if (std::vector<CaptionWord> words = captionWords(c); !words.empty()) {
                                std::vector<CaptionWord> keep;
                                for (CaptionWord& w : words) {
                                    if (w.end <= from) {
                                        keep.push_back(std::move(w));
                                    } else if (w.start >= to) {
                                        w.start -= gap;
                                        w.end -= gap;
                                        keep.push_back(std::move(w));
                                    }
                                }
                                const Micros start = std::min(c.start, from);
                                const Micros end = c.end() > to ? c.end() - gap : std::min(c.end(), from);
                                if (keep.empty() || end - start < kMinClip) continue;
                                c.start = start;
                                c.duration = end - start;
                                setCaptionWords(c, keep);
                                kept.push_back(std::move(c));
                                continue;
                            }
                            const bool hasLeft = from - c.start >= kMinClip;
                            const bool hasRight = c.end() - to >= kMinClip;
                            if (hasRight) {
                                Clip right = c;
                                if (hasLeft) right.id = newId(p, 'c');
                                right.in = c.sourceAt(to);
                                right.start = from;
                                right.duration = c.end() - to;
                                right.fadeIn = 0;
                                if (right.params.is_object()) right.params.erase("transition");
                                if (hasLeft) {
                                    Clip left = std::move(c);
                                    left.duration = from - left.start;
                                    left.fadeOut = 0;
                                    if (left.params.is_object()) left.params.erase("transitionOut");
                                    kept.push_back(std::move(left));
                                }
                                kept.push_back(std::move(right));
                            } else if (hasLeft) {
                                c.duration = from - c.start;
                                c.fadeOut = 0;
                                if (c.params.is_object()) c.params.erase("transitionOut");
                                kept.push_back(std::move(c));
                            }
                        }
                        track.clips = std::move(kept);
                    }
                    // Markers in the cut land where it was; later ones move with the clips.
                    for (Marker& k : p.markers) {
                        if (k.at >= to) k.at -= gap;
                        else if (k.at > from) k.at = from;
                    }
                    return Json{{"removed", toSeconds(gap)}, {"clipsCut", cut}};
                });
            });

    bus.add({"timeline.insert",
             "Put time into the whole timeline at `at`: on every track what starts there or later moves later by "
             "`duration`; video and sound playing there are split around a gap, and callouts, captions and zooms "
             "showing there stay up longer. Markers there or later move too. The opposite of timeline.cut",
             schema(R"({"type":"object","properties":{"at":{"type":"number","minimum":0},
                        "duration":{"type":"number","minimum":0.01,"maximum":3600}},
                        "required":["at","duration"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    const Micros at = toMicros(a["at"]);
                    const Micros d = toMicros(a["duration"]);
                    if (at >= p.duration()) refuse("at is past the end of the timeline: there is nothing to move");
                    insertTime(p, at, d, false, nullptr);
                    return Json{{"inserted", toSeconds(d)}};
                });
                r.label = "Insert time";
                return r;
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

    bus.add({"annotation.add",
             "Add an annotation on an overlay track: a step number (a numbered circle), a highlight (dims all but a rectangle), "
             "an arrow, a blur, a callout, a title card or a lower third (a name and a line under it). params are in 1920x1080 canvas pixels; leave any out for the plugin's default",
             schema(R"({"type":"object","properties":{"kind":{"type":"string","enum":["step","highlight","arrow","blur","callout","title","lower-third"]},
                        "start":{"type":"number","minimum":0},"duration":{"type":"number","minimum":0.001,"default":3},
                        "track":{"type":"string"},"params":{"type":"object"}},"required":["kind","start"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    const std::string kindName = a["kind"].get<std::string>();
                    const AnnotationKind& kind = annotationKind(kindName);
                    Clip c;
                    c.plugin = kind.plugin;
                    c.params = annotationParams(kind, a.value("params", Json::object()));
                    if (c.plugin == "callout" && !c.params.contains("text")) c.params["text"] = "Note";
                    if (c.plugin == "step" && !c.params.contains("number")) {
                        // The next number: one more than the step numbers already in the project.
                        int steps = 0;
                        for (const auto& t : p.tracks)
                            for (const auto& other : t.clips) steps += other.plugin == "step" ? 1 : 0;
                        c.params["number"] = std::to_string(steps + 1);
                    }
                    c.start = toMicros(a["start"]);
                    c.duration = toMicros(a.value("duration", Json(3.0)));
                    Track& t = a.contains("track") ? trackById(p, a["track"].get<std::string>()) : overlayTrack(p, c.start, c.end());
                    c.id = newId(p, 'c');
                    Json out = clipJson(c);
                    out["track"] = t.id;
                    place(t, std::move(c));
                    return out;
                });
            });

    bus.add({"overlay.add",
             "Add a clip of any plugin (a built-in one or one added with plugins.install) on an overlay track. params go "
             "to the plugin as they are; the plugin's manifest supplies defaults for the rest",
             schema(R"({"type":"object","properties":{"plugin":{"type":"string","minLength":1,"maxLength":64},
                        "start":{"type":"number","minimum":0},"duration":{"type":"number","minimum":0.001,"default":3},
                        "track":{"type":"string"},"params":{"type":"object"}},"required":["plugin","start"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    const std::string plugin = a["plugin"].get<std::string>();
                    if (plugin.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos)
                        refuse("a plugin name has only letters, digits, - and _");
                    if (plugin == "zoom" || plugin == "caption") refuse(plugin + " has its own commands");
                    Clip c;
                    c.plugin = plugin;
                    c.params = a.value("params", Json::object());
                    if (c.params.dump().size() > 16384) refuse("params are too large");
                    c.start = toMicros(a["start"]);
                    c.duration = toMicros(a.value("duration", Json(3.0)));
                    Track& t = a.contains("track") ? trackById(p, a["track"].get<std::string>()) : overlayTrack(p, c.start, c.end());
                    c.id = newId(p, 'c');
                    Json out = clipJson(c);
                    out["track"] = t.id;
                    place(t, std::move(c));
                    return out;
                });
            });

    bus.add({"annotation.set", "Change an annotation's params (any step number, highlight, arrow or callout); the rest stay as they are",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"params":{"type":"object"}},
                        "required":["clip","params"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (c.plugin.empty() || c.plugin == "zoom" || c.plugin == "caption") refuse(c.id + " is not an annotation");
                    c.params.update(annotationParams(annotationKind(c.plugin), a["params"]));
                    return clipJson(c);
                });
            });

    bus.add({"clip.set-speed",
             "Play a media clip faster or slower: speed 2 plays it twice as fast, so it takes half as long on the "
             "timeline. It keeps its start and the part of the media it shows; the clips after it on its track move "
             "by the change in length, so they stay where they were relative to it",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"speed":{"type":"number","minimum":0.25,"maximum":16}},
                        "required":["clip","speed"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    const ClipRef ref = clipById(p, a["clip"].get<std::string>());
                    Clip& c = ref.clip();
                    if (!c.plugin.empty()) refuse(c.id + " is not a media clip");
                    if (c.freeze) refuse(c.id + " is a freeze frame: it has no speed");
                    const double speed = a["speed"].get<double>();
                    const Micros source = c.sourceSpan(c.duration);
                    const Micros oldEnd = c.end();
                    const Micros duration = std::max<Micros>(kMinClip, static_cast<Micros>(std::llround(static_cast<double>(source) / speed)));
                    const Micros change = duration - c.duration;
                    c.speed = speed;
                    c.duration = duration;
                    // Fades and transitions are timeline lengths: keep them inside the clip.
                    c.fadeIn = std::min(c.fadeIn, duration);
                    c.fadeOut = std::min(c.fadeOut, duration);
                    for (std::size_t i = ref.index + 1; i < ref.track->clips.size(); ++i) {
                        if (ref.track->clips[i].start >= oldEnd) ref.track->clips[i].start += change;
                    }
                    return clipJson(ref.track->clips[ref.index]);
                });
            });

    bus.add({"clip.freeze",
             "Hold the picture of a video clip at `at` for `duration` seconds: time is put in at `at` on every track. "
             "Video clips playing there are split around a freeze frame of their picture; sound playing there is split "
             "around silence; callouts, captions and zooms showing there stay up longer; everything later moves later",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"at":{"type":"number","minimum":0},
                        "duration":{"type":"number","minimum":0.1,"maximum":60,"default":2}},
                        "required":["clip","at"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    const ClipRef ref = clipById(p, a["clip"].get<std::string>());
                    const Clip& target = ref.clip();
                    const Micros at = toMicros(a["at"]);
                    const Micros d = toMicros(a.value("duration", Json(2.0)));
                    const auto showsVideo = [&p](const Clip& c) {
                        const Media* m = c.plugin.empty() ? p.findMedia(c.media) : nullptr;
                        return m != nullptr && m->video;
                    };
                    if (!showsVideo(target)) refuse(target.id + " has no picture to freeze");
                    if (at <= target.start || at >= target.end()) refuse("at must be inside the clip, after its start");
                    const std::string frozen = insertTime(p, at, d, true, ref.track);
                    return Json{{"freeze", frozen}, {"duration", toSeconds(d)}};
                });
                r.label = "Freeze frame";
                return r;
            });

    bus.add({"clip.set-audio", "Change a clip's volume (1 as recorded, 0 silent, up to 4), its fade in and fade out (seconds) or its noise removal (0 off, up to 1)",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"volume":{"type":"number","minimum":0,"maximum":4},
                        "fadeIn":{"type":"number","minimum":0},"fadeOut":{"type":"number","minimum":0},
                        "denoise":{"type":"number","minimum":0,"maximum":1},"duck":{"type":"boolean"},
                        "clarity":{"type":"number","minimum":0,"maximum":1}},
                        "required":["clip"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (!c.plugin.empty()) refuse(c.id + " has no sound (it is a " + c.plugin + ")");
                    const Micros fadeIn = a.contains("fadeIn") ? toMicros(a["fadeIn"]) : c.fadeIn;
                    const Micros fadeOut = a.contains("fadeOut") ? toMicros(a["fadeOut"]) : c.fadeOut;
                    if (fadeIn + fadeOut > c.duration) refuse("the fades are longer than the clip (" + std::to_string(toSeconds(c.duration)) + " s)");
                    if (a.contains("volume")) c.volume = a["volume"].get<double>();
                    if (a.contains("denoise")) c.denoise = a["denoise"].get<double>();
                    if (a.contains("clarity")) c.clarity = a["clarity"].get<double>();
                    if (a.contains("duck")) c.duck = a["duck"].get<bool>();
                    c.fadeIn = fadeIn;
                    c.fadeOut = fadeOut;
                    return clipJson(c);
                });
            });

    bus.add({"clip.separate-audio",
             "Put a video clip's sound on an audio track of its own, as a clip at the same time that can be moved, trimmed "
             "and changed on its own; the video clip goes silent. The sound goes on the first audio track free there, or a "
             "new one",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"}},"required":["clip"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    const std::string id = a["clip"].get<std::string>();
                    const ClipRef ref = clipById(p, id);
                    if (ref.track->kind != "video") refuse(id + " is not on a video track");
                    Clip& video = ref.clip();
                    const Media& m = mediaFor(p, video);
                    if (!m.audio) refuse(id + " has no sound");
                    if (video.volume == 0) refuse(id + " is silent: its sound may already be on its own track");
                    Clip sound = video;
                    sound.id = newId(p, 'c');
                    sound.params = Json::object(); // keyframes, cursor and transitions are the picture's
                    const std::string trackName = ref.track->name;
                    video.volume = 0;
                    video.fadeIn = 0;
                    video.fadeOut = 0;
                    video.denoise = 0;
                    video.clarity = 0;
                    Track* target = nullptr;
                    for (auto& t : p.tracks) {
                        if (t.kind != "audio") continue;
                        const bool free = std::none_of(t.clips.begin(), t.clips.end(),
                                                       [&](const Clip& c) { return sound.start < c.end() && c.start < sound.end(); });
                        if (free) {
                            target = &t;
                            break;
                        }
                    }
                    if (target == nullptr) {
                        Track t;
                        t.id = newId(p, 't');
                        t.kind = "audio";
                        t.name = trackName.empty() ? "Sound" : trackName + " sound";
                        p.tracks.push_back(std::move(t));
                        target = &p.tracks.back();
                    }
                    const Json out = {{"clip", sound.id}, {"track", target->id}};
                    place(*target, std::move(sound));
                    return out;
                });
                r.label = "Separate audio";
                return r;
            });

    bus.add({"clip.set-keyframe",
             "Set a keyframe on a video clip at timeline time `at`: where its picture is (x, y: canvas pixels its centre moves), "
             "its scale, opacity and rotation (degrees). Values not given are what the clip shows there now; a keyframe "
             "already at that time is changed. Between keyframes the picture eases from one to the next; `ease` says how it "
             "leaves this one (smooth, linear or hold)",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"at":{"type":"number","minimum":0},
                        "x":{"type":"number","minimum":-3840,"maximum":3840},"y":{"type":"number","minimum":-2160,"maximum":2160},
                        "scale":{"type":"number","minimum":0.05,"maximum":10},"opacity":{"type":"number","minimum":0,"maximum":1},
                        "rotation":{"type":"number","minimum":-360,"maximum":360},"ease":{"enum":["smooth","linear","hold"]}},
                        "required":["clip","at"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (!c.plugin.empty()) refuse(c.id + " is a " + c.plugin + ", not a video clip");
                    const Micros at = toMicros(a["at"]);
                    if (at < c.start || at > c.end()) refuse("the keyframe must be inside the clip (" + std::to_string(toSeconds(c.start)) + " s to " +
                                                             std::to_string(toSeconds(c.end())) + " s)");
                    const Micros source = c.sourceAt(at);
                    std::vector<Keyframe> keys = keyframesOf(c);
                    auto same = std::find_if(keys.begin(), keys.end(), [source](const Keyframe& k) { return std::llabs(k.at - source) < kKeyframeSnap; });
                    Keyframe k{source, motionAt(keys, source)};
                    if (same != keys.end()) {
                        k = *same;
                        keys.erase(same);
                    }
                    if (a.contains("x")) k.motion.x = a["x"].get<double>();
                    if (a.contains("y")) k.motion.y = a["y"].get<double>();
                    if (a.contains("scale")) k.motion.scale = a["scale"].get<double>();
                    if (a.contains("opacity")) k.motion.opacity = a["opacity"].get<double>();
                    if (a.contains("rotation")) k.motion.rotation = a["rotation"].get<double>();
                    if (a.contains("ease")) k.ease = easeFrom(a["ease"].get<std::string>());
                    keys.push_back(k);
                    setKeyframes(c, std::move(keys));
                    return clipJson(c);
                });
            });

    bus.add({"clip.motion-preset",
             "Give a video clip a ready-made motion over its whole length, replacing its keyframes: zoom-in or zoom-out "
             "(slowly closer or further), pan-left or pan-right (drift across a slightly enlarged picture). `amount` is how "
             "far (0.15 = 15% larger at the close end)",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},
                        "preset":{"enum":["zoom-in","zoom-out","pan-left","pan-right"]},
                        "amount":{"type":"number","minimum":0.02,"maximum":1}},
                        "required":["clip","preset"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (!c.plugin.empty()) refuse(c.id + " is a " + c.plugin + ", not a video clip");
                    const std::string preset = a["preset"].get<std::string>();
                    const double amount = a.value("amount", 0.15);
                    Motion from;
                    Motion to;
                    if (preset == "zoom-in") {
                        to.scale = 1 + amount;
                    } else if (preset == "zoom-out") {
                        from.scale = 1 + amount;
                    } else {
                        // Enlarged so the picture's edges stay outside the frame while it drifts by half the extra width.
                        const double drift = kCanvasWidth * amount / 2;
                        from.scale = to.scale = 1 + amount;
                        from.x = preset == "pan-left" ? drift : -drift;
                        to.x = -from.x;
                    }
                    setKeyframes(c, {Keyframe{c.in, from}, Keyframe{c.sourceEnd(), to}});
                    return clipJson(c);
                });
            });

    bus.add({"clip.set-crop",
             "Cut away the edges of a video clip's picture: `left`, `top`, `right` and `bottom` are fractions of its width "
             "and height (0 to 0.9 each, leaving at least 0.05). What is left stays where it was; all four 0 removes the crop",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},
                        "left":{"type":"number","minimum":0,"maximum":0.9},"top":{"type":"number","minimum":0,"maximum":0.9},
                        "right":{"type":"number","minimum":0,"maximum":0.9},"bottom":{"type":"number","minimum":0,"maximum":0.9}},
                        "required":["clip"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (!c.plugin.empty()) refuse(c.id + " is a " + c.plugin + ", not a video clip");
                    Crop crop = cropOf(c.params);
                    crop.left = a.value("left", crop.left);
                    crop.top = a.value("top", crop.top);
                    crop.right = a.value("right", crop.right);
                    crop.bottom = a.value("bottom", crop.bottom);
                    if (!crop.valid()) refuse("the crop leaves less than 5% of the picture");
                    if (!c.params.is_object()) c.params = Json::object();
                    if (crop.none()) {
                        c.params.erase("crop");
                    } else {
                        c.params["crop"] = Json::array({crop.left, crop.top, crop.right, crop.bottom});
                    }
                    return clipJson(c);
                });
                r.label = "Crop clip";
                return r;
            });

    bus.add({"clip.set-flip",
             "Turn a video clip's picture over: `horizontal` mirrors it left to right (a webcam as in a mirror), "
             "`vertical` turns it upside down. Only the ones given change; both false removes the flip",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"horizontal":{"type":"boolean"},
                        "vertical":{"type":"boolean"}},"required":["clip"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (!c.plugin.empty()) refuse(c.id + " is a " + c.plugin + ", not a video clip");
                    if (!c.params.is_object()) c.params = Json::object();
                    const Crop now = cropOf(c.params);
                    const bool h = a.value("horizontal", now.flipH), v = a.value("vertical", now.flipV);
                    if (!h && !v) {
                        c.params.erase("flip");
                    } else {
                        c.params["flip"] = std::string(h ? "h" : "") + (v ? "v" : "");
                    }
                    return clipJson(c);
                });
                r.label = "Flip clip";
                return r;
            });

    bus.add({"clip.set-shape",
             "Draw a video clip's picture as it is (rect), with rounded corners (rounded), or as a circle cut from the "
             "middle of what its crop leaves (circle: a webcam bubble)",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"shape":{"enum":["rect","rounded","circle"]}},
                        "required":["clip","shape"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (!c.plugin.empty()) refuse(c.id + " is a " + c.plugin + ", not a video clip");
                    if (!c.params.is_object()) c.params = Json::object();
                    const std::string shape = a["shape"].get<std::string>();
                    if (shape == "rect") {
                        c.params.erase("shape");
                    } else {
                        c.params["shape"] = shape;
                    }
                    return clipJson(c);
                });
                r.label = "Change clip shape";
                return r;
            });

    bus.add({"clip.set-border",
             "Draw a line just inside the edge of a video clip's picture, following its shape (a ring round a webcam "
             "bubble): width is a fraction of the picture's shorter side (0 for none, up to 0.1), color is #rrggbb",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"width":{"type":"number","minimum":0,"maximum":0.1},
                        "color":{"type":"string","pattern":"^#[0-9A-Fa-f]{6}$","default":"#ffffff"}},
                        "required":["clip","width"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (!c.plugin.empty()) refuse(c.id + " is a " + c.plugin + ", not a video clip");
                    if (!c.params.is_object()) c.params = Json::object();
                    const double width = a["width"].get<double>();
                    const std::string color = a.value("color", std::string("#ffffff"));
                    std::array<float, 3> rgb{};
                    if (!parseHexColor(color, rgb)) refuse("color must be #rrggbb");
                    if (width <= 0) {
                        c.params.erase("border");
                    } else {
                        c.params["border"] = {{"width", width}, {"color", color}};
                    }
                    return clipJson(c);
                });
                r.label = "Change clip border";
                return r;
            });

    bus.add({"clip.set-key",
             "Take a colour out of a video clip's picture (a green screen behind a webcam): pixels near `color` in hue, "
             "however bright or dark, become see-through, so the tracks below show; greys stay. `tolerance` is how near "
             "counts (distance between hue directions, 0 to 2; 0.4, about 23 degrees), `softness` how wide the edge is "
             "(0.15). color none turns it off",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},
                        "color":{"type":"string","pattern":"^(#[0-9A-Fa-f]{6}|none)$"},
                        "tolerance":{"type":"number","minimum":0.01,"maximum":2},"softness":{"type":"number","minimum":0,"maximum":2}},
                        "required":["clip","color"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (!c.plugin.empty()) refuse(c.id + " is a " + c.plugin + ", not a video clip");
                    if (!c.params.is_object()) c.params = Json::object();
                    const std::string color = a["color"].get<std::string>();
                    if (color == "none") {
                        c.params.erase("key");
                    } else {
                        c.params["key"] = {{"color", color},
                                           {"tolerance", a.value("tolerance", kDefaultKeyTolerance)},
                                           {"softness", a.value("softness", kDefaultKeySoftness)}};
                    }
                    return clipJson(c);
                });
                r.label = "Change clip key";
                return r;
            });

    bus.add({"clip.set-color",
             "Adjust the colour of a video clip's picture: `brightness`, `contrast` and `saturation`, each -1 to 1, 0 as "
             "recorded (saturation -1 is black and white). Only the ones given change; all three 0 removes the adjustment",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},
                        "brightness":{"type":"number","minimum":-1,"maximum":1},"contrast":{"type":"number","minimum":-1,"maximum":1},
                        "saturation":{"type":"number","minimum":-1,"maximum":1}},
                        "required":["clip"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    if (!c.plugin.empty()) refuse(c.id + " is a " + c.plugin + ", not a video clip");
                    if (!c.params.is_object()) c.params = Json::object();
                    ColorAdjust adj = adjustOf(c.params);
                    adj.brightness = a.value("brightness", adj.brightness);
                    adj.contrast = a.value("contrast", adj.contrast);
                    adj.saturation = a.value("saturation", adj.saturation);
                    if (adj.none()) {
                        c.params.erase("adjust");
                    } else {
                        c.params["adjust"] = {{"brightness", adj.brightness}, {"contrast", adj.contrast}, {"saturation", adj.saturation}};
                    }
                    return clipJson(c);
                });
                r.label = "Adjust clip colour";
                return r;
            });

    bus.add({"clip.delete-keyframe", "Remove a video clip's keyframe at timeline time `at`; with `all`, every keyframe of the clip",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"at":{"type":"number","minimum":0},"all":{"type":"boolean"}},
                        "required":["clip"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Clip& c = clipById(p, a["clip"].get<std::string>()).clip();
                    std::vector<Keyframe> keys = keyframesOf(c);
                    if (keys.empty()) refuse(c.id + " has no keyframes");
                    if (a.value("all", false)) {
                        keys.clear();
                    } else {
                        if (!a.contains("at")) refuse("give at, or all");
                        const Micros source = c.sourceAt(toMicros(a["at"]));
                        const auto it = std::find_if(keys.begin(), keys.end(), [source](const Keyframe& k) { return std::llabs(k.at - source) < kKeyframeSnap; });
                        if (it == keys.end()) refuse("no keyframe at " + std::to_string(toSeconds(toMicros(a["at"]))) + " s");
                        keys.erase(it);
                    }
                    setKeyframes(c, std::move(keys));
                    return clipJson(c);
                });
            });

    bus.add({"clip.set-cursor", "Change how a recording's cursor is drawn: shown, its size (1 as recorded), smoothing (seconds averaged, 0 off), click rings, a highlight behind the pointer, a click sound in the mix at each click, and a spotlight (the picture dimmed but round the pointer)",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},"show":{"type":"boolean"},
                        "scale":{"type":"number","minimum":0.25,"maximum":8},"smooth":{"type":"number","minimum":0,"maximum":1},
                        "clickRings":{"type":"boolean"},"highlight":{"type":"boolean"},"clickSound":{"type":"boolean"},
                        "spotlight":{"type":"boolean"}},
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
                    if (a.contains("highlight")) c.params["cursorHighlight"] = a["highlight"];
                    if (a.contains("clickSound")) c.params["clickSound"] = a["clickSound"];
                    if (a.contains("spotlight")) c.params["cursorSpotlight"] = a["spotlight"];
                    return clipJson(c);
                });
            });

    bus.add({"clip.set-transition", "Set the transition at a video clip's start: from the clip before it when they touch, else from what is below (none removes it)",
             schema(R"({"type":"object","properties":{"clip":{"type":"string"},
                        "type":{"enum":["none","dissolve","fade","slide","push","zoom"]},
                        "duration":{"type":"number","minimum":0.1,"maximum":5,"default":0.5},
                        "at":{"enum":["start","end"],"default":"start"}},
                        "required":["clip","type"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    const ClipRef ref = clipById(p, a["clip"].get<std::string>());
                    Clip& c = ref.clip();
                    if (ref.track->kind != "video" || !c.plugin.empty()) refuse(c.id + " is not a video clip: only video clips have transitions");
                    if (!c.params.is_object()) c.params = Json::object();
                    const std::string type = a["type"].get<std::string>();
                    const char* key = a.value("at", std::string("start")) == "end" ? "transitionOut" : "transition";
                    if (type == "none") {
                        c.params.erase(key);
                    } else {
                        const double seconds = a.value("duration", 0.5);
                        if (toMicros(Json(seconds)) > c.duration) refuse("the transition is longer than " + c.id);
                        c.params[key] = {{"type", type}, {"duration", seconds}};
                    }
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
                    c.params.erase("words"); // typed text no longer matches the timed words
                    return clipJson(c);
                });
            });

    bus.add({"captions.import", "Add captions from SubRip (.srt) text, or as a list with each word's time (from a transcript), "
                                "shifted by `offset` seconds; with `replace`, the old captions go first",
             schema(R"({"type":"object","properties":{"srt":{"type":"string"},"offset":{"type":"number","default":0},
                        "captions":{"type":"array","items":{"type":"object","properties":{
                            "start":{"type":"number","minimum":0},"end":{"type":"number","minimum":0},"text":{"type":"string","minLength":1},
                            "words":{"type":"array","items":{"type":"object","properties":{"start":{"type":"number"},"end":{"type":"number"},
                                "text":{"type":"string"}},"required":["start","end","text"]}}},
                            "required":["start","end","text"]}},
                        "replace":{"type":"boolean","default":false}},
                        "additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    std::vector<Caption> captions;
                    if (a.contains("srt") == a.contains("captions")) refuse("give srt or captions");
                    if (a.contains("srt")) {
                        try {
                            captions = parseSrt(a["srt"].get<std::string>());
                        } catch (const std::invalid_argument& e) {
                            refuse(e.what());
                        }
                    }
                    for (const Json& j : a.value("captions", Json::array())) {
                        Caption k{toMicros(j["start"]), toMicros(j["end"]), j["text"].get<std::string>(), {}};
                        if (k.end <= k.start) refuse("a caption ends before it starts");
                        for (const Json& w : j.value("words", Json::array())) {
                            k.words.push_back({toMicros(w["start"]), toMicros(w["end"]), w["text"].get<std::string>()});
                        }
                        captions.push_back(std::move(k));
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
                        if (!k.words.empty()) {
                            std::vector<CaptionWord> words = k.words;
                            for (CaptionWord& w : words) {
                                w.start = std::clamp(w.start + offset, c.start, c.end());
                                w.end = std::clamp(w.end + offset, w.start, c.end());
                            }
                            setCaptionWords(c, words, false);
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

    bus.add({"project.set-look",
             "Set the look of the whole video: padding (each side, 0 to 0.3 of the frame) puts the picture on a "
             "background (a preset: midnight, ocean, sunset, forest, graphite, paper; or #rrggbb), with rounded "
             "corners (radius, canvas pixels) and a shadow. Only the params given change; padding 0 and radius 0 "
             "leave the picture full frame. Captions: captionSize (24 to 96), captionPosition (bottom or top), captionBox "
             "(a dark box behind them, else a shadow) and captionColor (#rrggbb)",
             schema(R"({"type":"object","properties":{"padding":{"type":"number","minimum":0,"maximum":0.3},
                        "radius":{"type":"number","minimum":0,"maximum":200},"shadow":{"type":"boolean"},
                        "background":{"type":"string"},"captionSize":{"type":"number","minimum":24,"maximum":96},
                        "captionPosition":{"enum":["bottom","top"]},"captionBox":{"type":"boolean"},"captionColor":{"type":"string"}},
                        "additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    if (a.contains("background")) {
                        const std::string bg = a["background"].get<std::string>();
                        bool known = bg.size() == 7 && bg[0] == '#' && bg.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos;
                        for (const auto& preset : backgroundPresets()) known = known || bg == preset.name;
                        if (!known) refuse("no background called \"" + bg + "\" (a preset such as midnight, or #rrggbb)");
                    }
                    if (a.contains("captionColor")) {
                        const std::string c = a["captionColor"].get<std::string>();
                        if (c.size() != 7 || c[0] != '#' || c.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos) {
                            refuse("captionColor is #rrggbb");
                        }
                    }
                    for (const auto& [name, value] : a.items()) p.look[name] = value;
                    return p.look;
                });
            });

    bus.add({"project.set-canvas",
             "Set the project's frame: its size in pixels (what Export makes by default) and so the part of the 1920x1080 "
             "canvas that is the picture. Another shape than 16:9 takes the part of the canvas it covers, placed by focusX "
             "and focusY (0 to 1, the middle by default); the rest is pasteboard, not exported. Only the params given change",
             schema(R"({"type":"object","properties":{"width":{"type":"integer","minimum":16,"maximum":7680},
                        "height":{"type":"integer","minimum":16,"maximum":4320},
                        "focusX":{"type":"number","minimum":0,"maximum":1},"focusY":{"type":"number","minimum":0,"maximum":1}},
                        "additionalProperties":false})")},
            [&p](const Json& a) {
                auto r = changing(p, [&] {
                    p.canvas.width = a.value("width", p.canvas.width);
                    p.canvas.height = a.value("height", p.canvas.height);
                    p.canvas.focusX = a.value("focusX", p.canvas.focusX);
                    p.canvas.focusY = a.value("focusY", p.canvas.focusY);
                    const Canvas::Rect f = p.canvas.frame();
                    return Json{{"width", p.canvas.width}, {"height", p.canvas.height}, {"focusX", p.canvas.focusX},
                                {"focusY", p.canvas.focusY}, {"frame", {{"x", f.x}, {"y", f.y}, {"width", f.w}, {"height", f.h}}}};
                });
                r.label = "Change canvas";
                return r;
            });

    bus.add({"marker.add", "Add a marker: a named point in time to jump to, exported as a chapter",
             schema(R"({"type":"object","properties":{"at":{"type":"number","minimum":0},"label":{"type":"string","default":""}},
                        "required":["at"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    Marker k{newId(p, 'k'), toMicros(a["at"]), a["label"].get<std::string>()};
                    p.markers.push_back(k);
                    sortMarkers(p);
                    return markerJson(k);
                });
            });

    bus.add({"marker.set", "Rename or move a marker",
             schema(R"({"type":"object","properties":{"marker":{"type":"string"},"at":{"type":"number","minimum":0},
                        "label":{"type":"string"}},"required":["marker"],"additionalProperties":false})")},
            [&p](const Json& a) {
                CommandResult r = changing(p, [&] {
                    const std::string id = a["marker"].get<std::string>();
                    Marker& k = markerById(p, id);
                    if (a.contains("at")) k.at = toMicros(a["at"]);
                    if (a.contains("label")) k.label = a["label"].get<std::string>();
                    const Marker copy = k;
                    sortMarkers(p);
                    return markerJson(copy);
                });
                r.label = a.contains("at") ? "Move marker" : "Rename marker";
                return r;
            });

    bus.add({"marker.delete", "Delete a marker",
             schema(R"({"type":"object","properties":{"marker":{"type":"string"}},"required":["marker"],"additionalProperties":false})")},
            [&p](const Json& a) {
                return changing(p, [&] {
                    const std::string id = a["marker"].get<std::string>();
                    const Marker& k = markerById(p, id);
                    p.markers.erase(p.markers.begin() + (&k - p.markers.data()));
                    return Json();
                });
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
