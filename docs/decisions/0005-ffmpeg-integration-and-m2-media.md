# ADR 0005: M2 Common Types, FFmpeg Governance, Media Core Split, and `.sfpk` Format

- **Status:** Accepted for M2a (FFmpeg details govern M2b)
- **Date:** 2026-12-30

## Context

Milestone 2 (Media Ingestion & Asset Management) introduces file validation, hashing, asset registration, probing, thumbnails, waveforms, caching, relinking, and async importing. Architecture review identified five refinements to lock down before implementation:

1. `studioflow_media` must not depend on `studioflow_timeline` solely to reuse `Result<T>` / `ErrorCode` / `EntityId`.
2. Choosing a `lgpl-shared` archive name alone does not establish FFmpeg licensing or patent compliance.
3. Fast partial hashes must never be treated as proof of byte-for-byte file identity.
4. Two-lane async imports need explicit backpressure, deduplication, and decoupled primary vs. derived artifact status.
5. The `.sfpk` binary waveform format requires a complete byte-level specification and safety limits before implementation.

## Decisions

1. **Extract `studioflow_common` (`EntityId`, `ErrorCode`, `EngineError`, `Result<T>`):** Add `UnsupportedFormat`, `CorruptMedia`, `MediaOffline`, `Cancelled`, and `ProbeFailed` to `studioflow::common::ErrorCode`. Both `studioflow_timeline` and `studioflow_media` depend on `studioflow_common`; keep media-specific diagnostic sub-codes inside `studioflow_media`. Retain `using` aliases in `studioflow::timeline` for M1 compatibility.
2. **Split `studioflow_media` (FFmpeg-free) from `studioflow_media_ffmpeg` (M2b, optional):** Core validation, hashing, registry, `.sfpk` waveform format, cache, relinker, and pipeline build and pass tests with `Qt6::Core` alone (`STUDIOFLOW_ENABLE_FFMPEG=OFF`).
3. **Strict FFmpeg LGPL provenance & separate patent review (M2b):** Pin an exact release URL (never `latest`), verify SHA-256 before extraction, audit `ffmpeg -buildconf` for absence of `--enable-gpl`/`--enable-nonfree` and GPL/nonfree libraries, preserve corresponding source & license notices in [third-party-notices.md](../third-party-notices.md), and keep codec/patent licensing as a separate pre-release commercial gate.
4. **Two-stage identity rules:** File path is location only (never identity). Fast hash is a candidate/duplicate hint only (never proof of equality). Full SHA-256 is content identity and cache validation key. Modified files are flagged `ModifiedOnDisk` without silently overwriting original identity. Relinking requires stronger evidence than filename alone.
5. **Hardened two-lane async pipeline:** Bounded queues with explicit backpressure, per-job and shutdown cancellation, streaming bounded-RAM processing, atomic `QSaveFile` sidecar writes, deduplication for `(assetId, artifactKind)`, and independent primary `MediaAvailability` vs. per-artifact `DerivedArtifactStatus`.
6. **Specified `.sfpk` v1 binary waveform format:** Little-endian 32-byte header (`"SFPK"`, version `1`, `sampleRate`, `channels`, `totalFrames`, `numLevels`, `headerChecksum` or trailing CRC32 IEEE 802.3), 24-byte level descriptors, strict max file size (`256 MiB`) / channels (`32`) / levels (`16`) / buckets per level (`16,777,216`), explicit corruption/truncation/version rejection, and cache keys incorporating source hash + generator parameters.
7. **External `%LOCALAPPDATA%\StudioFlow\cache\<project-id>\` cache:** Keep disposable artifacts strictly outside `.sfproj/`.

## Consequences

- **Positive:** Clean acyclic dependency graph (`studioflow_common` at root), FFmpeg-free M2a verification, provable provenance and compliance workflow for M2b, safe relinking, and corruption-resistant waveform caching.
- **Trade-offs:** Small extra refactor to extract `studioflow_common` during M2a and strict manifest/audit bookkeeping when onboarding FFmpeg in M2b.
