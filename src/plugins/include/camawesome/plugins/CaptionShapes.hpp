// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "camawesome/plugins/Shape.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

namespace camawesome::plugins {

// A caption as shapes, on the 1920 x 1080 canvas: up to three centred lines of white text on a dark
// rounded box near the bottom. Long lines are wrapped at spaces.
inline constexpr float kCaptionSize = 46;      // text size, canvas pixels
inline constexpr std::size_t kCaptionWrap = 44; // characters per line before wrapping
inline constexpr std::size_t kCaptionLines = 3;

// Splits text into lines: its own line breaks first, then at spaces past kCaptionWrap characters (counted
// in UTF-8 code points). Lines past kCaptionLines are dropped, the last one ending in an ellipsis.
inline std::vector<std::string> captionLines(const std::string& text)
{
    const auto length = [](const std::string& s) {
        return static_cast<std::size_t>(std::count_if(s.begin(), s.end(), [](char ch) { return (static_cast<unsigned char>(ch) & 0xC0) != 0x80; }));
    };
    std::vector<std::string> out;
    std::size_t from = 0;
    while (from <= text.size()) {
        std::size_t nl = text.find('\n', from);
        if (nl == std::string::npos) nl = text.size();
        std::string para = text.substr(from, nl - from);
        from = nl + 1;
        // Wrap: words onto a line until the next would pass the limit.
        std::string line;
        std::size_t pos = 0;
        while (pos < para.size()) {
            std::size_t sp = para.find(' ', pos);
            if (sp == std::string::npos) sp = para.size();
            const std::string word = para.substr(pos, sp - pos);
            pos = sp + 1;
            if (word.empty()) continue;
            if (!line.empty() && length(line) + 1 + length(word) > kCaptionWrap) {
                out.push_back(line);
                line.clear();
            }
            line += (line.empty() ? "" : " ") + word;
        }
        if (!line.empty()) out.push_back(line);
        if (nl == text.size()) break;
    }
    if (out.size() > kCaptionLines) {
        out.resize(kCaptionLines);
        out.back() += "…";
    }
    return out;
}

inline void appendCaptionShapes(std::vector<Shape>& out, const std::string& text)
{
    const std::vector<std::string> lines = captionLines(text);
    if (lines.empty()) return;
    std::size_t widest = 0;
    for (const auto& l : lines) {
        widest = std::max(widest, static_cast<std::size_t>(std::count_if(l.begin(), l.end(), [](char ch) {
                              return (static_cast<unsigned char>(ch) & 0xC0) != 0x80;
                          })));
    }
    const float lineH = kCaptionSize * 1.25f;
    const float padX = 28, padY = 14;
    // The text's width is estimated (about half its size per character); the box is a backdrop, so close is enough.
    const float w = std::min(1800.0f, static_cast<float>(widest) * kCaptionSize * 0.52f + 2 * padX);
    const float h = lineH * static_cast<float>(lines.size()) + 2 * padY;
    const float bottom = 1080 - 60;
    Shape box;
    box.kind = ShapeKind::Rect;
    box.x = 960 - w / 2;
    box.y = bottom - h;
    box.w = w;
    box.h = h;
    box.radius = 10;
    box.fill = {0, 0, 0, 0.7f};
    out.push_back(box);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        Shape t;
        t.kind = ShapeKind::Text;
        t.text = lines[i];
        t.x = 960;
        // Baseline: the line's box, less the descent (about a quarter of the size).
        t.y = box.y + padY + lineH * static_cast<float>(i + 1) - kCaptionSize * 0.3f;
        t.size = kCaptionSize;
        t.align = 0;
        t.fill = {1, 1, 1, 1};
        out.push_back(t);
    }
}

} // namespace camawesome::plugins
