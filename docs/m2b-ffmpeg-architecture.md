# M2b Architecture — FFmpeg LGPL Integration

This document designs **Milestone 2b (M2b)** — the isolated, optional FFmpeg media backend (`studioflow_media_ffmpeg`) implementing M2a's `IMediaProber`, `IThumbnailGenerator`, and `IWaveformGenerator` interfaces.

> **Status:** Planning / design review only — **no M2b code has been implemented yet**.
> **Scope isolation:** Backend synchronization, `RelinkAssetCommand`, and UI integration remain strictly in **M2c**. Playback, `WASAPI`, `D3D11VA`, and `QQuickRhiItem` preview remain in **M3–M4**.
> **Prerequisite:** M2a (`studioflow_common` + `studioflow_media`) passed Windows MSVC x64 + Qt 6.8.1 CI (9/9 QtTest suites) and Linux/PostgreSQL CI (7/7 pytest) in run `52602690713`.

---

## 1. Pinned FFmpeg Provenance & LGPL Compliance Gate

### Verified Release Selection (No Rolling `latest`, No 14-Day Daily Tags)
BtbN's FFmpeg-Builds retention policy keeps daily `autobuild-*` releases for only **14 days**, while **month-end** builds are retained for **2 years**. M2b pins the latest month-end **8.1.x release-branch** `lgpl-shared` build (checked via GitHub API on 2026-12-30; archive itself **not yet downloaded or audited** — auditing runs in Step 1 of M2b implementation):

| Field | Value |
| --- | --- |
| **Upstream repository** | `FFmpeg-Builds/FFmpeg-Builds` (formerly `BtbN/FFmpeg-Builds`) |
| **Pinned release tag** | `autobuild-2026-11-30-12-45` (month-end, 2-year retention) |
| **Archive filename** | `ffmpeg-n8.1.3-1018-g945159fc5b-win64-lgpl-shared-8.1.zip` |
| **Exact download URL** | `https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases/download/autobuild-2026-11-30-12-45/ffmpeg-n8.1.3-1018-g945159fc5b-win64-lgpl-shared-8.1.zip` |
| **Archive size** | `81,589,449` bytes |
| **Expected SHA-256 (from GitHub release `digest`)** | `ee25bbe9f737686b2184ff119cada3f3db3371e73d9a5839c63feaee84537d4e` |
| **License variant** | `win64-lgpl-shared` (LGPL dynamic DLLs) |

### Automated CI Compliance Audit (First Step of M2b)
Before compiling `studioflow_media_ffmpeg` on `windows-latest`, CI (and local setup scripts) will:
1. Download the exact pinned URL above (cached by tag + filename + SHA-256).
2. Verify `Get-FileHash -Algorithm SHA256` equals `ee25bbe9...4e` **before** extracting; fail immediately on mismatch.
3. Run `ffmpeg.exe -version` and `ffmpeg.exe -buildconf` and fail the job if:
   - `--enable-shared` is missing, **or**
   - `--enable-gpl` or `--enable-nonfree` is present, **or**
   - any forbidden GPL/nonfree library appears (`libx264`, `libx265`, `libxvid`, `libfdk-aac`, `libvidstab`, `librubberband`, etc.).
4. Record the verified `ffmpeg -version`, `ffmpeg -buildconf`, exact DLL list (`avformat-*.dll`, `avcodec-*.dll`, `avutil-*.dll`, `swscale-*.dll`, `swresample-*.dll`), and corresponding source link into [third-party-notices.md](third-party-notices.md).
5. **Commercial codec/patent disclaimer:** Passing the LGPL software-license audit does **not** clear codec/patent obligations (H.264/AVC, H.265/HEVC, AAC, MPEG). That remains a separate pre-release legal review.

*(Note: During M2b CI test fixture generation, `ffmpeg.exe -f lavfi` can use LGPL-friendly encoders such as `mpeg4`/`libvpx`/`libopenh264`/`pcm_s16le`/`libmp3lame` depending on what the audited `buildconf` includes — confirmed in M2b Step 1 before locking fixture commands!)*

---

## 2. Module Layout & CMake Isolation

