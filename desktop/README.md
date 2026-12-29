# StudioFlow Desktop Client (Windows Qt 6 QML / C++20)

Native Windows desktop foundation built with **Qt 6.5+ Quick (QML)**, **C++20**, **CMake ≥ 3.24**, and **Ninja**.

## Structure

- `engine/` — M1 Core Editing Foundation (pure C++20 / `Qt6::Core`, zero FFmpeg/GPU/GUI):
  - `time/` (`studioflow_time`) — `RationalTime`, `RationalRate`, `TimeRange`, Flicks ticks, `mulDiv128`, SMPTE NDF/DF timecode.
  - `timeline/` (`studioflow_timeline`) — `Project`, `Sequence`, `Track`, `Clip`, `Transition`, `Marker`, invariant validation, immutable `SequenceSnapshot`.
  - `commands/` (`studioflow_commands`) — `IEditCommand`, `CommandStack`, `MacroCommand`, `TransactionScope`, diff-based editing commands.
  - `project/` (`studioflow_project`) — versioned `.sfproj` JSON serialization, validation, migrations, atomic `QSaveFile` persistence, autosave rotation, `.session.lock`.
- `src/app/AppConfig.{h,cpp}` — Pure `Qt6::Core` configuration resolution (defaults, environment variables, CLI flags).
- `src/network/BackendClient.{h,cpp}` — Asynchronous `QNetworkAccessManager` REST client targeting `/api/v1`.
- `src/app/ApplicationController.{h,cpp}` — `QObject` bridge exposing state and actions to QML.
- `src/main.cpp` — Application bootstrap (`Basic` Qt Quick Controls style for clean dark-mode rendering on Windows).
- `qml/` — `StudioFlow` QML module (`Main.qml`, `Theme.qml`, `components/`, `views/`).
- `tests/` — `Qt6::Test` unit tests (`test_app_config`, `test_time`, `test_timeline`, `test_commands`, `test_project`).

## Build & Run (Windows)

### Required Developer Environment

`CMakePresets.json` uses the `Ninja` generator and inherits the compiler and target architecture from the shell environment (it does not pin `cl.exe` or `x64` inside the preset). Before configuring, ensure:

- **Visual Studio 2022 Build Tools** (or IDE) with the *Desktop development with C++* workload (`Microsoft.VisualStudio.Workload.VCTools`).
- Shell initialized for **x64 MSVC** (run inside **x64 Native Tools Command Prompt for VS 2022**, or call `vcvars64.bat`; CI uses `ilammy/msvc-dev-cmd@v1`).
- **CMake ≥ 3.24** and **Ninja** on `PATH`.
- **Qt 6.5+** (`msvc2022_64` kit; CI uses **Qt 6.8.1**) with `QT6_DIR` pointing to the kit root (e.g. `C:\Qt\6.8.1\msvc2022_64`).

See [../docs/development-setup.md](../docs/development-setup.md#3-windows-qt-6-qml--c20-desktop-client) for toolchain installation commands.

```powershell
cd desktop
$env:QT6_DIR = "C:\Qt\6.8.1\msvc2022_64"
cmake --preset windows-msvc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug --output-on-failure --no-tests=error
```
