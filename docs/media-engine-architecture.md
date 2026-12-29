# StudioFlow Windows Media Engine Architecture

This document designs the **client-side editing and playback engine** for the Windows desktop application (`desktop/`) prior to implementation. It defines module boundaries, threading rules, exact time math, data models, A/V synchronization, GPU preview compositing, project serialization, and undo/redo command semantics.

> **Status:** **Phase M1 complete & CI-verified** (`desktop/engine/{time,timeline,commands,project}`, 5/5 QtTest suites green on Windows MSVC x64 + Qt 6.8.1). **Phase M2 architecture plan:** see [m2-media-ingestion-architecture.md](m2-media-ingestion-architecture.md) and [ADR 0005](decisions/0005-ffmpeg-integration-and-m2-media.md). Phases M3–M6 remain design blueprint only.

---

## 1. Goals, Non-Goals & Constraints

### Goals
- **Frame-accurate non-linear editing (NLE)** across film, PAL, NTSC fractional (`23.976`, `29.97`, `59.94`), and high-frame-rate sources without cumulative floating-point drift.
- **Smooth real-time Windows playback** using hardware-accelerated decode (**D3D11VA**), GPU compositing (**Direct3D 11 / Qt RHI**), and low-latency audio (**WASAPI**).
- **Deterministic, crash-safe editing** via immutable evaluation snapshots, ID-based undo/redo commands, and atomic project persistence.
- **Clean testability** — time math, timeline invariants, command stack, and serialization compile as pure C++20 libraries with zero FFmpeg or GUI dependency.
- **Seamless studio pipeline integration** — offline-first local editing with clean mapping to StudioFlow's FastAPI `Project`, `MediaAsset`, and `PipelineJob` APIs.

### Non-Goals for v1
- Full node-based VFX/compositing graph, 3D cameras, or advanced color grading panels (leave clean shader/effect extension points instead).
- Variable-speed bezier time-remapping (v1 uses constant `RationalRate speed_ratio`, defaulting to `1/1`).
- Live multi-user simultaneous timeline CRDT editing (v1 uses sequence revision checkout/save against the backend).
- Linux/macOS hardware backends (keep interfaces abstract for future VA-API / VideoToolbox + PipeWire / CoreAudio implementations).

### Version & Licensing Alignment
- **Qt version note:** The foundation `desktop/CMakeLists.txt` requires Qt `6.5`, while CI targets Qt `6.8.1`. Using `QQuickRhiItem` for Direct3D 11 preview rendering requires bumping the minimum Qt requirement to **`6.7+` (recommended `6.8 LTS`)** when Phase M4 starts.
- **FFmpeg licensing note:** Target an **LGPL-compatible** FFmpeg build (shared DLLs, no `--enable-gpl` components such as `libx264`/`libx265`) for commercial distribution; rely on hardware encoders (NVENC/QSV/AMF) or Media Foundation / external licensed encoders where needed.

---

## 2. Module Layout & Threading Architecture

### Proposed Library Decomposition (`desktop/engine/`)

```text
desktop/engine/
├── time/        # studioflow_time       — RationalTime, TimeRange, Flicks ticks, mulDiv128, SMPTE timecode (pure C++20)
├── timeline/    # studioflow_timeline   — Project, Sequence, Track, Clip, Transition, invariants, SequenceSnapshot
├── commands/    # studioflow_commands   — IEditCommand, CommandStack, TransactionScope, diff/coalescing logic
├── project/     # studioflow_project    — .sfproj JSON schema, migrations, atomic save, autosave & lockfile
├── media/       # studioflow_media      — AssetRegistry, probe/import, IVideoDecoder, IAudioDecoder, FFmpeg impl, cache
├── playback/    # studioflow_playback   — Transport state machine, Clock, WASAPI output, audio mixer, frame scheduler
└── preview/     # studioflow_preview    — D3D11/QRhi compositor, YUV->RGB color shaders, QQuickRhiItem host
```

**Dependency direction (strictly acyclic):**
`time` → `timeline` → `{commands, project}` → `media` → `playback` → `preview` → `desktop/src` (QML bridge).

### Thread Ownership & Real-Time Safety

