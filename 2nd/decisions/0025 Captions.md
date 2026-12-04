# 0025 Captions

- Status: Accepted
- Date: 2026-12-04

## Context

Transcript tools follow callouts and zooms in the [dev plan](https://claude.ai/artifact/3Fio2kpAxDZQFUnU7vDbNg): on-device speech-to-text (whisper.cpp) that turns narration into captions. Captions need a home in the project, a way to show them and a way out to video sites before any transcription can fill them, and people already have .srt files from other tools.

## Decision

- **A caption is a clip** on one track of kind `caption`, with `plugin: "caption"` and params `{text}`. Captions follow one another and never overlap, so there is one caption track, made on first use. Being clips, they move, trim, split, delete and undo with no new code.
- **Drawn in C++, not by a plugin**: wrapped (about 44 characters a line, three lines at most) white text on a dark rounded box near the bottom, through a second shape renderer that is **never zoomed**, so captions stay readable and in place while the picture zooms. Preview and export share `plugins::appendCaptionShapes`.
- **SubRip in and out**: `core::parseSrt` and `core::toSrt`; `captions.import` adds a file's captions as one undo step and skips any that land on an existing caption. The app adds `captions.open` and `captions.save` for files.
- **Burned in on export.** A .srt beside the export is one `captions.save` away.

## Alternatives

- **Captions as callout-style plugin clips on overlay tracks:** they would zoom with the picture and stack on several tracks; captions want neither.
- **Soft subtitles in the exported file (mov_text / SRT stream):** worth adding as an export option, but players and sites handle them unevenly; burned-in text always shows.

## Limits

- The box width is estimated from the character count, not measured, so it can be a little wide or narrow for a given font.
- No styling yet (size, position, font, colours); one look for every caption.
- No transcription yet: captions are typed or imported.
