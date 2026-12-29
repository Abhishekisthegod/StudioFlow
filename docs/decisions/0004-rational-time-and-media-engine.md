# ADR 0004: Windows Media Engine Core Decisions

- **Status:** Accepted (design phase)
- **Date:** 2026-12-30

## Context

Before implementing the native Windows editing engine inside `desktop/`, we need to lock down foundational choices that are expensive to change later: time representation, decoding/rendering backends, audio clock ownership, snapshot concurrency, serialization safety, and undo/redo semantics.

## Decisions

1. **Exact Rational Time + Flicks internal tick base:** Store and serialize timestamps/durations/rates as exact `RationalTime{int64_t value, int64_t timescale}` and `RationalRate{num, den}`, converted via portable 128-bit `mulDiv128` (`_mul128`/`_div128` on MSVC x64) to Flicks (`705,600,000` ticks/sec) for exact integer comparisons, cache keys, and A/V clock math across film, PAL, NTSC (`1001`-scaled), and standard audio sample rates.
2. **Audio Master Clock via WASAPI:** Drive normal playback from WASAPI `IAudioClock::GetPosition` (compensated for device/buffer latency) running on a lock-free MMCSS `"Pro Audio"` thread, with monotonic wall-clock fallback when audio is unavailable or scrubbing.
3. **FFmpeg (LGPL) + Separate Demux Contexts + D3D11VA:** Use FFmpeg behind `IVideoDecoder`/`IAudioDecoder` interfaces with separate `AVFormatContext` instances per video and audio stream, D3D11VA hardware decode (`ID3D10Multithread` enabled), and automatic software fallback.
4. **Preview via `QQuickRhiItem` (Direct3D 11):** Composite layers in Direct3D 11 / Qt RHI with metadata-driven BT.601/709/2020 shaders. Note: adopting `QQuickRhiItem` bumps minimum desktop Qt from `6.5` to `6.7+` (`6.8 LTS` recommended, matching CI).
5. **Immutable `SequenceSnapshot` + Structural Sharing:** Editing happens on the UI thread and publishes atomic `shared_ptr<const SequenceSnapshot>` updates so decode, audio, and render threads never take locks on timeline state.
6. **Atomic `.sfproj` JSON package:** Keep authoritative project state in versioned JSON (rational timestamps, `extra_fields` preservation, chained migrations, `QSaveFile` / `MoveFileExW` atomic replace, rotating autosaves, `.session.lock`) separate from disposable local caches/waveforms/proxies.
7. **Pure C++20 Diff-Based Command Stack:** Implement `CommandStack` without `QtGui`/`QtWidgets` dependencies using ID-based targets, minimal before/after entity diffs, `TransactionScope` macros, and gesture coalescing.

## Consequences

- **Positive:** Eliminates drift on NTSC/audio edits, keeps the audio path glitch-free, keeps core NLE math fast and testable without FFmpeg or a GPU, and maintains clean LGPL commercial distribution boundaries and future OpenTimelineIO/FCPXML/EDL interchange compatibility.
- **Trade-offs:** Slightly higher upfront discipline (128-bit rescale helper on MSVC, dual `AVFormatContext` handles, D3D11 device thread-safety) and raising minimum Qt from `6.5` to `6.7+` when Phase M4 preview compositing is implemented.
