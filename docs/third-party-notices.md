# Third-Party Notices & Compliance Checklist

> **Status:** FFmpeg `n8.1.3-1018-g945159fc5b-20261130` archive downloaded, SHA-256 verified, and audited via `ffversion.h`, `pkgconfig/*.pc`, `LICENSE.txt`, embedded configure flags, and PE import tables (2026-12-30). Local execution of `ffmpeg.exe` was blocked by workstation Windows Application Control policy; the `desktop-windows-ffmpeg` CI job additionally executes `ffmpeg.exe -version` and `ffmpeg.exe -buildconf` directly on `windows-latest` as a mandatory gate before building `studioflow_media_ffmpeg`.

## Bundled / Optional Dependency: FFmpeg (M2b, `STUDIOFLOW_ENABLE_FFMPEG=ON`)

### Verified Provenance Record
- **Upstream repository:** `FFmpeg-Builds/FFmpeg-Builds` (formerly `BtbN/FFmpeg-Builds`)
- **Pinned release tag:** `autobuild-2026-11-30-12-45` (month-end build, 2-year retention; never uses rolling `latest` or 14-day daily tags)
- **Archive filename:** `ffmpeg-n8.1.3-1018-g945159fc5b-win64-lgpl-shared-8.1.zip`
- **Archive size:** `81,589,449` bytes
- **Exact download URL:** `https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases/download/autobuild-2026-11-30-12-45/ffmpeg-n8.1.3-1018-g945159fc5b-win64-lgpl-shared-8.1.zip`
- **Verified SHA-256:** `ee25bbe9f737686b2184ff119cada3f3db3371e73d9a5839c63feaee84537d4e`
- **FFmpeg version (`FFMPEG_VERSION`):** `n8.1.3-1018-g945159fc5b-20261130` (commit `945159fc5b`)
- **Applicable license:** **GNU Lesser General Public License Version 3 (LGPL v3, 29 June 2007)** — confirmed by bundled `LICENSE.txt` and `--enable-version3` in build configuration (no `--enable-gpl`, no `--enable-nonfree`).
- **Corresponding source availability:** Official FFmpeg Git commit `945159fc5b` (branch `release/8.1`) and build scripts at `https://github.com/FFmpeg-Builds/FFmpeg-Builds` (tag `autobuild-2026-11-30-12-45`).

### Build Configuration Audit
- **Required flags verified:** `--enable-shared` (`--disable-static`), `--enable-version3`.
- **Prohibited flags verified absent:** `--enable-gpl`, `--enable-nonfree`.
- **Prohibited GPL/nonfree libraries verified absent / explicitly disabled:** `libx264` (`--disable-libx264`), `libx265` (`--disable-libx265`), `libxavs2` (`--disable-libxavs2`), `libxvid` (`--disable-libxvid`), `libfdk-aac` (`--disable-libfdk-aac`), `libvidstab` (`--disable-libvidstab`), `librubberband` (`--disable-librubberband`), `libzvbi` (`--disable-libzvbi`), `libdvdread`, `libdvdnav`, `libdavs2`, `avisynth`, `frei0r`, `whisper`.
- **Full embedded configure string (from `avutil-60.dll`):**
  ```text
  --prefix=/ffbuild/prefix --pkg-config-flags=--static --pkg-config=pkg-config --cross-prefix=x86_64-w64-mingw32- --arch=x86_64 --target-os=mingw32 --enable-version3 --disable-debug --enable-shared --disable-static --disable-w32threads --enable-pthreads --enable-iconv --enable-zlib --enable-libxml2 --enable-libvmaf --enable-fontconfig --enable-libharfbuzz --enable-libfreetype --enable-libfribidi --enable-lcms2 --enable-vulkan --enable-libshaderc --enable-libdav1d --enable-libvorbis --enable-librav1e --enable-librsvg --disable-libxcb --disable-xlib --disable-libpulse --enable-gmp --enable-lzma --enable-liblcevc-dec --enable-opencl --enable-amf --enable-libaom --disable-avisynth --enable-chromaprint --disable-libdavs2 --disable-libdvdread --disable-libdvdnav --disable-libfdk-aac --enable-ffnvcodec --enable-cuda-llvm --disable-frei0r --enable-libgme --enable-libkvazaar --enable-libaribb24 --enable-libaribcaption --enable-libass --enable-libbluray --enable-libjxl --enable-libmp3lame --enable-libopus --enable-libplacebo --enable-librist --enable-libssh --enable-libtheora --enable-libvpx --enable-libwebp --enable-libzmq --enable-lv2 --enable-libvpl --enable-openal --enable-liboapv --enable-libopencore-amrnb --enable-libopencore-amrwb --enable-libopenh264 --enable-libopenjpeg --enable-libopenmpt --disable-librubberband --enable-schannel --enable-sdl2 --enable-libsnappy --enable-libsoxr --enable-libsrt --enable-libsvtav1 --enable-libtwolame --enable-libuavs3d --disable-libdrm --enable-vaapi --enable-vapoursynth --disable-libvidstab --enable-libvvenc --disable-whisper --disable-libx264 --disable-libx265 --disable-libxavs2 --disable-libxvid --enable-libzimg --disable-libzvbi --extra-cflags=-DLIBTWOLAME_STATIC --extra-cxxflags= --extra-libs=-lgomp --extra-ldflags=-pthread --extra-ldexeflags= --cc=x86_64-w64-mingw32-gcc --cxx=x86_64-w64-mingw32-g++ --ar=x86_64-w64-mingw32-gcc-ar --ranlib=x86_64-w64-mingw32-gcc-ranlib --nm=x86_64-w64-mingw32-gcc-nm --extra-version=20261130
  ```

