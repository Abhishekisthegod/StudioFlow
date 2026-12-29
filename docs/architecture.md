# StudioFlow Architecture

StudioFlow is a standalone **audio/video post-production pipeline studio manager** designed for multi-user commercial studio environments. It pairs a responsive native desktop client (**Windows Qt 6 Quick/QML + C++20**) with a service-oriented control plane (**FastAPI + SQLAlchemy 2.0 + PostgreSQL**).

This document describes both the **current foundation** implemented in this repository and the **target architecture** it is structured to grow into.

## 1. Design Principles

1. **Control plane vs. heavy compute separation** — The FastAPI API manages metadata, validation, authorization boundaries, and job lifecycle state. Heavy FFmpeg rendering, transcoding, proxy creation, and AI inference are modeled as asynchronous `PipelineJob` records intended to run on dedicated worker nodes, never inside HTTP request handlers.
2. **Native desktop responsiveness** — Media tools demand low-latency UI, GPU-accelerated rendering, and predictable local I/O. Qt 6 Quick (QML) provides hardware-accelerated editing surfaces while C++20 handles networking, caching, configuration, and future native media integrations (e.g., FFmpeg/libav, WASAPI, GPU codecs).
3. **Commercial multi-user readiness** — PostgreSQL 16 + Alembic migrations provide ACID transactions, relational integrity across projects/assets/jobs, structured JSONB payloads, and reproducible schema evolution from day one.
4. **Clear repository independence** — StudioFlow owns its codebase, migrations, containers, and desktop build configuration independently of any external task-queue or auxiliary service. Worker execution backends can be plugged in behind a narrow dispatch interface later.
5. **Explicit contract between desktop and backend** — Both tiers communicate over a versioned JSON REST API (`/api/v1`) with predictable pagination, structured errors, and request correlation IDs (`X-Request-ID`).

## 2. System Context & Component Architecture

```mermaid
flowchart LR
    subgraph Desktop["Windows Desktop Client (Qt 6 QML / C++20)"]
        QML["QML Studio Shell (Projects / Assets / Pipeline / Settings)"]
        CTRL["ApplicationController (QObject state bridge)"]
        CFG["AppConfig (env / CLI / defaults)"]
        NET["BackendClient (QNetworkAccessManager)"]
        QML --> CTRL
        CTRL --> CFG
        CTRL --> NET
    end

    subgraph ControlPlane["Backend Control Plane (FastAPI)"]
        API["REST API /api/v1 (Health / Projects / Assets / Jobs)"]
        SVC["Domain Services (Validation & State Transitions)"]
        ORM["SQLAlchemy 2.0 Models & Alembic Migrations"]
        API --> SVC
        SVC --> ORM
    end

    subgraph Data["Persistence Layer"]
        PG[("PostgreSQL 16")]
    end

    subgraph Future["Planned Execution & Storage Tiers"]
        OBJ[("Object / NAS Media Storage")]
        BROKER["Job Dispatch Broker (planned)"]
        RENDER["FFmpeg Render & Transcode Workers (planned)"]
        AI["AI Processing Workers (Transcribe / Upscale / Denoise - planned)"]
    end

    NET -->|"HTTP/JSON /api/v1 + X-Request-ID"| API
    ORM --> PG
    SVC -.->|"enqueue job ID"| BROKER
    BROKER -.-> RENDER
    BROKER -.-> AI
    RENDER -.-> OBJ
    AI -.-> OBJ
    Desktop -.->|"signed URIs / local proxy mount"| OBJ
```

### Foundation vs. Planned Components

