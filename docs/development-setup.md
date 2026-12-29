# Development Setup

This guide covers running the **FastAPI backend** and preparing the **Windows Qt 6 QML / C++20 desktop client** locally.

## Prerequisites

### Backend
- **Docker Desktop** (recommended for reproducible PostgreSQL 16 + FastAPI runs), **or**
- **Python 3.12+** with `pip` / `venv` (and access to a PostgreSQL 16 instance for full database migrations).

### Desktop (Windows)
Not required until you are ready to compile the Windows executable:
- **Visual Studio 2022 Build Tools** (or Community/Pro) with the *Desktop development with C++* workload (`msvc2022_64`).
- **CMake ≥ 3.24** and **Ninja**.
- **Qt 6.5+** (recommended: Qt 6.8 LTS `msvc2022_64`) including `qtbase`, `qtdeclarative` (`Quick`, `QuickControls2`), `qtnetwork` (in `qtbase`), and `Qt6::Test`.

---

## 1. Backend with Docker Compose (Recommended)

From the repository root:

```powershell
Copy-Item .env.example .env
docker compose up --build
```

Docker Compose will:
1. Start `postgres:16-alpine` with a persistent named volume (`studioflow_pgdata`) and wait for `pg_isready`.
2. Build `backend/Dockerfile`, run `alembic upgrade head`, and start `uvicorn app.main:app --reload` on port `8000`.

Stop the stack:

```powershell
docker compose down
```

(Pass `-v` only if you want to wipe the local Postgres volume.)

---

## 2. Backend with Local Python 3.12 Virtualenv

```powershell
cd backend
python -m venv .venv
.\.venv\Scripts\Activate.ps1
pip install -e ".[dev]"
Copy-Item .env.example .env
```

### Run Database Migrations (PostgreSQL)

Ensure PostgreSQL is running (for example `docker compose up -d postgres`), then:

```powershell
python -m alembic upgrade head
```

To inspect generated PostgreSQL DDL without a live database:

```powershell
python -m alembic upgrade head --sql
```

### Run Automated Tests & Lint

```powershell
pytest -v
ruff check .
```

> **Note:** `pytest` defaults to an isolated in-memory SQLite database when `STUDIOFLOW_TEST_DATABASE_URL` is not set, so unit/API tests run quickly even without PostgreSQL. To run the test suite against PostgreSQL, set:
>
> ```powershell
> $env:STUDIOFLOW_TEST_DATABASE_URL = "postgresql+psycopg://studioflow:studioflow@localhost:5432/studioflow_test"
> pytest -v
> ```

### Run the API Server

```powershell
uvicorn app.main:app --host 127.0.0.1 --port 8000 --reload
```

Verify health:

```powershell
Invoke-RestMethod http://127.0.0.1:8000/api/v1/health/live
```

---

## 3. Windows Qt 6 QML / C++20 Desktop Client

### Installing the Toolchain (when ready)

1. Install **Visual Studio 2022 Build Tools** with the `Microsoft.VisualStudio.Workload.VCTools` workload.
2. Install **CMake** and **Ninja** (for example via `winget install Kitware.CMake Ninja-build.Ninja`).
3. Install **Qt 6.8.x (`msvc2022_64`)** via the Qt Online Installer or `aqtinstall`:
   ```powershell
   pip install aqtinstall
   aqt install-qt windows desktop 6.8.1 win64_msvc2022_64 -O C:\Qt
   ```

### Configure, Build, and Test

> **Important:** `desktop/CMakePresets.json` uses the `Ninja` generator and inherits the compiler and target architecture from the active shell environment (it does not hardcode `cl.exe` or `x64`). You must run CMake from an **x64 Native Tools Command Prompt for VS 2022** (or initialize `vcvars64.bat` in PowerShell); running from a plain shell can fail to locate `cl.exe` or pick up the wrong architecture.

Set `QT6_DIR` and run from `desktop/` so `cmake --build --preset` and `ctest --preset` resolve `desktop/CMakePresets.json` directly:

```powershell
cd desktop
$env:QT6_DIR = "C:\Qt\6.8.1\msvc2022_64"
cmake --preset windows-msvc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug --output-on-failure --no-tests=error
```

### Run the Desktop App

Ensure Qt runtime DLLs are on `PATH` (or deploy via `windeployqt`):

```powershell
$env:PATH = "$env:QT6_DIR\bin;$env:PATH"
.\build\windows-msvc-debug\studioflow.exe --backend-url http://127.0.0.1:8000
```

Headless config sanity check (no GUI window opened):

```powershell
.\build\windows-msvc-debug\studioflow.exe --check-config --backend-url http://127.0.0.1:8000
```

Optional environment variables:
- `STUDIOFLOW_BACKEND_URL` (default: `http://127.0.0.1:8000`)
- `STUDIOFLOW_REQUEST_TIMEOUT_MS` (default: `10000`)
