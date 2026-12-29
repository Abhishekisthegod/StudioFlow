# ADR 0003: Client–Backend Contract

- **Status:** Accepted
- **Date:** 2026-12-29

## Context

The Windows Qt 6 QML desktop client and the FastAPI backend are developed in a single repository but evolve independently as native desktop features and cloud/on-prem studio services mature. They require a stable, debuggable wire contract.

## Decision

1. **Versioned REST/JSON API under `/api/v1`** served by FastAPI (which publishes an OpenAPI 3.1 schema at `/openapi.json`).
2. **Uniform pagination envelope** (`items`, `total`, `limit`, `offset`) for all collection endpoints.
3. **Uniform error envelope** (`{"error": {"code", "message", "request_id", "details"}}`) across validation errors, domain HTTP errors, and unhandled server exceptions.
4. **Request correlation via `X-Request-ID`** propagated through logs and surfaced in desktop diagnostics when requests fail.
5. **Async non-blocking Qt networking (`QNetworkAccessManager`)** with explicit request transfer timeouts (`setTransferTimeout`) and signal-driven state updates in `ApplicationController`.
6. **No direct database access from the desktop client**; all reads/writes pass through the backend API so authorization, audit logging, and worker dispatch remain centralized.

## Consequences

- **Positive:** Simple debugging across desktop and backend logs, strong backward compatibility via URL versioning, and clean separation so web portals or CLI tools can reuse the same API later.
- **Trade-offs:** High-frequency job progress updates will eventually benefit from SSE or WebSocket streams (planned under `/api/v1/events`) rather than polling REST endpoints.
