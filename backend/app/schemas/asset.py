from datetime import datetime
from typing import Any
from uuid import UUID

from pydantic import BaseModel, ConfigDict, Field

from app.models.asset import AssetKind, IngestStatus


class AssetCreate(BaseModel):
    project_id: UUID
    filename: str = Field(min_length=1, max_length=255)
    asset_kind: AssetKind
    storage_uri: str = Field(min_length=1, max_length=1024)
    mime_type: str | None = Field(default=None, max_length=128)
    size_bytes: int | None = Field(default=None, ge=0)
    duration_ms: int | None = Field(default=None, ge=0)
    codec: str | None = Field(default=None, max_length=64)
    resolution: str | None = Field(default=None, max_length=32)
    checksum_sha256: str | None = Field(default=None, min_length=64, max_length=64)
    ingest_status: IngestStatus = IngestStatus.PENDING
    metadata_json: dict[str, Any] = Field(default_factory=dict)


class AssetUpdate(BaseModel):
    filename: str | None = Field(default=None, min_length=1, max_length=255)
    storage_uri: str | None = Field(default=None, min_length=1, max_length=1024)
    mime_type: str | None = Field(default=None, max_length=128)
    size_bytes: int | None = Field(default=None, ge=0)
    duration_ms: int | None = Field(default=None, ge=0)
    codec: str | None = Field(default=None, max_length=64)
    resolution: str | None = Field(default=None, max_length=32)
    checksum_sha256: str | None = Field(default=None, min_length=64, max_length=64)
    ingest_status: IngestStatus | None = None
    metadata_json: dict[str, Any] | None = None


class AssetRead(BaseModel):
    model_config = ConfigDict(from_attributes=True)

    id: UUID
    project_id: UUID
    filename: str
    asset_kind: AssetKind
    storage_uri: str
    mime_type: str | None
    size_bytes: int | None
    duration_ms: int | None
    codec: str | None
    resolution: str | None
    checksum_sha256: str | None
    ingest_status: IngestStatus
    metadata_json: dict[str, Any]
    created_at: datetime
    updated_at: datetime