```text
desktop/engine/media/ffmpeg/
├── CMakeLists.txt          # Builds studioflow_media_ffmpeg ONLY when STUDIOFLOW_ENABLE_FFMPEG=ON
├── FFmpegRaii.h            # Unique-ptr deleters for AVFormatContext, AVCodecContext, AVFrame, AVPacket, SwsContext, SwrContext
├── FFmpegCommon.h / .cpp   # avErrorString(), CancelToken <-> AVIOInterruptCB bridge, rational conversion, color/rotation helpers
├── FFmpegProber.h / .cpp   # IMediaProber implementation
├── FFmpegThumbnailer.h/.cpp# IThumbnailGenerator implementation
└── FFmpegWaveformer.h/.cpp # IWaveformGenerator implementation -> M2a writeWaveformSfpkAtomic()
```

### CMake Design Rules
- Option in `desktop/CMakeLists.txt` (default **`OFF`**):
  ```cmake
  option(STUDIOFLOW_ENABLE_FFMPEG "Build optional LGPL FFmpeg media backend (M2b)" OFF)
  ```
- When `OFF`, zero FFmpeg headers, DLLs, or paths are required — `studioflow_common`, `studioflow_time`, `studioflow_timeline`, `studioflow_commands`, `studioflow_project`, and `studioflow_media` build and pass all 9 tests identically to M2a.
- When `ON`, require `FFMPEG_DIR` (or `CMAKE_PREFIX_PATH` pointing at the extracted archive root containing `include/`, `lib/*.lib`, and `bin/*.dll`). Define clean `IMPORTED SHARED` targets (`FFmpeg::avformat`, `FFmpeg::avcodec`, `FFmpeg::avutil`, `FFmpeg::swscale`, `FFmpeg::swresample`) linking MSVC import libs (`.lib`) directly — note BtbN `lgpl-shared` ships MSVC-compatible `.lib` import libraries alongside `.dll`s; verify during M2b Step 1 (and if `.def` regeneration were ever needed, fail explicitly with clear docs).
- Link `studioflow_media_ffmpeg` **PUBLIC `studioflow_media`** and **PRIVATE `FFmpeg::*`**, keeping FFmpeg headers **strictly private** (never leaking `<libavformat/avformat.h>` into public engine headers!).
- For `test_media_ffmpeg`, add a post-build `POST_BUILD` copy (or `PATH` entry) for the required `av*.dll` / `sw*.dll` files from `FFMPEG_DIR/bin`.

### Dependency Graph

```mermaid
flowchart LR
    COMMON["studioflow_common"]
    TIME["studioflow_time"]
    MEDIA["studioflow_media (FFmpeg-free)"]
    FF["studioflow_media_ffmpeg (STUDIOFLOW_ENABLE_FFMPEG=ON)"]
    DLLS["LGPL FFmpeg Shared DLLs"]
    T_CORE["9 Core QtTests (FFmpeg-free)"]
    T_FF["test_media_ffmpeg (FFmpeg integration)"]

    MEDIA --> COMMON
    MEDIA --> TIME
    FF --> MEDIA
    FF --> DLLS
    T_CORE --> MEDIA
    T_FF --> FF
```

---

## 3. Core Component Designs

### 3.1 `FFmpegRaii.h` & `FFmpegCommon`
- **Deleters (zero manual `av_free` leaks on any early return or exception):**
  - `AVFormatContextDeleter` (`avformat_close_input(&ctx)`)
  - `AVCodecContextDeleter` (`avcodec_free_context(&ctx)`)
  - `AVFrameDeleter` (`av_frame_free(&f)`)
  - `AVPacketDeleter` (`av_packet_free(&p)`)
  - `SwsContextDeleter` (`sws_freeContext(ctx)`)
  - `SwrContextDeleter` (`swr_free(&ctx)`)
