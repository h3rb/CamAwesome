# 0026 On-device transcription

- Status: Accepted
- Date: 2026-12-04

## Context

The [dev plan](https://claude.ai/artifact/3Fio2kpAxDZQFUnU7vDbNg) picks whisper.cpp for speech to text: offline, on the CPU or GPU, with no server cost, which donationware needs. Captions (decision 0025) give the transcript somewhere to go.

## Decision

- **whisper.cpp v1.9.6 (MIT)**, fetched by CMake behind `CAMAWESOME_WITH_WHISPER` (off by default, so CI and other builds stay fast). A small `transcribe` library wraps it; without whisper it builds a stub that says so, and the app hides the Transcribe button.
- **CPU only, portable**: `GGML_NATIVE` off with AVX2, FMA and F16C, so a build runs on any x86-64 from 2013 on. On the development PC the base English model transcribes 22 s of speech in about a second; GPU backends can come later.
- **Models are not shipped.** Users put a ggml model in `models/` next to the app or in their data folder, or name one; the app picks the smallest it finds. The error says where to put one.
- **Background job, one at a time**: `captions.transcribe` reads the clip's sound at 16 kHz mono through the export's audio reader, runs whisper on a worker thread with progress and cancel, and on the GUI thread adds the result through `captions.import`, so it is one undo step and never overwrites a caption that is already there.
- **Caption-sized segments**: whisper's own splitting at about 84 characters between words, then `toCaptions` trims the text, drops non-speech like `[BLANK_AUDIO]`, removes overlaps, and `speechStart` moves each start to where the sound begins, since whisper often starts a segment where the silence before it did.

## Alternatives

- **A cloud speech API:** better accuracy on hard audio, but costs money per minute, needs an account, and sends people's recordings away.
- **Shipping a model in the installer:** 75 to 150 MB more for everyone, most of whom may never transcribe. A download button in the app can come later.

## Limits

- One language per run; `auto` only with a multilingual model. No translation.
- No per-word timing or karaoke-style highlighting yet.
- The Transcribe button works on one clip; a whole timeline is several runs.
