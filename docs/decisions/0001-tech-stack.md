# ADR 0001: Technology Stack

- **Status:** Accepted
- **Date:** 2026-12-29

## Context

StudioFlow is a commercial-grade audio/video post-production pipeline studio manager covering media assets, editing workflows, rendering, and AI processing. It needs:

1. A responsive native Windows desktop interface capable of modern dark studio editing layouts and future low-level media integration.
2. A maintainable, typed, multi-user backend control plane for metadata, workflows, and asynchronous job coordination.
3. Reproducible local backend development and automated tests.

## Decision

- **Desktop Client:** Qt 6 Quick (QML) + C++20 built with CMake (≥ 3.24) and Ninja, targeting MSVC 2022 x64 on Windows.
- **Backend API:** Python 3.12 + FastAPI + Pydantic v2 + SQLAlchemy 2.0.
- **Database & Migrations:** PostgreSQL 16 + Alembic (`psycopg` v3 driver).
- **Local Environment:** Docker Compose for PostgreSQL 16 + FastAPI.
- **Automated Testing:** `pytest` (+ `httpx` / FastAPI `TestClient`) for the backend; `Qt6::Test` for core non-GUI C++ modules.

## Consequences

- **Positive:** Hardware-accelerated QML UI supports modern NLE/studio workflows; C++20 keeps the door open for native FFmpeg/GPU/audio SDKs; PostgreSQL + Alembic scales cleanly for multi-user commercial workloads; Docker Compose ensures parity between developer machines and CI.
- **Trade-offs:** Compiling the Windows desktop client requires installing MSVC Build Tools, CMake, Ninja, and Qt 6 (`msvc2022_64`). During the foundation phase, the desktop project is scaffolded cleanly against Qt 6.5+ APIs without forcing a multi-GB toolchain install upfront.