```mermaid
flowchart TB
    subgraph UI["UI / Main Thread (Qt Event Loop)"]
        QML["QML Timeline & Controls"]
        CMD["CommandStack & Edit Controller"]
        SNAP["SequenceSnapshot Publisher (shared_ptr atomic swap)"]
        QML --> CMD --> SNAP
    end

    subgraph BG["Background Worker Pools (Low Priority)"]
        PROBE["Probe / Import & Hash Workers"]
        THUMB["Thumbnail & Peak-Waveform Builders"]
        SAVE["Autosave / Async Serializer"]
    end

    subgraph Decode["Media Decode Threads"]
        VD["Video Demux + Decoder (D3D11VA / SW fallback)"]
        AD["Audio Demux + Decoder + SwrContext"]
        CACHE["Bounded LRU Frame Cache (RAM + Staging Pool)"]
        VD --> CACHE
    end

    subgraph Audio["Real-Time Audio (MMCSS 'Pro Audio')"]
        RING["Lock-Free SPSC PCM Ring Buffer"]
        MIX["Audio Mixer & Limiter"]
        WASAPI["WASAPI Render Client (Master Clock)"]
        AD --> RING --> MIX --> WASAPI
    end

    subgraph Render["Qt Scene Graph / D3D11 Render Thread"]
        SCHED["Frame Scheduler (A/V drift controller)"]
        COMP["QRhi / D3D11 Compositor (YUV->RGB, transforms, transitions)"]
        DISP["QQuickRhiItem Preview Surface"]
        CACHE --> SCHED --> COMP --> DISP
    end

    SNAP -.->|"immutable read"| VD
    SNAP -.->|"immutable read"| AD
    SNAP -.->|"immutable read"| SCHED
    WASAPI -.->|"atomic rendered sample count + device latency"| SCHED
    PROBE --> UI
    THUMB --> CACHE
    UI --> SAVE
```

### Real-Time Thread Rules
- **WASAPI / Audio mix thread:** No heap allocation, no mutex locks, no disk I/O, no logging, no Qt signal emission. Reads `SequenceSnapshot` via lock-free atomic `shared_ptr` load (or double-buffered raw snapshot retired on the UI thread) and pulls PCM from lock-free SPSC ring buffers.
- **Qt Scene Graph / Render thread:** Never invokes `avformat_open_input`, `av_seek_frame`, or blocking decode. Reads already-decoded textures/frames from the scheduler; if a frame misses its deadline, holds the prior frame and increments dropped-frame telemetry.
- **UI thread:** Never blocks on FFmpeg probes, file hashing, or decode flushes. All mutations produce a new `std::shared_ptr<const SequenceSnapshot>` using structural sharing per modified track.

---

## 3. Media Import & Asset Management

### Two-Tier Asset Model
StudioFlow separates **local editing references** from **centralized backend records** so editors can work seamlessly offline or connected to the FastAPI control plane:

| Concern | Local Engine (`AssetRegistry`) | FastAPI Backend (`media_assets`) |
| --- | --- | --- |
| Identity | Immutable `AssetId` (UUIDv4) | Optional linked `backend_asset_id` (UUIDv4) |
| Location | Canonical URI (`file:///D:/...`, `nas://...`) + relative path hint | `storage_uri` |
| Integrity | `size_bytes`, `mtime_utc`, partial fast hash (`first/middle/last 64 KiB`), optional full `checksum_sha256` | `checksum_sha256` |
| Technical metadata | Full stream descriptors, exact `AVRational` frame rates, color tags, rotation, VFR flag, timecode track | Summary `codec`, `resolution`, `duration_ms`, `metadata_json` |

### Import Pipeline
1. **Acquire & Normalize:** Accept file picker, folder scan, or drag-and-drop. Store paths internally as UTF-8 (`QString` / normalized URI); convert to UTF-16 (`wchar_t`) with `\\?\` long-path support at Win32 boundaries and pass UTF-8 directly to FFmpeg's Windows APIs.
2. **Fast Fingerprint:** Compute `(size_bytes, mtime_utc, fast_partial_hash)` synchronously on a background worker to detect duplicates and accelerate relinking; schedule full SHA-256 asynchronously when registering with the backend.
3. **Probe (`libavformat`):**
   - Extract container format, start timecode (`tmcd` stream or metadata tag), and all video/audio/subtitle streams.
   - Record video `avg_frame_rate`, `r_frame_rate`, `time_base`, pixel format, width/height, **sample aspect ratio (SAR)**, **display rotation matrix** (e.g., phone 90°/180° footage), **color primaries / transfer / matrix / range** (BT.601, BT.709, BT.2020, PQ/HLG, limited vs. full).
   - Record audio `sample_rate`, channel layout, codec, bit depth, stream start PTS.
4. **CFR vs. VFR Detection:** Sample initial packet timestamp deltas (and compare `r_frame_rate` vs. `avg_frame_rate`). If jitter exceeds a tolerance threshold (e.g., > 2% delta variance), mark `is_vfr = true` and surface a warning badge offering a **Conform to CFR / Create Proxy** action (local FFmpeg background job or remote `PipelineJob` of type `proxy_generate`).
5. **Derived Sidecar Generation (Background, Cancellable):**
   - **Audio peak waveforms (`.sfpk`):** Hierarchical mipmap peaks (`min/max` pairs per 64, 512, 4096 samples) written to local cache dir so timeline zoom renders waveforms instantaneously.
   - **Thumbnail strips:** Low-res JPEGs/WebP sprites or indexed frame cache keyed by `(AssetId, timestamp_ticks, height)`.
   - **Edit proxies (optional):** Intra-frame or short-GOP mezzanine proxy (e.g., DNxHR LB or 720p/1080p short-GOP) linked to the same `AssetId` as a variant slot.

### Availability & Relinking States
Clips never store raw file paths—only `AssetId`. Each asset carries a live `MediaAvailability`:
- `PendingProbe` → `Online` | `ProxyOnly` | `Offline` | `Error`
- Missing files render a deterministic **Media Offline** slate (showing asset name, `AssetId` prefix, and missing source timecode) without crashing playback or preventing project save.
- Relinking matches candidate folders using exact filename + `size_bytes` + partial fast hash (confirming with the user on ambiguous matches).

---

## 4. Frame-Accurate Time Representation

### Why Floating-Point & Milliseconds Fail
- Standard NTSC rates are exact fractions, **not** decimals: `23.976` is `24000/1001`, `29.97` is `30000/1001`, `59.94` is `60000/1001`.
- Accumulating `1.0 / 29.97` in IEEE-754 `double` introduces rounding drift over edits and multi-hour sequences, causing one-frame gaps, duplicated frames, or cut-point mismatches on export.
- Milliseconds (`duration_ms`) cannot evenly represent `24` fps (`41.666... ms`), `30` fps (`33.333... ms`), or `48 kHz` audio samples (`0.020833... ms`).

### Core Types (`studioflow_time`)

```cpp
// Exact rational timestamp or duration: value / timescale seconds.
struct RationalTime {
    int64_t value = 0;      // signed (allows offsets / pre-roll math)
    int64_t timescale = 1;  // strictly positive, reduced only where safe
};