- **`InterruptState` bridged to `AVIOInterruptCB`:**
  ```cpp
  struct InterruptState {
      const CancelToken *cancel = nullptr;
      bool timedOut = false;
      bool cancelled = false;
  };
  // Returns 1 to abort FFmpeg blocking I/O (open, find_stream_info, read_frame, seek).
  int interruptCallback(void *opaque);
  ```
  - Wired into `fmtCtx->interrupt_callback` **before** calling `avformat_open_input`.
  - Maps `AVERROR_EXIT` cleanly: `ErrorCode::ProbeFailed` if `timedOut`, `ErrorCode::Cancelled` if user cancelled.
- **Unicode & Long Paths (Windows):**
  - FFmpeg on Windows passes `utf8Path` directly to `MultiByteToWideChar(CP_UTF8, ...)`.
  - For paths ≥ 248 chars, pass UTF-8 representation of `toWinLongPath(utf8Path)` (`\\?\...`) after verifying prefix compatibility with `avio`/`file:` protocol (explicitly tested in `test_media_ffmpeg`!).

### 3.2 `FFmpegProber` (`IMediaProber`)
1. Allocate `AVFormatContext`, attach `InterruptState`, cap `probesize = 10 * 1024 * 1024` and `max_analyze_duration = 5 * AV_TIME_BASE`.
2. Call `avformat_open_input` + `avformat_find_stream_info`.
   - If metadata is incomplete for broadcast MXF/TS and not cancelled, allow one bounded retry (`probesize = 50 MiB`, `analyzeduration = 15 s`).
3. Map container name (`fmt->iformat->name`) + exact `ContainerKind` (fallback to M2a `sniffContainerMagic`).
4. Extract container duration (`fmt->duration` with `AV_TIME_BASE` → exact `RationalTime{fmt->duration, AV_TIME_BASE}`), bitrate, and `timecode` metadata tag (or `tmcd` data stream if present).
5. Per stream (`AVMEDIA_TYPE_VIDEO`, `AVMEDIA_TYPE_AUDIO`, `AVMEDIA_TYPE_SUBTITLE`):
   - **Video:** codec name/profile, pixel format, `width`, `height`, exact `sample_aspect_ratio` (`RationalRate`), `avg_frame_rate`, `r_frame_rate`, `time_base` (skipping invalid `0/0`), color primaries/transfer/matrix/range (`av_color_*_name`), HDR flag (`SMPTE2084`/PQ or `ARIB-STD-B67`/HLG), and **display rotation** via modern `av_packet_side_data_get(codecpar->coded_side_data, codecpar->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX)` + `av_display_rotation_get` normalized to `0/90/180/270°`. Skip attached cover-art pics (`AV_DISPOSITION_ATTACHED_PIC`) when classifying primary video streams!
   - **Audio:** codec name, sample format, `sample_rate`, `ch_layout.nb_channels`, `av_channel_layout_describe(&ch_layout, ...)` (modern FFmpeg API — no deprecated `channel_layout` bitmask), bitrate, `language` tag.
   - **Subtitle:** codec name, `language` tag, `AV_DISPOSITION_DEFAULT` / `AV_DISPOSITION_FORCED`.
6. **Bounded CFR vs. VFR detection:**
   - Check `r_frame_rate` vs. `avg_frame_rate` ratio mismatch (`> 2%`).
   - Sample up to the first `120` packets of the primary video stream (respecting `CancelToken`), compute positive DTS/PTS delta median vs. spread; mark `isVfr = true` if > 2% of deltas deviate > 5% from the median (or `r_frame_rate`/`avg_frame_rate` diverge > 2%).
   - Do **not** scan the whole file! Keep probing fast on multi-hour 4K/8K media.

### 3.3 `FFmpegThumbnailer` (`IThumbnailGenerator`)
1. Open input with `InterruptState`, pick first non-attached-pic video stream (or image stream for PNG/JPEG/TIFF/WebP).
2. Guard `targetMaxHeight` (`16..2160`) and reject absurd decoded dimensions (`width > 16384 || height > 16384`) before allocating `SwsContext` / output buffers.
3. Choose seek target:
   - Explicit `sourceTime` if supplied; otherwise `min(10% of duration, 2s)` for video streams (`0` for short clips < 1s or still images).
   - Seek with `av_seek_frame(..., targetTs, AVSEEK_FLAG_BACKWARD)` and `avcodec_flush_buffers`.
   - Decode packets until the first frame with `pts >= targetTs` (or first usable frame if EOF/no PTS/still image).
