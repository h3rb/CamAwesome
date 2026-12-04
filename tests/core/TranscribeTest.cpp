// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "camawesome/transcribe/Transcriber.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace camawesome;

TEST_CASE("speech segments become captions that never overlap", "[transcribe]")
{
    const std::vector<transcribe::Segment> segments = {
        {0, 2'000'000, " Hello and welcome."},
        {1'900'000, 4'000'000, "  Today we record the screen. "}, // starts before the last one ends
        {4'000'000, 5'000'000, " [BLANK_AUDIO]"},
        {5'000'000, 6'000'000, "(music)"},
        {6'000'000, 6'050'000, "Hm"}, // too short to read
        {7'000'000, 8'000'000, "   "},
        {8'000'000, 9'000'000, "Bye."},
    };
    const auto captions = transcribe::toCaptions(segments, 10'000'000);
    REQUIRE(captions.size() == 3);
    CHECK(captions[0].start == 10'000'000);
    CHECK(captions[0].text == "Hello and welcome.");
    CHECK(captions[1].start == 12'000'000); // moved to where the first ends
    CHECK(captions[1].text == "Today we record the screen.");
    CHECK(captions[2].text == "Bye.");
    CHECK(captions[2].end == 19'000'000);
}

TEST_CASE("a build without whisper.cpp says so", "[transcribe]")
{
    if (transcribe::available()) return;
    CHECK_THROWS(transcribe::transcribe({}, {}));
}

TEST_CASE("a caption starts where the sound does, not where the silence before it did", "[transcribe]")
{
    std::vector<float> samples(transcribe::kSampleRate * 3, 0.0f); // 3 s
    for (std::size_t i = transcribe::kSampleRate * 2; i < samples.size(); ++i) samples[i] = (i / 20 % 2 == 0) ? 0.3f : -0.3f;
    CHECK(transcribe::speechStart(samples, 0, 3'000'000) == 2'000'000);
    CHECK(transcribe::speechStart(samples, 2'500'000, 3'000'000) == 2'500'000); // already in the sound
    std::fill(samples.begin(), samples.end(), 0.0f);
    CHECK(transcribe::speechStart(samples, 0, 3'000'000) == 0); // silence throughout: unchanged
}