// Exact rational rate (e.g. frame rate 30000/1001, speed ratio 1/1).
struct RationalRate {
    int64_t num = 24;
    int64_t den = 1;
};

// Half-open interval [start, start + duration).
struct TimeRange {
    RationalTime start;
    RationalTime duration;
};
```

### Canonical Internal Tick Base: Flicks (`705,600,000` ticks/sec)
For fast sorting, cache keys, timeline overlap checks, and audio/video drift comparisons without denominator proliferation, every `RationalTime` maps losslessly onto **Flicks (`kTicksPerSecond = 705,600,000`)** for all standard film, broadcast, NTSC, and audio rates:

| Rate | Exact Duration in Flicks | Remainder |
| --- | --- | --- |
| `24` fps | `29,400,000` ticks/frame | `0` |
| `24000/1001` fps (`23.976`) | `29,429,400` ticks/frame | `0` |
| `25` fps | `28,224,000` ticks/frame | `0` |
| `30` fps | `23,520,000` ticks/frame | `0` |
| `30000/1001` fps (`29.97`) | `23,543,520` ticks/frame | `0` |
| `50` fps | `14,112,000` ticks/frame | `0` |
| `60` fps | `11,760,000` ticks/frame | `0` |
| `60000/1001` fps (`59.94`) | `11,771,760` ticks/frame | `0` |
| `120` fps | `5,880,000` ticks/frame | `0` |
| `44,100` Hz audio | `16,000` ticks/sample | `0` |
| `48,000` Hz audio | `14,700` ticks/sample | `0` |
| `96,000` Hz audio | `7,350` ticks/sample | `0` |
| `192,000` Hz audio | `3,675` ticks/sample | `0` |

Signed `int64_t` holds `±9.22 × 10¹⁸ / 705,600,000` ≈ **±414 years** at single-tick precision.

- **Storage rule:** Serialize and expose **exact `RationalTime{value, timescale}`** (preserving arbitrary VFR/codec timebases such as `1/90000` MPEG-TS). Convert to Flicks internally for comparisons, indexing, and A/V clock math.
- **MSVC x64 128-bit rescale helper:** Because MSVC lacks GCC/Clang's `__int128`, implement a dedicated `mulDiv128(value, targetScale, sourceScale, RoundingMode)` using `_umul128` / `_udiv128` in `<intrin.h>` with explicit sign handling (on `_M_X64`), `__int128` on Clang/GCC, explicit overflow detection, and rounding modes (`Floor`, `Nearest`, `Ceil`, `Truncate`). Never perform `value * targetScale / sourceScale` in raw 64-bit integers.
- **Stream-to-timeline conversion:** Convert FFmpeg packet/frame `pts` from `stream->time_base` (subtracting `first_pts` / stream origin offset) via `mulDiv128` into Flicks, then quantize to the sequence frame index only at frame-grid snapping or display boundaries.
- **Display Timecode Formatting (read-only view layer):**
  - **SMPTE Non-Drop-Frame (NDF):** `HH:MM:SS:FF` (exact integer division by nominal frame rate).
  - **SMPTE Drop-Frame (DF):** `HH:MM:SS;FF` per SMPTE 12M for `30000/1001` (drops frame labels `00, 01` at every minute not divisible by `10`) and `60000/1001` (drops `00..03`).
  - Alternate display modes: Frames integer, `HH:MM:SS.mmm`, and Audio Samples.

### Backend Schema Alignment Note
The existing FastAPI foundation stores `projects.frame_rate: float` and `media_assets.duration_ms: int` as coarse catalog metadata. When sequence/timeline persistence is added to PostgreSQL later, a future Alembic migration should add exact rational fields (`fps_num`, `fps_den`, `duration_num`, `duration_den`, `start_timecode`) without breaking existing `/api/v1` fields.

---

## 5. Timeline Data Model

The model follows **OpenTimelineIO-aligned** hierarchy semantics so future EDL, FCPXML, OTIO, and AAF interchange adapters map naturally without distorting internal types.

```mermaid
classDiagram
    class Project {
        +UUID id
        +string name
        +AssetRegistry assets
        +Bin root_bin
        +Sequence[] sequences
    }
    class Sequence {
        +UUID id
        +string name
        +RationalRate frame_rate
        +int32 sample_rate
        +ChannelLayout channel_layout
        +Size canvas_size
        +ColorSpace color_space
        +RationalTime start_timecode
        +Track[] tracks
        +Marker[] markers
    }
    class Track {
        +UUID id
        +TrackKind kind "Video | Audio | Subtitle"
        +string name
        +bool enabled, locked, muted, solo
        +float volume_db, pan
        +Clip[] clips "sorted, non-overlapping"
        +Transition[] transitions
    }
    class Clip {
        +UUID id
        +string name
        +MediaRef media_ref "AssetId | SequenceId"
        +TimeRange source_range
        +RationalTime timeline_start
        +RationalRate speed_ratio
        +UUID? link_group_id
        +bool enabled
        +Transform transform
        +float audio_gain_db
        +EffectInstance[] effects
        +KeyframeTrack[] keyframes
        +Marker[] markers
    }
    class Transition {
        +UUID id
        +UUID outgoing_clip_id
        +UUID incoming_clip_id
        +TransitionKind kind "CrossDissolve | DipToBlack | Wipe"
        +RationalTime duration
    }
    Project *-- Sequence
    Sequence *-- Track
    Track *-- Clip
    Track *-- Transition