### Linked DLLs & PE Dependency Audit
StudioFlow's `studioflow_media_ffmpeg` links **only** these 5 shared libraries (excluding `avdevice-62.dll` and `avfilter-11.dll`, which are not linked or required at runtime):

| DLL | pkg-config Version | Size (bytes) | Non-OS PE Imports |
| --- | --- | --- | --- |
| `avutil-60.dll` | `60.26.104` | `3,026,432` | *(none — Windows OS / UCRT only)* |
| `swresample-6.dll` | `6.3.104` | `749,568` | `avutil-60.dll` |
| `swscale-9.dll` | `9.5.104` | `12,972,032` | `avutil-60.dll` |
| `avcodec-62.dll` | `62.28.104` | `93,880,832` | `avutil-60.dll`, `swresample-6.dll` |
| `avformat-62.dll` | `62.12.104` | `19,947,520` | `avcodec-62.dll`, `avutil-60.dll` |

- Note: Third-party libraries (e.g., `libdav1d`, `libopus`, `libvpx`, `libmp3lame`, `libopenh264`, `libopencore-amr*`, `gmp`, `libsoxr`, `libzimg`, `libxml2`, etc.) are statically linked into FFmpeg DLLs by BtbN (`--pkg-config-flags=--static`). Note also `--extra-libs=-lgomp` (GCC OpenMP runtime library with GCC Runtime Library Exception).
- **Pre-release commercial audit note:** Review static dependency licenses (including `libaribb24`, `gmp`, `libopencore-amr*`, `libgomp`, and LGPLv3 relinking obligations) and perform an **independent codec/patent licensing review** (H.264/AVC, H.265/HEVC, AAC, MPEG, etc.) prior to any commercial distribution.

### Commercial Distribution Compliance Checklist
- [x] Pin exact immutable archive URL and verify SHA-256 before extraction.
- [x] Audit flags for `--enable-shared`, absent `--enable-gpl`, absent `--enable-nonfree`, and absent prohibited GPL/nonfree libraries.
- [x] Record exact DLLs, versions, and PE imports.
- [ ] Run `ffmpeg.exe -buildconf` on `windows-latest` CI gate (automated in `desktop-windows-ffmpeg`).
- [ ] Ship FFmpeg DLLs dynamically as replaceable shared libraries alongside `studioflow.exe` (never statically link into proprietary binary).
- [ ] Bundle full `LICENSE.txt` (LGPL v3), copyright notices, build flags, and corresponding source offer in installer & Help → About dialog.
- [ ] Complete independent codec/patent licensing review prior to commercial release.

## Other Runtime Dependencies (Foundation & M1/M2a)
- **Qt 6 (Core, Gui, Qml, Quick, QuickControls2, Network, Test):** Track Qt license selection (LGPLv3 dynamic linking vs. commercial Qt license) prior to distribution.
- **FastAPI / SQLAlchemy / Alembic / psycopg / Pydantic (Backend):** MIT / BSD / Apache-2.0 / LGPLv3 (`psycopg`) — verify frozen versions on release.
