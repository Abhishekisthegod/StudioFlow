# StudioFlow

StudioFlow is an independent audio/video post-production pipeline studio manager combining a native **Windows Qt 6 Quick (QML) / C++20** desktop client with a **FastAPI / PostgreSQL** backend service.

It provides the foundational architecture for managing:

- **Projects** — frame rates, target resolutions, client metadata, and lifecycle state.
- **Media Assets** — source clips, audio stems, subtitles, proxies, and rendered outputs with codec/duration/checksum metadata.
- **Pipeline Jobs** — queued and tracked post-production operations (`ingest_probe`, `transcode`, `proxy_generate`, `render`, `ai_transcribe`, `ai_upscale`, `ai_denoise`).

## Repository Layout

```text
StudioFlow/
├── backend/              # FastAPI, SQLAlchemy 2.0, Alembic, PostgreSQL, pytest
├── desktop/              # Windows Qt 6 QML / C++20 application (CMake + Ninja)
├── docs/                 # Architecture, API overview, setup guide, and ADRs
├── .github/workflows/    # CI workflow for backend tests & Windows Qt 6 builds
└── docker-compose.yml    # Reproducible PostgreSQL 16 + FastAPI dev stack
```

## Quick Start

### Backend (Docker Compose)

```powershell
Copy-Item .env.example .env
docker compose up --build
```

Once running:

- API root / Swagger UI: `http://127.0.0.1:8000/docs`
- Health check: `http://127.0.0.1:8000/api/v1/health`
- Readiness probe: `http://127.0.0.1:8000/api/v1/health/ready`

### Backend (Local Python 3.12 virtualenv)

```powershell
cd backend
python -m venv .venv
.\.venv\Scripts\Activate.ps1
pip install -e ".[dev]"
pytest
```

### Desktop Client (Windows Qt 6 + MSVC + CMake)

Requires Visual Studio 2022 Build Tools (Desktop C++ workload), CMake ≥ 3.24, Ninja, and Qt 6.5+ (`msvc2022_64` kit with Quick, QuickControls2, Network, and Test modules).

```powershell
cd desktop
$env:QT6_DIR = "C:\Qt\6.8.1\msvc2022_64"
cmake --preset windows-msvc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug --output-on-failure --no-tests=error
```

See [docs/development-setup.md](docs/development-setup.md) for complete setup instructions.

## Documentation

- [Architecture Overview](docs/architecture.md)
- [Windows Media Engine Architecture](docs/media-engine-architecture.md)
- [M2 Media Ingestion & Asset Management Architecture](docs/m2-media-ingestion-architecture.md)
- [M2b FFmpeg LGPL Integration Architecture](docs/m2b-ffmpeg-architecture.md)
- [Third-Party Notices & Compliance Checklist](docs/third-party-notices.md)
- [API Overview](docs/api-overview.md)
- [Development Setup](docs/development-setup.md)
- Architecture Decision Records:
  - [ADR 0001 — Technology Stack](docs/decisions/0001-tech-stack.md)
  - [ADR 0002 — Backend Persistence & Migrations](docs/decisions/0002-backend-persistence.md)
  - [ADR 0003 — Client–Backend Contract](docs/decisions/0003-client-backend-contract.md)
  - [ADR 0004 — Windows Media Engine Core Decisions](docs/decisions/0004-rational-time-and-media-engine.md)
  - [ADR 0005 — M2 FFmpeg Integration & Cache Format](docs/decisions/0005-ffmpeg-integration-and-m2-media.md)

## Status

Foundation phase: repository structure, architecture documentation, Qt 6 QML desktop shell, and FastAPI + PostgreSQL backend with Alembic migrations and automated tests.
