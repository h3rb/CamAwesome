// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "camawesome/core/Zoom.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace camawesome::core {

// Keyboard shortcuts saved in a recording's input log: {"e":"key","t":..,"k":<Windows virtual-key code>,
// "m":<modifiers>}. The recorder keeps only shortcuts (isShortcut), never typing; this checks again, so an
// older or hand-made log cannot show typed text either.
constexpr int kKeyCtrl = 1, kKeyAlt = 2, kKeyShift = 4, kKeyWin = 8;

struct KeyPress {
    Micros t = 0;      // in the recording
    std::string label; // "Ctrl + Shift + S"
};

// The name of a key on its cap, or "" for one without a name worth showing.
inline std::string keyName(int vk)
{
    if (vk >= 'A' && vk <= 'Z') return std::string(1, static_cast<char>(vk));
    if (vk >= '0' && vk <= '9') return std::string(1, static_cast<char>(vk));
    if (vk >= 0x70 && vk <= 0x87) return "F" + std::to_string(vk - 0x70 + 1);
    if (vk >= 0x60 && vk <= 0x69) return "Num " + std::to_string(vk - 0x60);
    switch (vk) {
    case 0x08: return "Backspace";
    case 0x09: return "Tab";
    case 0x0D: return "Enter";
    case 0x1B: return "Esc";
    case 0x20: return "Space";
    case 0x21: return "Page Up";
    case 0x22: return "Page Down";
    case 0x23: return "End";
    case 0x24: return "Home";
    case 0x25: return "\xE2\x86\x90"; // arrows
    case 0x26: return "\xE2\x86\x91";
    case 0x27: return "\xE2\x86\x92";
    case 0x28: return "\xE2\x86\x93";
    case 0x2C: return "Print Screen";
    case 0x2D: return "Insert";
    case 0x2E: return "Delete";
    case 0x6A: return "Num *";
    case 0x6B: return "Num +";
    case 0x6D: return "Num -";
    case 0x6E: return "Num .";
    case 0x6F: return "Num /";
    case 0xBA: return ";";
    case 0xBB: return "=";
    case 0xBC: return ",";
    case 0xBD: return "-";
    case 0xBE: return ".";
    case 0xBF: return "/";
    case 0xC0: return "`";
    case 0xDB: return "[";
    case 0xDC: return "\\";
    case 0xDD: return "]";
    case 0xDE: return "'";
    default: return {};
    }
}

// Game controller buttons in the log: {"e":"pad","t":..,"k":<XInput button bit, or 0x10000 / 0x20000 for the
// left / right trigger>,"p":<controller 1 to 4>}. Named as on an Xbox controller; "" for an unknown code.
inline std::string padButtonName(int code)
{
    switch (code) {
    case 0x0001: return "D-pad \xE2\x86\x91";
    case 0x0002: return "D-pad \xE2\x86\x93";
    case 0x0004: return "D-pad \xE2\x86\x90";
    case 0x0008: return "D-pad \xE2\x86\x92";
    case 0x0010: return "Menu";
    case 0x0020: return "View";
    case 0x0040: return "L3"; // left stick pressed
    case 0x0080: return "R3";
    case 0x0100: return "LB";
    case 0x0200: return "RB";
    case 0x1000: return "A";
    case 0x2000: return "B";
    case 0x4000: return "X";
    case 0x8000: return "Y";
    case 0x10000: return "LT";
    case 0x20000: return "RT";
    default: return {};
    }
}

// A shortcut: a key pressed with Ctrl, Alt or Windows held, or F1 to F24 or Esc on their own.
inline bool isShortcut(int vk, int modifiers)
{
    const bool named = vk == 0x1B || (vk >= 0x70 && vk <= 0x87);
    return named || (modifiers & (kKeyCtrl | kKeyAlt | kKeyWin)) != 0;
}

// "Ctrl + Shift + S"; "" when the key has no name or the press is not a shortcut.
inline std::string keyLabel(int vk, int modifiers)
{
    const std::string key = keyName(vk);
    if (key.empty() || !isShortcut(vk, modifiers)) return {};
    std::string out;
    if (modifiers & kKeyCtrl) out += "Ctrl + ";
    if (modifiers & kKeyAlt) out += "Alt + ";
    if (modifiers & kKeyShift) out += "Shift + ";
    if (modifiers & kKeyWin) out += "Win + ";
    return out + key;
}

// The shortcuts and controller buttons of an input log, in time order. Controller presses less than
// kPadComboGap apart are joined into one ("A B X", at most kPadComboMax buttons), so fast play reads as
// combos rather than flicker; each is prefixed with the controller's number when the log has more than one
// ("P2 A"). Throws std::invalid_argument for a file that is not an input log.
constexpr Micros kPadComboGap = 250'000;
constexpr int kPadComboMax = 5;
inline std::vector<KeyPress> parseKeyPresses(const std::string& text)
{
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line)) throw std::invalid_argument("empty input log");
    const Json header = Json::parse(line, nullptr, false);
    if (header.is_discarded() || header.value("format", std::string()) != "camawesome-input/0") {
        throw std::invalid_argument("not a camawesome-input/0 log");
    }
    std::vector<KeyPress> out;
    std::vector<std::pair<KeyPress, int>> pads; // with the controller's number
    int firstPad = 0;
    bool severalPads = false;
    while (std::getline(in, line)) {
        const Json e = Json::parse(line, nullptr, false);
        if (e.is_discarded() || !e.is_object()) continue;
        const std::string type = e.value("e", std::string());
        if (type == "pad") {
            std::string label = padButtonName(e.value("k", 0));
            if (label.empty()) continue;
            const int pad = e.value("p", 1);
            if (firstPad == 0) firstPad = pad;
            severalPads = severalPads || pad != firstPad;
            pads.push_back({{e.value("t", Micros{0}), std::move(label)}, pad});
            continue;
        }
        if (type != "key") continue;
        std::string label = keyLabel(e.value("k", 0), e.value("m", 0));
        if (!label.empty()) out.push_back({e.value("t", Micros{0}), std::move(label)});
    }
    std::stable_sort(pads.begin(), pads.end(), [](const auto& a, const auto& b) { return a.first.t < b.first.t; });
    struct Combo {
        KeyPress first;
        Micros last = 0;
        int count = 0;
    };
    std::vector<std::pair<Combo, int>> combos;
    for (auto& [press, pad] : pads) {
        auto open = std::find_if(combos.rbegin(), combos.rend(), [which = pad](const auto& c) { return c.second == which; });
        if (open != combos.rend() && press.t - open->first.last < kPadComboGap) {
            open->first.last = press.t;
            if (open->first.count < kPadComboMax) {
                open->first.first.label += " " + press.label;
                ++open->first.count;
            }
            continue;
        }
        const Micros t = press.t;
        combos.push_back({Combo{std::move(press), t, 1}, pad});
    }
    for (auto& [combo, pad] : combos) {
        if (severalPads) combo.first.label = "P" + std::to_string(pad) + " " + combo.first.label;
        out.push_back(std::move(combo.first));
    }
    std::stable_sort(out.begin(), out.end(), [](const KeyPress& a, const KeyPress& b) { return a.t < b.t; });
    return out;
}

} // namespace camawesome::core