```

### Design Choices & Invariants
1. **Sparse sorted clips (derived gaps):** Each `Track` stores clips sorted by `timeline_start` rather than materializing explicit `Gap` objects in memory/storage. Gaps are derived on demand between consecutive clips (`[clip[i].end(), clip[i+1].start())`). This keeps free-form NLE moves simple and eliminates gap-merging bugs while maintaining O(log N) binary-search lookup at any playhead time `t`.
2. **Linked A/V clips via `link_group_id`:** Importing a video file with audio creates a Video `Clip` and Audio `Clip` sharing a `link_group_id` UUID. Move, razor-split, and delete commands propagate across linked clips unless the user explicitly unlinks them or holds a temporary override modifier.
3. **Nested sequences (`MediaRef` variant):** A clip may reference either an `AssetId` or a `SequenceId` (compound clip / pre-comp), validated against cycles using DFS on insertion.
4. **Track ordering semantics:** Video tracks composite bottom-to-top (`index 0` = lowest layer, highest index = top overlay). Audio tracks sum into the sequence master bus.
5. **Enforced invariants (verified after every command and on load):**
   - `clip.source_range.duration > 0` and `clip.timeline_duration() > 0`.
   - `clip[i].timeline_end() <= clip[i+1].timeline_start()` (strict non-overlap per track).
   - `speed_ratio.num > 0 && speed_ratio.den > 0` in v1.
   - `Transition` (M1 model): `id` must be non-empty and unique per track, `duration` must be valid and strictly positive (`> 0`), `outgoing_clip_id` and `incoming_clip_id` must both exist on the **same track**, and `outgoing_clip_id != incoming_clip_id`. *(Clip adjacency, media-handle coverage, and overlap-window semantics are intentionally deferred to M4/M5 rather than guessed in M1.)*
   - No cyclic `SequenceId` nesting.
   - **Speed-ratio precision (M1 semantics):** `RationalTime::scale` preserves the input `timescale` and rounds via `mulDiv128(..., RoundingMode::Nearest)` (half away from zero). Exact multiples (`1/1`, `1/2` slow-mo, even durations at `2/1`, `3/2` on multiples of `3`) are lossless; odd/fractional non-exact cases (e.g., `47/24` at `2/1` → `24/24`) round cleanly rather than widening `timescale` silently. Callers needing higher precision can rescale to Flicks (`705,600,000` ticks/s) prior to scaling.
6. **Immutable `SequenceSnapshot`:** On commit, generate a lightweight `std::shared_ptr<const SequenceSnapshot>` reusing unchanged `std::shared_ptr<const TrackSnapshot>` instances (structural sharing). Decode, audio mix, and render threads read snapshots lock-free with zero tearing during active edits.

---

## 6. Video Decoding & Playback

### Abstract Decoder Boundaries
Core playback depends only on narrow interfaces (`studioflow_media`) so unit/integration tests can run with deterministic synthetic generators (SMPTE color bars + frame-number burn-in + 1 kHz sync beep) without real video files:

- `IVideoDecoder`: `open(MediaSource)`, `seek(RationalTime target)`, `decodeNext() -> DecodeResult`, `flush()`, `info() -> StreamInfo`.
- `IAudioDecoder`: `open(MediaSource)`, `seek(RationalTime target)`, `readSamples(float* out, size_t maxFrames) -> size_t`, `flush()`.

### Separate Demux Contexts for Video and Audio
The FFmpeg backend **always opens separate `AVFormatContext` instances** for video and audio streams of the same clip (even from the same container file). Sharing one demuxer across concurrent threads introduces packet-interleave head-of-line blocking, seek race conditions, and complex locking.

### Windows Hardware Decode (`D3D11VA`) & Fallback
1. Create or share a Direct3D 11 device compatible with Qt Quick's Windows `QRhi` backend.
2. Enable **`ID3D10Multithread::SetMultithreadProtected(TRUE)`** immediately so concurrent decode and scene-graph render calls remain thread-safe.
3. Configure `AV_HWDEVICE_TYPE_D3D11VA` via `av_hwdevice_ctx_create_derived` / `AVD3D11VADeviceContext`.
4. **Zero-copy path:** Decoded `AV_PIX_FMT_D3D11` frames carry an `ID3D11Texture2D` array + slice index (`NV12` 8-bit or `P010` 10-bit). Copy or bind the slice to a compositor texture promptly so FFmpeg's fixed-size D3D11VA surface pool is never exhausted by long-lived LRU cache entries.
5. **Automatic software fallback:** If hardware init fails, codec/profile is unsupported (e.g., 10-bit 4:2:2 H.264, ProRes, DNxHR), or the GPU reports `DXGI_ERROR_DEVICE_REMOVED` / `TDR` reset, transparently fall back to multi-threaded CPU decoding (`AVFrame` YUV upload to GPU) and raise a non-fatal status indicator.

### Seek, Scrub & Reverse Playback Strategy
- **Forward sequential play:** Read packets sequentially, feed decoder, order output frames by `best_effort_timestamp` (handles B-frame reordering).
- **Random seek:** Call `av_seek_frame(..., AVSEEK_FLAG_BACKWARD)` to the preceding keyframe (IDR), then decode forward silently discarding frames until `pts <= target < next_pts`.
- **Coalesced scrubbing:** Use a single atomic **"latest target wins"** scrub slot instead of queueing every mouse-move event. During rapid drag, optionally set `AVDISCARD_NONREF` / keyframe-only preview; once the pointer pauses for ~80 ms or releases, perform an exact frame settle.
- **Reverse playback:** Decode whole GOP chunks forward into a bounded GOP frame buffer, then step backward in O(1) without re-seeking to the keyframe on every frame.
- **Bounded LRU Frame Cache:** Keyed by `(AssetId, stream_index, source_pts_ticks, proxy_tier, scale_factor)`. Enforces configurable RAM budget (default `1–2 GiB`) and GPU staging surface limit with pre-allocated buffer pooling to minimize 4K/8K heap churn.

---

## 7. Audio/Video Synchronization

### Master Clock Hierarchy
1. **Audio Master Clock (default during playback):** Driven by **WASAPI** `IAudioClock::GetPosition` converted to exact Flicks, compensated by hardware/shared-mode device latency (`IAudioClient::GetStreamLatency` + queued ring-buffer frames). Human hearing detects a 1 ms audio glitch immediately, whereas a held or dropped video frame is far less noticeable.
2. **Monotonic Wall Clock (`std::chrono::steady_clock` / `QPC`):** Used automatically when no audio device is available, audio initialization fails, or during non-1x shuttle / reverse playback / scrubbing.
3. **External Sync (future):** Optional LTC/genlock/SDI master clock for broadcast playout.

### Transport State Machine

```mermaid
stateDiagram-v2
    [*] --> Stopped
    Stopped --> Preroll : Play (t)
    Paused --> Preroll : Play
    Preroll --> Playing : audio buffer >= threshold AND first video frame ready
    Playing --> Paused : Pause
    Playing --> Stopped : Stop
    Paused --> Scrubbing : Begin Scrub
    Playing --> Scrubbing : Begin Scrub
    Scrubbing --> Paused : End Scrub (exact settle)
    Scrubbing --> Preroll : Resume Play
    Preroll --> Paused : Cancel / Seek Error
    Paused --> Paused : Step +/- 1 Frame