4. Compute **display-oriented output size** applying `SAR` (`displayW = w * sar.num / sar.den`) and swapping `width`/`height` for `90°`/`270°` rotation; preserve aspect ratio scaled so `maxDim` matches `targetMaxHeight`.
5. Convert decoded frame via `libswscale` (`SWS_AREA` when downscaling, `SWS_BILINEAR` otherwise) to `AV_PIX_FMT_RGBA` → apply exact `90°`/`180°`/`270°` pixel rotation in C++ if `rotationDeg != 0` → return raw `ImageBuffer` (`PixelFormat::Rgba8`, zero `Qt6::Gui` dependency!).

### 3.4 `FFmpegWaveformer` (`IWaveformGenerator`)
- **Single-pass streaming, O(1) memory regardless of clip length:**
  1. Open input with `InterruptState`, locate target `audioStreamIndex` (validate stream exists and is `AVMEDIA_TYPE_AUDIO`).
  2. Open decoder + configure `SwrContext` via modern `swr_alloc_set_opts2` outputting interleaved `AV_SAMPLE_FMT_FLT` at the stream's native `sample_rate` and `ch_layout` (clamping unsupported channel counts `> SfpkLimits::kMaxChannels` with explicit error or documented downmix rule — **reject > 32 ch explicitly in M2b rather than silently dropping channels**).
  3. Maintain simultaneous `float` min/max accumulators for the fixed mipmap ladder `{64, 512, 4096, 32768}` samples/bucket:
     - Per-level accumulator state: `32 ch × 4 levels × 8 bytes ≈ 1 KiB` total!
     - Flush each level's bucket into its `WaveformLevel::peaks` vector whenever its counter reaches `samplesPerBucket` (plus final partial bucket at EOF).
     - Enforce `SfpkLimits::kMaxBucketsPerLevel` and `kMaxFileSizeBytes` **during** decoding so corrupted/multi-day headers abort cleanly before exhausting RAM.
     - Sanitize non-finite float samples (`NaN`/`Inf` → `0.0f`), clamp to `[-1.0f, 1.0f]`, convert to `int16_t` (`lrint(v * 32767.0f)`), and emit monotonic `onProgress(decodedFrames / expectedFrames)`.
  4. Check `cancel.isCancelled()` on every packet loop iteration; on cancel, return `ErrorCode::Cancelled` **without** writing a partial `.sfpk` file!
  5. Persist atomically via M2a's **`writeWaveformSfpkAtomic(outputSfpkPath, data)`** (IEEE 802.3 CRC-32 + `QSaveFile`).

---

## 4. Failure Handling & Resource Cleanup Guarantees

