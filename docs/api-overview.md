# StudioFlow API Overview

Base prefix for all versioned endpoints: `/api/v1`

Interactive OpenAPI documentation is served automatically by FastAPI when running locally:

- Swagger UI: `http://127.0.0.1:8000/docs`
- ReDoc: `http://127.0.0.1:8000/redoc`
- OpenAPI JSON: `http://127.0.0.1:8000/openapi.json`

## Conventions

- **Content-Type:** `application/json` (UTF-8).
- **Identifiers:** UUIDv4 strings.
- **Timestamps:** ISO 8601 UTC (`2026-12-29T18:00:00Z`).
- **Correlation:** Clients may send `X-Request-ID`; the API echoes it (or generates one) on every response and error payload.
- **Pagination:** List endpoints accept `limit` (1–200, default `50`) and `offset` (≥ 0, default `0`) and return:

```json
{
  "items": [],
  "total": 0,
  "limit": 50,
  "offset": 0
}
```

- **Error Envelope:** All API errors share a single structure:

```json
{
  "error": {
    "code": "not_found",
    "message": "Project not found.",
    "request_id": "2c8d1f5d-5d6b-4d1c-9e4f-1a2b3c4d5e6f",
    "details": null
  }
}
```

## Endpoints

### Health

| Method | Path | Description | Status Codes |
| --- | --- | --- | --- |
| `GET` | `/api/v1/health` | Service summary including app name, version, environment, and database connectivity. | `200`, `503` |
| `GET` | `/api/v1/health/live` | Process liveness probe (no database query). | `200` |
| `GET` | `/api/v1/health/ready` | Database readiness probe (`SELECT 1`). | `200`, `503` |

### Projects

| Method | Path | Description | Status Codes |
| --- | --- | --- | --- |
| `GET` | `/api/v1/projects` | List projects (`status`, `limit`, `offset`). | `200` |
| `POST` | `/api/v1/projects` | Create a project (auto-generates `slug` from `name` if omitted). | `201`, `409`, `422` |
| `GET` | `/api/v1/projects/{project_id}` | Fetch project by ID. | `200`, `404` |
| `PATCH` | `/api/v1/projects/{project_id}` | Partially update project metadata or status. | `200`, `404`, `409`, `422` |
| `DELETE` | `/api/v1/projects/{project_id}` | Delete project (cascades to assets and jobs). | `204`, `404` |

### Media Assets

| Method | Path | Description | Status Codes |
| --- | --- | --- | --- |
| `GET` | `/api/v1/assets` | List media assets (`project_id`, `asset_kind`, `ingest_status`, `limit`, `offset`). | `200` |
| `POST` | `/api/v1/assets` | Register a media asset reference against an existing project. | `201`, `404`, `422` |
| `GET` | `/api/v1/assets/{asset_id}` | Fetch asset metadata by ID. | `200`, `404` |
| `PATCH` | `/api/v1/assets/{asset_id}` | Update asset metadata or ingest status. | `200`, `404`, `422` |
| `DELETE` | `/api/v1/assets/{asset_id}` | Delete asset record (sets referencing `pipeline_jobs.asset_id` to `NULL`). | `204`, `404` |

### Pipeline Jobs

| Method | Path | Description | Status Codes |
| --- | --- | --- | --- |
| `GET` | `/api/v1/jobs` | List jobs (`project_id`, `asset_id`, `job_type`, `status`, `limit`, `offset`). | `200` |
| `POST` | `/api/v1/jobs` | Submit a pipeline job (`queued`) for a project and optional project-owned asset. | `201`, `404`, `409`, `422` |
| `GET` | `/api/v1/jobs/{job_id}` | Fetch job state, progress, params, result, or error. | `200`, `404` |
| `POST` | `/api/v1/jobs/{job_id}/cancel` | Cancel a `queued` or `running` job. | `200`, `404`, `409` |

## Enum Values

- **ProjectStatus:** `active`, `on_hold`, `archived`
- **AssetKind:** `video`, `audio`, `image`, `subtitle`, `project_file`, `proxy`, `render_output`
- **IngestStatus:** `pending`, `ready`, `failed`, `archived`
- **JobType:** `ingest_probe`, `transcode`, `proxy_generate`, `render`, `ai_transcribe`, `ai_upscale`, `ai_denoise`
- **JobStatus:** `queued`, `running`, `completed`, `failed`, `cancelled`

## Planned Realtime & Upload Extensions

1. `GET /api/v1/events` (Server-Sent Events or WebSocket) for push updates on job progress and asset ingest completion.
2. `POST /api/v1/assets/upload-sessions` for multipart/presigned uploads into object storage or studio NAS ingest paths.
3. Worker-only authenticated endpoints (or message-broker callbacks) to claim jobs, update `progress_pct`, and record `result_json` / `error_message`.
