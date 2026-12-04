// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "camawesome/core/Captions.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace camawesome::transcribe {

// Speech to text on the device, with whisper.cpp (decision 0026). Built only with
// CAMAWESOME_WITH_WHISPER; otherwise available() is false and transcribe() throws.

inline constexpr int kSampleRate = 16000; // what whisper models take: 16 kHz mono float

struct Options {
    std::string model;            // a ggml model file (ggml-base.en.bin, ...)
    std::string language = "auto"; // "en", "de", ... or "auto"; an English-only model always uses "en"
    int threads = 0;              // 0: picked from the machine
};

// One stretch of speech, in microseconds from the start of the samples.
struct Segment {
    core::Micros start = 0;
    core::Micros end = 0;
    std::string text;
};

[[nodiscard]] bool available();

// Transcribes `samples` (kSampleRate, mono). `progress` gets 0 to 100; setting `cancel` stops early and
// returns what was found so far. Throws std::runtime_error when the model cannot be loaded.
std::vector<Segment> transcribe(const std::vector<float>& samples, const Options& options,
                                const std::function<void(int)>& progress = {}, const std::atomic<bool>* cancel = nullptr);

// Where speech starts in [start, end) of `samples` (kSampleRate, mono): the first 20 ms whose loudness
// reaches a tenth of the loudest 20 ms there (and is above a floor), but never later than 0.3 s before `end`.
inline core::Micros speechStart(const std::vector<float>& samples, core::Micros start, core::Micros end)
{
    constexpr std::size_t kFrame = kSampleRate / 50;
    const auto at = [](core::Micros t) { return static_cast<std::size_t>(std::max<core::Micros>(t, 0) * kSampleRate / 1'000'000); };
    const std::size_t from = std::min(at(start), samples.size());
    const std::size_t to = std::min(at(end), samples.size());
    if (to <= from + kFrame) return start;
    std::vector<double> rms;
    for (std::size_t f = from; f + kFrame <= to; f += kFrame) {
        double sum = 0;
        for (std::size_t k = f; k < f + kFrame; ++k) sum += static_cast<double>(samples[k]) * samples[k];
        rms.push_back(std::sqrt(sum / static_cast<double>(kFrame)));
    }
    const double loudest = *std::max_element(rms.begin(), rms.end());
    const double threshold = std::max(0.005, loudest * 0.1);
    for (std::size_t i = 0; i < rms.size(); ++i) {
        if (rms[i] < threshold) continue;
        const core::Micros t = start + static_cast<core::Micros>(i) * 20'000;
        return std::min(t, std::max(start, end - 300'000));
    }
    return start;
}

// Segments as captions: text trimmed, sounds whisper only describes ("[BLANK_AUDIO]", "(music)") dropped,
// each one starting no earlier than the one before ends, and shifted by `offset`.
inline std::vector<core::Caption> toCaptions(const std::vector<Segment>& segments, core::Micros offset = 0)
{
    std::vector<core::Caption> out;
    for (const Segment& s : segments) {
        std::string text = s.text;
        const auto notSpace = [](unsigned char ch) { return !std::isspace(ch); };
        while (!text.empty() && !notSpace(static_cast<unsigned char>(text.front()))) text.erase(text.begin());
        while (!text.empty() && !notSpace(static_cast<unsigned char>(text.back()))) text.pop_back();
        if (text.empty()) continue;
        // Only a bracketed description, like [BLANK_AUDIO] or (music): not speech.
        if ((text.front() == '[' && text.back() == ']') || (text.front() == '(' && text.back() == ')')) continue;
        core::Caption c;
        c.start = s.start + offset;
        c.end = s.end + offset;
        if (!out.empty() && c.start < out.back().end) c.start = out.back().end;
        if (c.end - c.start < 100'000) continue; // under 0.1 s once clamped: nothing to read
        c.text = std::move(text);
        out.push_back(std::move(c));
    }
    return out;
}

} // namespace camawesome::transcribe
