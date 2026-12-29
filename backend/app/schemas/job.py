from datetime import datetime
from typing import Any
from uuid import UUID

from pydantic import BaseModel, ConfigDict, Field

from app.models.job import JobStatus, JobType


class JobCreate(BaseModel):
    project_id: UUID
    asset_id: UUID | None = None
    job_type: JobType
    priority: int = Field(default=5, ge=1, le=10)
    params_json: dict[str, Any] = Field(default_factory=dict)


class JobRead(BaseModel):
    model_config = ConfigDict(from_attributes=True)

    id: UUID
    project_id: UUID
    asset_id: UUID | None
    job_type: JobType
    status: JobStatus
    priority: int
    progress_pct: float
    params_json: dict[str, Any]
    result_json: dict[str, Any] | None
    error_message: str | None
    started_at: datetime | None
    completed_at: datetime | None
    created_at: datetime
    updated_at: datetime