| Scenario | Behavior |
| --- | --- |
| Corrupt/truncated container or invalid header | `ErrorCode::CorruptMedia` (or `ProbeFailed`), clean RAII teardown, zero leaked handles. |
| Unsupported codec / missing decoder | `ErrorCode::UnsupportedFormat` with FFmpeg codec name in diagnostic message. |
| Audio-only passed to `FFmpegThumbnailer` | `ErrorCode::InvalidArgument` / `UnsupportedFormat` (primary asset stays `Online`). |
| Video-only passed to `FFmpegWaveformer` | `ErrorCode::InvalidArgument` (primary asset stays `Online`). |
| Stalled read / expired deadline | `AVIOInterruptCB` returns `1`; returns `ErrorCode::ProbeFailed` (timeout) vs. `ErrorCode::Cancelled` (stop token). |
| Unicode / `>260`-char Windows paths | UTF-8 + `\\?\` prefix handling verified against real Windows filesystem in CI. |
| Mid-waveform cancel | Stops decode immediately, skips `writeWaveformSfpkAtomic`, leaves no temp `.sfpk` file. |
| 50× repeated open/probe/error/cancel loop | Verify stable memory/handle count with zero crashes or double-frees. |

---

## 5. Testing & CI Strategy (Zero Large Media Blobs in Git)

### New Test Suite: `desktop/tests/test_media_ffmpeg.cpp` (enabled when `STUDIOFLOW_ENABLE_FFMPEG=ON`)
Generates tiny 1–2s deterministic fixtures at test runtime in `QTemporaryDir` via `ffmpeg.exe -f lavfi` (located via `STUDIOFLOW_FFMPEG_BIN` / `FFMPEG_DIR/bin/ffmpeg.exe`):
1. **Containers & codecs:** **MP4** (H.264/MPEG4 + AAC/audio), **MOV**, **MKV**, **WAV** (`pcm_s16le` 48 kHz stereo), **MP3** (check exact encoder availability in audited `buildconf`; fallback noted if any encoder absent from LGPL build!).
2. **Metadata extraction:** exact `RationalRate` (`24/1`, `30000/1001`), exact duration range, pixel format, color tags, audio `sampleRate`/`channels`/`channelLayout`.
3. **VFR media:** generated variable-PTS test clip (concat/setpts jitter) → asserts `isVfr == true`.
4. **Rotation & SAR:** 90° display-matrix metadata + non-square SAR (e.g., `4:3` DAR on `16:9` pixels) → asserts `rotationDeg == 90`, `sar == 4/3` (or configured value), and rotated thumbnail `height > width` / corrected aspect ratio.
5. **Audio-only & video-only:** WAV/MP3 report `hasAudio && !hasVideo`; silent video-only MP4 reports `hasVideo && !hasAudio`; thumbnail on audio-only & waveform on video-only fail cleanly without crashing.
6. **Thumbnails & waveforms:** non-empty valid `ImageBuffer` (non-all-black pixel check on `testsrc2`!), valid `.sfpk` decoded back via `readWaveformSfpkFile`, verifying CRC-32 and 1 kHz sine peak amplitude matches expected range (`> 0.5`).
7. **Malformed & unsupported inputs:** truncated MP4, zero-byte file, disguised `.txt` as `.mp4`, unknown extension.
8. **Unicode & Windows long paths:** `é_日本語_clip.mp4` and a `>260`-character nested directory path.
9. **Cancellation & timeout:** pre-cancelled token + expired deadline return `Cancelled` / `ProbeFailed` cleanly; mid-waveform cancel leaves zero `.sfpk` output.
10. **Duplicate imports & missing/modified source files:** end-to-end with `ImportPipeline` + `AssetRegistry` + `RelinkService` using real `FFmpegProber`/`FFmpegThumbnailer`/`FFmpegWaveformer`.
11. **Resource cleanup stress loop:** 50 consecutive open/probe/cancel/corrupt iterations without errors or handle exhaustion.

### Updated Dual CI Matrix (`.github/workflows/ci.yml` — Planned in M2b)
- **Job 1 (`desktop-windows-core`):** `STUDIOFLOW_ENABLE_FFMPEG=OFF` — proves the FFmpeg-free core **still builds cleanly with zero FFmpeg installed** and passes all 9 M1+M2a QtTests.
- **Job 2 (`desktop-windows-ffmpeg`):** downloads pinned `autobuild-2026-11-30-12-45` archive → verifies SHA-256 → audits `ffmpeg -buildconf` (fails if GPL/nonfree!) → builds with `STUDIOFLOW_ENABLE_FFMPEG=ON` → runs all **10 QtTest suites** including `test_media_ffmpeg`.
- **Job 3 (`backend`):** unchanged (Ruff + Alembic + pytest on PostgreSQL 16).

---

## 6. Exit Criteria to Close M2b
- [ ] Pinned archive SHA-256 verified and `ffmpeg -buildconf` LGPL audit recorded in [third-party-notices.md](third-party-notices.md).
- [ ] `STUDIOFLOW_ENABLE_FFMPEG=OFF` build passes all 9 M1+M2a QtTests with zero warnings.
- [ ] `STUDIOFLOW_ENABLE_FFMPEG=ON` build passes all 10 QtTests (including `test_media_ffmpeg` across all 11 fixture categories above) with zero warnings.
- [ ] Backend CI remains green.
- [ ] Zero M2c code (`AssetSyncAdapter`, `BackendClient` mutations, `RelinkAssetCommand`, UI wiring) introduced.