```

Entering **`Preroll`** before **`Playing`** fills the audio ring buffer to target depth (e.g., `80–120 ms`) and guarantees the initial target video frame is ready in the compositor, preventing A/V drift or stutter on the first beat after pressing Space.

### Drift Correction Policy
At each display refresh, compute `drift = video_frame_pts - master_audio_clock` (in Flicks):

| Condition | Action |
| --- | --- |
| `\|drift\| <= 0.5 * frame_duration` | Normal: display frame on schedule. |
| `drift > +0.5 * frame_duration` (video early) | Hold previous displayed frame until master clock catches up. |
| `-2.5 * frame_duration <= drift < -0.5 * frame_duration` (slightly late) | Display immediately to catch up without dropping. |
| `drift < -2.5 * frame_duration` (severely late / stall) | Drop non-displayed frames in queue (optionally skip non-reference decode if CPU-bound) and increment `dropped_frames` telemetry. |

- **Target lip-sync tolerance:** Within **±1 frame** (≤ `±16.7 ms` at 60 fps, ≤ `±41.7 ms` at 24 fps), holding inside the **±0.5 frame** deadband during steady playback (≤ `±8.3 ms` at 60 fps, ≤ `±20.8 ms` at 24 fps).
- **Audio integrity:** Never pitch-bend or time-stretch audio to chase video lag. Apply short micro-fades (`2–5 ms` linear/equal-power ramp) on play/pause/seek/underrun/hard clip boundaries to prevent audible clicks and pops.

### Audio Mixing & WASAPI Output
- Run WASAPI output thread under MMCSS **`"Pro Audio"`** priority; register for **`IMMNotificationClient`** events so unplugging headphones or changing the Windows default output device triggers clean hot-reinit without crashing playback.
- Internal mix format: `32-bit float` planar/interleaved at the sequence `sample_rate` (resampled per clip via `libswresample` only when source rate differs), mixed per sample slice across enabled/soloed tracks with `volume_db`, equal-power pan law (`-3 dB` center), and a soft-knee master peak limiter.
- Apply a calibrated `display_latency_offset_ticks` bias so swapchain presentation latency and audio buffer latency stay aligned.

---

## 8. Preview Pipeline (Direct3D 11 / Qt Quick RHI)

### Compositor Render Graph
For each presentation tick at playhead `t`:
1. **Layer gather:** Query `SequenceSnapshot` for all enabled video clips covering `t`, ordered bottom-to-top (recursing into nested sequences when encountered).
2. **Fetch frames:** Resolve cached/decoded GPU texture (or offline/error slate) per layer.
3. **Per-layer shader pass** (linear-light intermediate target `R16G16B16A16_FLOAT` when HDR/transitions are active, or `RGBA8` fast path for SDR 8-bit preview):
   - YUV→RGB matrix conversion selected dynamically from stream metadata (**BT.601 / BT.709 / BT.2020**) and range (**Limited 16–235 vs. Full 0–255**).
   - Rotation matrix + SAR/PAR aspect correction + clip `Transform` (position, scale, rotation, crop) + opacity.
4. **Transition pass:** When evaluating a `Transition`, sample both outgoing and incoming layer targets through the transition shader (`CrossDissolve`, `DipToBlack`, `Wipe`).
5. **Color / Display transform:** Apply basic LUT/exposure hooks and SDR tone-map / sRGB output transform into the Qt-visible preview texture (HDR10 PQ swapchain planned as a future toggle).
6. **Non-baked UI overlays:** Safe-area guides, selection bounding boxes, waveforms, and timecode burn-ins render in QML above the preview texture so cached video frames stay clean.

### Qt 6 Integration Strategy
- Host the preview surface via **`QQuickRhiItem`** (available in Qt `6.7+`; aligns with the project's Qt `6.8.1` CI target).
- Under Windows Direct3D 11, Qt's Scene Graph drives `QQuickRhiItemRenderer::render()`, keeping preview compositing synchronized with QML VSync and DPI scaling with zero CPU readback.
- **Deterministic single-frame stepping** (`Left`/`Right`, `J`/`K`/`L`): bypasses the audio clock, requests exact frame `t ± 1 frame` (snapped to sequence frame grid), and triggers one `update()` pass.

### Adaptive Preview Quality & Telemetry
- Resolution scale selector: `Full`, `1/2`, `1/4`, `Auto` (automatically steps down if sustained dropped-frame rate exceeds threshold during playback).
- Playback source toggle: `Prefer Proxy` vs. `Original Media`.
- Diagnostics overlay / status bar telemetry: target FPS, presented FPS, dropped frames, audio underruns, active decode backend (`D3D11VA` / `SW`), cache hit rate, RAM/VRAM usage.

---

## 9. Project Serialization

### Package Layout (`.sfproj`)
Keep authoritative project definitions **strictly separate** from disposable machine-local caches and proxies:

```text
HorizonLaunch.sfproj/
├── project.sfproj.json         # Authoritative human-diffable project document
├── autosaves/                  # Rotating ring of timestamped recovery snapshots
│   ├── autosave-20261230-0010.sfproj.json
│   └── ...
└── .session.lock               # Active PID + timestamp (deleted on clean close)
```

*(Waveforms `.sfpk`, thumbnails, and proxy renders live in `%LOCALAPPDATA%\StudioFlow\cache\<project-id>\` so project folders remain small, portable, and safe to archive or sync.)*

### Schema Rules
- Explicit monotonic `schema_version` (integer, starting at `1`) + `engine_version` + UTC ISO 8601 `created_at` / `updated_at`.
- **Exact rational JSON encoding** — never bare floats for timestamps, durations, or frame rates:
  ```json
  {
    "schema_version": 1,
    "project_id": "5b6c4a0d-...",
    "name": "Horizon Launch Film",
    "assets": [
      {
        "id": "8e1f...",
        "backend_asset_id": "3a92...",
        "display_name": "A001_C004.mov",
        "uri": "file:///D:/Footage/A001_C004.mov",
        "relative_hint": "../Footage/A001_C004.mov",
        "fingerprint": { "size_bytes": 1024000000, "fast_hash": "..." },
        "probe": { "frame_rate": { "num": 24000, "den": 1001 }, "is_vfr": false }
      }
    ],
    "sequences": [
      {
        "id": "91de...",
        "name": "Main Edit",
        "frame_rate": { "num": 24000, "den": 1001 },
        "sample_rate": 48000,
        "canvas": { "width": 3840, "height": 2160 },
        "start_timecode": { "value": 86400, "timescale": 24 },
        "tracks": [
          {
            "id": "c410...",
            "kind": "video",
            "name": "V1",
            "clips": [
              {
                "id": "f002...",
                "asset_id": "8e1f...",
                "source_range": {
                  "start": { "value": 24024, "timescale": 24000 },
                  "duration": { "value": 120120, "timescale": 24000 }
                },
                "timeline_start": { "value": 0, "timescale": 24000 },
                "speed_ratio": { "num": 1, "den": 1 }
              }
            ]
          }
        ]
      }
    ]
  }
  ```
- **Forward compatibility:** Preserve unrecognized JSON keys per object in an `extra_fields` bag so minor version downgrades do not silently strip studio metadata.
- **Schema migrations:** Pure chained upgraders (`migrate_v1_to_v2`, `migrate_v2_to_v3`, ...) execute in memory on load. Before overwriting an older-version file on disk, write a `.v<old>.bak` backup copy.

### Atomic Save & Crash Recovery (Windows)
1. Serialize JSON in memory (or from immutable snapshot on background thread).
2. Write to a sibling temporary file in the **same directory** (same NTFS volume) using **`QSaveFile`** (or Win32 `CreateFileW` + `FlushFileBuffers` + `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`).
3. Commit atomically so power loss or crash can never leave a half-written `project.sfproj.json`.
4. **Autosave:** Every 2 minutes when dirty (or after sustained idle following edits), rotate the last N autosave snapshots.
5. **Recovery lockfile:** Detect stale `.session.lock` on launch (verify PID no longer running) and offer one-click restore from the newest valid autosave.

### Backend Sync & Interchange Roadmap
- Native `.sfproj` sequences map cleanly to future FastAPI endpoints (`POST /api/v1/projects/{id}/sequences`, revisioned JSONB snapshots).
- Future interchange importers/exporters (OTIO, FCPXML, CMX 3600 EDL, AAF) sit behind `project/interchange/` adapters without altering the core schema.

---

## 10. Undo/Redo Command Architecture

### Core Design (`studioflow_commands`)
Build a small, pure-C++20 **`CommandStack`** inside `studioflow_commands` (zero `QtGui`/`QtWidgets` dependency, directly unit-testable with `Qt6::Test`), wrapped by a thin `QObject` bridge exposing `canUndo`, `canRedo`, `undoText`, `redoText`, and `isDirty` to QML.

```cpp
class IEditCommand {
public:
    virtual ~IEditCommand() = default;
    virtual EditResult execute(ProjectState &state) = 0;
    virtual EditResult undo(ProjectState &state) = 0;
    virtual std::string label() const = 0;
    virtual int mergeId() const { return -1; }
    virtual bool tryMergeWith(const IEditCommand &next) { return false; }
    virtual std::optional<TimeRange> affectedRange() const { return std::nullopt; }
};
```

### Rules for Correctness
1. **ID-based targeting only:** Commands reference `SequenceId`, `TrackId`, `ClipId`, `AssetId` — never raw pointers or vector indices that become invalid after insertions or deletions.
2. **Minimal diff snapshots (no fragile inverse math):** Store compact before/after value copies of only the affected entities (e.g., modified `Clip` structs or single-track clip slice), rather than attempting inverse math on ripple edits or cloning the entire project. Undo/redo restores bit-identical `RationalTime` and metadata values in KB of memory per command.
3. **Invariant verification on commit:** `CommandStack::push` validates affected track invariants; if `execute()` returns an error or violates invariants, reject the command without corrupting history.
4. **Atomic compound transactions (`TransactionScope`):** Multi-step operations (e.g., *Ripple Delete Linked A/V*, *Split All Unlocked Tracks*, *Import & Place*) execute inside a named `MacroCommand`. If any inner step fails, previously executed inner commands unwind in reverse order.
5. **Coalescing continuous edits:** Rapid tweaks (volume knob drag, transform nudge, opacity slider) share a `mergeId()` and fold into a single undo entry within one active gesture.
6. **Drag preview vs. commit:** During timeline clip dragging or edge trimming, the UI renders a transient preview overlay without pushing onto `CommandStack`; mouse-up pushes **one** command (`MoveClipsCommand` / `TrimClipCommand`), and pressing `Esc` cancels cleanly.
7. **Clean-index save tracking:** Maintain `m_savedIndex` (matching stack position at last save). Undoing back to `m_savedIndex` automatically clears the unsaved indicator (`*`). Executing a new command after undoing clears the redo branch and sets `m_savedIndex = -1` if it sat in the discarded branch.
8. **Surgical invalidation:** Commands return `affectedRange()` so only impacted track snapshots, thumbnail slices, and audio mix cache windows rebuild—not the entire sequence.

### Planned Initial Command Set
- `ImportAssetsCommand`, `RemoveAssetsCommand`, `RelinkAssetCommand`
- `AddTrackCommand`, `RemoveTrackCommand`, `SetTrackPropsCommand` (mute/solo/lock/volume/pan)
- `InsertClipCommand`, `MoveClipsCommand`, `TrimClipCommand`, `SlipClipCommand`, `SplitClipCommand` (razor), `DeleteClipsCommand` (lift & ripple), `SetClipLinkCommand`, `SetClipTransformCommand`, `SetClipAudioGainCommand`
- `AddTransitionCommand`, `UpdateTransitionCommand`, `RemoveTransitionCommand`
- `AddMarkerCommand`, `MoveMarkerCommand`, `RemoveMarkerCommand`

---

## 11. Failure Modes & Mitigations

| Failure Mode | Mitigation |
| --- | --- |
| **Variable Frame Rate (VFR) mobile/screen recordings** | Flag `is_vfr` during probe; map packets via exact stream timebase; recommend CFR proxy conform for frame-exact cuts. |
| **D3D11 device lost / GPU driver TDR reset** | Catch `DXGI_ERROR_DEVICE_REMOVED`/`RESET`; recreate D3D11 device & textures and fall back to software decode if needed without losing timeline state. |
| **Audio device unplugged or sample-rate switch** | Handle `IMMNotificationClient` callbacks; fall back temporarily to monotonic wall clock while reinitializing WASAPI cleanly. |
| **D3D11VA surface pool exhaustion** | Never retain raw FFmpeg HW surfaces inside the long-lived LRU cache; copy/transfer to compositor-owned staging pool immediately. |
| **Corrupt/truncated media file or missing codec** | Isolate probe errors per asset (`MediaAvailability::Error`); show slate placeholder without aborting project load or playback of other clips. |
| **Out-of-RAM / Out-of-VRAM on 4K/8K timelines** | Enforce strict byte budgets on frame/staging caches with LRU eviction and automatic preview scale step-down. |
| **Project opened with moved footage / different drive letter** | Match via `relative_hint` and `(size_bytes, fast_hash)` relink wizard; keep offline clips intact. |
| **Mid-save power loss or crash** | `QSaveFile` / `MoveFileExW` atomic replace + rotating autosaves + `.session.lock` recovery prompt. |

---

## 12. Phased Implementation Roadmap & Testing Strategy

| Phase | Scope | Verification Gate |
| --- | --- | --- |
| **M1 — Pure Core** | `time`, `timeline`, `commands`, `project` (no FFmpeg, no GUI). | Property tests on `mulDiv128` & Flicks conversions; SMPTE DF/NDF test vectors (`29.97`, `59.94`); timeline overlap/cycle invariants; command fuzz tests asserting bit-identical undo/redo; `.sfproj` round-trip, atomic save, and v1→v2 migration tests. |
| **M2 — Media Ingest & Software Decode** | `media` (`AssetRegistry`, FFmpeg probe, separate video/audio `AVFormatContext`, LRU cache, peak waveform `.sfpk`). | Probe fixtures (CFR 24/25/29.97, VFR, rotated MP4, 48 kHz WAV, corrupt file); synthetic test-pattern decode accuracy test (verify exact frame index at random seeks). |
| **M3 — Audio Output & A/V Sync** | `playback` (WASAPI MMCSS thread, lock-free SPSC ring buffer, mixer, transport `Preroll`, master clock drift controller). | Headless **beep-and-flash sync test** verifying audio peak and white-flash frame land within **±1 frame** across seeks, pauses, and cuts; zero allocation audit on mix loop; device unplug recovery check. |
| **M4 — D3D11VA & Preview Compositor** | `preview` (`QQuickRhiItem`, bump minimum Qt to `6.7+`/`6.8 LTS`, D3D11VA zero-copy, BT.601/709/2020 shaders, transitions). | Visual golden-frame tests (color bars range check, rotation/PAR, cross-dissolve midpoint); sustained 1080p/4K playback telemetry test; forced SW fallback check. |
| **M5 — Interactive QML Timeline** | Timeline canvas, playhead scrub (coalesced latest-target-wins), drag/trim/razor gestures, linked A/V, undo/redo menu integration. | Manual & automated QML gesture tests; verify dragging across 100+ px creates exactly 1 undo entry and `Esc` cancels cleanly. |
| **M6 — Proxy & Backend Integration** | Local/remote proxy switching (`PipelineJob` `proxy_generate`), sequence revision sync with FastAPI/PostgreSQL. | End-to-end integration test with Docker Compose PostgreSQL + FastAPI backend verifying asset linking and sequence revision round-trip. |