| Layer | Implemented in Foundation | Planned Next |
| --- | --- | --- |
| Desktop client | Qt 6.5+ Quick/QML dark studio shell, `AppConfig`, `ApplicationController`, async `BackendClient`, QtTest suite, Windows CMake/Ninja presets | Timeline/preview player, drag-and-drop media ingest, local proxy cache, live WebSocket/SSE job progress, auth token storage (Windows Credential Manager) |
| Backend API | FastAPI app factory, `/api/v1` routes for health, projects, media assets, pipeline jobs, structured error & request-ID middleware | JWT/OIDC authentication & RBAC, presigned upload/download endpoints, WebSocket/SSE event stream, audit logging |
| Persistence | SQLAlchemy 2.0 ORM, PostgreSQL 16, Alembic initial migration (`projects`, `media_assets`, `pipeline_jobs`), Docker Compose | Indexes tuned for high-volume job polling, soft-delete/retention policies, timeline/sequence revision tables |
| Workers & AI | `PipelineJob` schema, lifecycle states, cancellation guards, `params_json`/`result_json` contracts | Worker dispatcher adapter, FFmpeg probe/proxy/transcode/render workers, GPU AI workers (Whisper transcription, denoising, upscaling) |
| Storage | `storage_uri` string field supporting `file://`, `s3://`, `nas://` references | S3-compatible/NAS storage adapters, chunked multipart ingest, SHA-256 verification |

## 3. Core Domain Model

```mermaid
erDiagram
    PROJECTS ||--o{ MEDIA_ASSETS : contains
    PROJECTS ||--o{ PIPELINE_JOBS : tracks
    MEDIA_ASSETS ||--o{ PIPELINE_JOBS : "source (optional)"

    PROJECTS {
        uuid id PK
        string name
        string slug UK
        text description
        string client_name
        string status "active | on_hold | archived"
        float frame_rate
        string resolution
        timestamptz created_at
        timestamptz updated_at
    }

    MEDIA_ASSETS {
        uuid id PK
        uuid project_id FK
        string filename
        string asset_kind "video | audio | image | subtitle | project_file | proxy | render_output"
        string storage_uri
        string mime_type
        bigint size_bytes
        integer duration_ms
        string codec
        string resolution
        string checksum_sha256
        string ingest_status "pending | ready | failed | archived"
        jsonb metadata_json
        timestamptz created_at
        timestamptz updated_at
    }

    PIPELINE_JOBS {
        uuid id PK
        uuid project_id FK
        uuid asset_id FK "nullable"
        string job_type "ingest_probe | transcode | proxy_generate | render | ai_transcribe | ai_upscale | ai_denoise"
        string status "queued | running | completed | failed | cancelled"
        integer priority "1..10"
        float progress_pct "0..100"
        jsonb params_json
        jsonb result_json "nullable"
        text error_message "nullable"
        timestamptz created_at
        timestamptz updated_at
        timestamptz started_at "nullable"
        timestamptz completed_at "nullable"
    }
```

### Entity Semantics

- **Project** represents a production container (commercial, film reel, podcast season, edit package) with default delivery parameters (`frame_rate`, `resolution`). Slugs are URL-safe and unique.
- **MediaAsset** represents metadata pointing to media stored outside PostgreSQL (`storage_uri`). Binary frames and audio waveforms are never stored inside relational tables.
- **PipelineJob** captures an asynchronous media or AI task. `params_json` carries job-specific configuration (e.g., target codec, proxy resolution, AI model name), and `result_json` captures structured outputs (e.g., output asset URI, transcript path, probe metadata) once executed.

## 4. Pipeline Job Lifecycle

```mermaid
stateDiagram-v2
    [*] --> queued : POST /api/v1/jobs
    queued --> running : worker claims job (planned)
    queued --> cancelled : POST /api/v1/jobs/{id}/cancel
    running --> completed : worker succeeds (planned)
    running --> failed : worker error / timeout (planned)
    running --> cancelled : POST /api/v1/jobs/{id}/cancel
    completed --> [*]
    failed --> [*]
    cancelled --> [*]
```

In the foundation release:

- Clients can submit jobs (`queued`), query/filter them by project, asset, type, or status, and cancel `queued` or `running` jobs.
- Attempting to cancel a job in a terminal state (`completed`, `failed`, or `cancelled`) returns HTTP `409 Conflict`.
- Creating a job that references both `project_id` and `asset_id` validates that the asset belongs to that project.

