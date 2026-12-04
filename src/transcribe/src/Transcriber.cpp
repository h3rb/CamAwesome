// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
// Speech to text with whisper.cpp, on the CPU.
#include "camawesome/transcribe/Transcriber.hpp"

#include <stdexcept>

#ifdef CAMAWESOME_HAVE_WHISPER
#include <whisper.h>

#include <algorithm>
#include <thread>
#endif

namespace camawesome::transcribe {

#ifdef CAMAWESOME_HAVE_WHISPER

bool available()
{
    return true;
}

namespace {

struct Callbacks {
    const std::function<void(int)>* progress;
    const std::atomic<bool>* cancel;
};

} // namespace

std::vector<Segment> transcribe(const std::vector<float>& samples, const Options& options,
                                const std::function<void(int)>& progress, const std::atomic<bool>* cancel)
{
    // whisper.cpp logs every layer it loads to stderr; the app has its own status line.
    whisper_log_set([](enum ggml_log_level, const char*, void*) {}, nullptr);
    whisper_context_params cp = whisper_context_default_params();
    cp.use_gpu = false;
    whisper_context* ctx = whisper_init_from_file_with_params(options.model.c_str(), cp);
    if (ctx == nullptr) throw std::runtime_error("could not load the speech model " + options.model);

    whisper_full_params p = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    const int cores = static_cast<int>(std::thread::hardware_concurrency());
    p.n_threads = options.threads > 0 ? options.threads : std::clamp(cores - 1, 1, 8);
    p.print_progress = false;
    p.print_realtime = false;
    p.print_timestamps = false;
    p.print_special = false;
    p.translate = false;
    p.language = whisper_is_multilingual(ctx) ? options.language.c_str() : "en";
    p.detect_language = false;
    // Caption-sized pieces: at most about two lines, split between words.
    p.token_timestamps = true;
    p.max_len = 84;
    p.split_on_word = true;
    Callbacks cb{&progress, cancel};
    p.progress_callback = [](whisper_context*, whisper_state*, int percent, void* user) {
        const auto* c = static_cast<Callbacks*>(user);
        if (*c->progress) (*c->progress)(percent);
    };
    p.progress_callback_user_data = &cb;
    p.abort_callback = [](void* user) {
        const auto* c = static_cast<Callbacks*>(user);
        return c->cancel != nullptr && c->cancel->load();
    };
    p.abort_callback_user_data = &cb;

    std::vector<Segment> out;
    const int rc = whisper_full(ctx, p, samples.data(), static_cast<int>(samples.size()));
    const bool cancelled = cancel != nullptr && cancel->load();
    if (rc != 0 && !cancelled) {
        whisper_free(ctx);
        throw std::runtime_error("speech recognition failed (whisper error " + std::to_string(rc) + ")");
    }
    const int n = whisper_full_n_segments(ctx);
    for (int i = 0; i < n; ++i) {
        Segment s;
        // Segment times come in hundredths of a second.
        s.start = static_cast<core::Micros>(whisper_full_get_segment_t0(ctx, i)) * 10'000;
        s.end = static_cast<core::Micros>(whisper_full_get_segment_t1(ctx, i)) * 10'000;
        // A segment after silence often starts where the silence did: start it where the sound does.
        s.start = speechStart(samples, s.start, s.end);
        const char* text = whisper_full_get_segment_text(ctx, i);
        s.text = text != nullptr ? text : "";
        out.push_back(std::move(s));
    }
    whisper_free(ctx);
    if (progress) progress(100);
    return out;
}

#else

bool available()
{
    return false;
}

std::vector<Segment> transcribe(const std::vector<float>&, const Options&, const std::function<void(int)>&, const std::atomic<bool>*)
{
    throw std::runtime_error("this build has no speech recognition (built without whisper.cpp)");
}

#endif

} // namespace camawesome::transcribe
