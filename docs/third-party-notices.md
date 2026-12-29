# Third-Party Notices & Compliance Checklist

> **Status:** Pre-M2b placeholder. No FFmpeg binaries are currently bundled, linked, or downloaded by StudioFlow (M1 and M2a are pure C++20 / Qt 6).

## Planned Dependency: FFmpeg (M2b)

Before merging M2b (FFmpeg integration), every item below **must** be completed and recorded here:

### Provenance Record (Fill in M2b)
- **Archive URL (exact pinned release, never `latest`):** `TBD`
- **Release Tag / FFmpeg Version / Commit SHA:** `TBD`
- **Archive Filename:** `TBD`
- **Verified SHA-256 Checksum:** `TBD`
- **License Variant:** `lgpl-shared` (LGPL v2.1+ dynamic DLLs only)
- **Corresponding Source Archive / Commit URL:** `TBD`

### Build Configuration Audit (Required in M2b)
- [ ] Run `ffmpeg -version` / `ffmpeg -buildconf` on the pinned archive and capture output.
- [ ] Confirm `--enable-shared` is present.
- [ ] Confirm `--enable-gpl` is **absent**.
- [ ] Confirm `--enable-nonfree` is **absent**.
- [ ] Confirm no GPL-only or nonfree libraries are linked (`libx264`, `libx265`, `libxvid`, `libfdk-aac`, `libvidstab`, etc.).
- [ ] Record the exact DLL list shipped alongside `studioflow.exe` (`avformat-*`, `avcodec-*`, `avutil-*`, `swscale-*`, `swresample-*`).

### Commercial Distribution Compliance Checklist (Pre-Release)
- [ ] Ship FFmpeg as replaceable dynamic/shared DLLs (no static linking into proprietary binaries without relinkable object files).
- [ ] Bundle the full LGPL v2.1 (or v3, matching actual build flags) license text and copyright notice in the installer and Help → About dialog.
- [ ] Preserve/provide corresponding source code offer matching the exact pinned FFmpeg version and build flags.
- [ ] **Separate legal/patent review:** LGPL compliance covers software copyright only; conduct an independent **codec and patent licensing review** (e.g., H.264/AVC, H.265/HEVC, AAC, MPEG) prior to any commercial distribution.

## Other Runtime Dependencies (Foundation & M1/M2a)
- **Qt 6 (Core, Gui, Qml, Quick, QuickControls2, Network, Test):** Track Qt license selection (LGPLv3 dynamic linking vs. commercial Qt license) prior to distribution.
- **FastAPI / SQLAlchemy / Alembic / psycopg / Pydantic (Backend):** MIT / BSD / Apache-2.0 / LGPLv3 (`psycopg`) — verify frozen versions on release.