## 5. Desktop Client Architecture (`desktop/`)

> For the detailed editing, decoding, A/V sync, preview, serialization, and undo/redo engine design, see [Windows Media Engine Architecture](media-engine-architecture.md) and [ADR 0004](decisions/0004-rational-time-and-media-engine.md).

- **`studioflow_core` (static library):** Pure `Qt6::Core` logic (`AppConfig`) for resolving backend base URLs and request timeouts from defaults, environment variables (`STUDIOFLOW_BACKEND_URL`, `STUDIOFLOW_REQUEST_TIMEOUT_MS`), and CLI flags (`--backend-url`, `--timeout-ms`, `--check-config`). Directly testable via `Qt6::Test` without launching a GUI.
- **`BackendClient` (`Qt6::Network`):** Asynchronous HTTP/JSON wrapper over `QNetworkAccessManager` with request transfer timeouts, trailing-slash URL normalization, and signal-based delivery (`healthUpdated`, `projectsUpdated`, `assetsUpdated`, `jobsUpdated`, `requestFailed`). Always disposes replies via `deleteLater()`.
- **`ApplicationController`:** `QObject` view-model bridging C++ signals/properties to QML. Holds current list snapshots (`QVariantList`), connection state, active project filter, and last error message, exposing `Q_INVOKABLE` refresh and creation methods.
- **QML Studio Shell (`StudioFlow` QML module):** Built with Qt 6 `qt_add_qml_module` and the `Basic` Qt Quick Controls style so custom dark-mode surfaces render consistently on Windows without native-style override warnings. Organized into:
  - `Theme.qml` (singleton palette, spacing, typography)
  - `components/` (reusable controls: `SidebarButton`, `StatCard`, `StatusBadge`, `SectionHeader`)
  - `views/` (`ProjectsView`, `AssetsView`, `PipelineView`, `SettingsView`)
  - `Main.qml` (application frame, sidebar navigation, backend health banner, status bar)

## 6. Backend Architecture (`backend/`)

- **`app/core/`:** Typed Pydantic settings (`STUDIOFLOW_*` env vars), SQLAlchemy 2.0 engine/session management with `pool_pre_ping=True`, and structured logging (configurable JSON or console format).
- **`app/models/`:** Declarative SQLAlchemy 2.0 models using portable `Uuid`, timezone-aware UTC timestamps, non-native string-backed enums (`CHECK` constraints for safe schema evolution), and `JSONB` on PostgreSQL (with `JSON` fallback for unit tests).
- **`app/schemas/`:** Strict Pydantic v2 request/response schemas decoupled from ORM internals.
- **`app/services/`:** Domain rules (slug generation, cross-entity ownership validation, job cancellation guards, pagination totals).
- **`app/api/v1/`:** Thin FastAPI routers translating HTTP requests into service calls and consistent status codes.
- **`alembic/`:** Versioned database migrations with PostgreSQL-compatible `upgrade` and `downgrade` paths.

## 7. Security, Reliability & Observability Roadmap

- **Request Correlation:** Every HTTP response returns `X-Request-ID` (propagating a sanitized caller-supplied ID or generating a UUIDv4) and includes it in error envelopes for desktop-to-backend debugging.
- **Health Probes:** `/api/v1/health/live` reports process liveness; `/api/v1/health/ready` runs `SELECT 1` against PostgreSQL and returns `503` when unavailable.
- **Planned Security Additions:** OIDC/JWT authentication, per-project RBAC (`owner`, `editor`, `reviewer`, `render_operator`), presigned short-lived storage URLs, TLS termination, Windows Credential Manager token persistence in C++, and strict validation of `storage_uri` schemes/allowlists before workers touch files.
- **Planned Observability:** OpenTelemetry tracing across API and worker jobs, Prometheus metrics (queue depth, job duration by `job_type`, API latency), and crash reporting on the Windows desktop client.
