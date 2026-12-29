# ADR 0002: Backend Persistence & Migrations

- **Status:** Accepted
- **Date:** 2026-12-29

## Context

StudioFlow stores relational production metadata (`projects`, `media_assets`, `pipeline_jobs`) with evolving enum values (new AI processors, new codecs/asset kinds) and flexible per-job parameter/result payloads. We also need fast developer feedback when running unit tests without requiring a live Postgres container for every single check.

## Decision

1. **PostgreSQL 16 as the primary database** (via `postgresql+psycopg://` using `psycopg` v3 and SQLAlchemy 2.0).
2. **Alembic manages all schema changes**; application startup does **not** call `Base.metadata.create_all()`. Docker Compose executes `alembic upgrade head` before starting `uvicorn`.
3. **UUIDv4 primary keys** using SQLAlchemy's portable `Uuid` type (native `UUID` on PostgreSQL).
4. **Non-native string-backed enums (`native_enum=False`)** with SQL `CHECK` constraints instead of PostgreSQL `CREATE TYPE ... AS ENUM`.
   - Avoids brittle `ALTER TYPE ... ADD VALUE` migration traps during rapid pipeline iteration while still rejecting invalid values at the database level.
5. **Structured metadata columns (`metadata_json`, `params_json`, `result_json`)** mapped to PostgreSQL `JSONB` with a standard `JSON` variant fallback for SQLite-backed unit tests.
6. **Binary media stays out of PostgreSQL:** `media_assets.storage_uri` references external object storage, NAS shares, or local studio paths.
7. **Test portability:** `pytest` defaults to an isolated SQLite database when `STUDIOFLOW_TEST_DATABASE_URL` is unset, while CI and integration testing run against PostgreSQL 16.

## Consequences

- **Positive:** Schema migrations remain clean and reversible (`upgrade` / `downgrade`), adding a new `job_type` or `asset_kind` stays straightforward, and both fast local tests and real Postgres CI runs are supported.
- **Trade-offs:** Any PostgreSQL-specific feature (e.g., partial GIN indexes or advisory locks) must be guarded by dialect checks or tested explicitly against PostgreSQL in CI.
