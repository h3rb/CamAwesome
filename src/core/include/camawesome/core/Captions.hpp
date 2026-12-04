// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "camawesome/core/Timeline.hpp"

#include <algorithm>
#include <cstdio>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace camawesome::core {

// Captions are clips on the caption track (plugin "caption", params {text}), drawn at the bottom of the
// frame over everything and never zoomed. They read from and write to SubRip (.srt), the format every video
// site takes.

struct Caption {
    Micros start = 0;
    Micros end = 0;
    std::string text; // lines separated by \n
};

// The captions of a project, in time order.
inline std::vector<Caption> projectCaptions(const Project& p)
{
    std::vector<Caption> out;
    for (const auto& t : p.tracks) {
        if (t.kind != "caption") continue;
        for (const auto& c : t.clips) {
            if (c.plugin != "caption") continue;
            out.push_back({c.start, c.end(), c.params.value("text", std::string())});
        }
    }
    std::sort(out.begin(), out.end(), [](const Caption& a, const Caption& b) { return a.start < b.start; });
    return out;
}

inline std::string srtTime(Micros t)
{
    if (t < 0) t = 0;
    const long long ms = (t + 500) / 1000;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld,%03lld", ms / 3'600'000, ms / 60'000 % 60, ms / 1000 % 60, ms % 1000);
    return buf;
}

inline std::string toSrt(const std::vector<Caption>& captions)
{
    std::string out;
    int n = 0;
    for (const Caption& c : captions) {
        out += std::to_string(++n) + "\n" + srtTime(c.start) + " --> " + srtTime(c.end) + "\n" + c.text + "\n\n";
    }
    return out;
}

// Parses SubRip text: numbered blocks of "hh:mm:ss,mmm --> hh:mm:ss,mmm" and lines of text, separated by
// blank lines. Accepts '.' for ',', CRLF, a byte-order mark and missing numbers. Throws std::invalid_argument
// when no block has a time line.
inline std::vector<Caption> parseSrt(const std::string& text)
{
    // "hh:mm:ss,mmm" (or '.'), after any spaces.
    const auto parseTime = [](const std::string& s, Micros& out) {
        long long parts[4] = {0, 0, 0, 0};
        const char seps[3] = {':', ':', ','};
        std::size_t i = s.find_first_not_of(" \t");
        for (int k = 0; k < 4; ++k) {
            if (i == std::string::npos || i >= s.size() || s[i] < '0' || s[i] > '9') return false;
            int digits = 0;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9' && digits < 9) {
                parts[k] = parts[k] * 10 + (s[i] - '0');
                ++i;
                ++digits;
            }
            if (k < 3) {
                if (i >= s.size() || (s[i] != seps[k] && !(k == 2 && s[i] == '.'))) return false;
                ++i;
            }
        }
        // Anything after a space (some files add positions) is ignored.
        if ((i < s.size() && s[i] != ' ' && s[i] != '\t') || parts[1] > 59 || parts[2] > 59 || parts[3] > 999) return false;
        out = ((parts[0] * 60 + parts[1]) * 60 + parts[2]) * 1'000'000 + parts[3] * 1000;
        return true;
    };
    std::vector<Caption> out;
    std::istringstream in(text);
    std::string line;
    Caption cur;
    bool inBlock = false;
    const auto flush = [&] {
        if (inBlock && cur.end > cur.start) {
            while (!cur.text.empty() && cur.text.back() == '\n') cur.text.pop_back();
            out.push_back(cur);
        }
        cur = Caption{};
        inBlock = false;
    };
    bool first = true;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (first && line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);
        first = false;
        const auto arrow = line.find("-->");
        if (arrow != std::string::npos) {
            flush();
            Micros a = 0, b = 0;
            if (parseTime(line.substr(0, arrow), a) && parseTime(line.substr(arrow + 3), b)) {
                cur.start = a;
                cur.end = b;
                inBlock = true;
            }
            continue;
        }
        if (line.find_first_not_of(" \t") == std::string::npos) {
            flush();
            continue;
        }
        if (!inBlock) continue; // the block number, or junk
        if (!cur.text.empty()) cur.text += '\n';
        cur.text += line;
    }
    flush();
    if (out.empty()) throw std::invalid_argument("no captions found (not a SubRip file?)");
    std::sort(out.begin(), out.end(), [](const Caption& a, const Caption& b) { return a.start < b.start; });
    return out;
}

} // namespace camawesome::core
