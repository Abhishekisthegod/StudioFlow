from datetime import datetime
from uuid import UUID

from pydantic import BaseModel, ConfigDict, Field

from app.models.project import ProjectStatus


class ProjectCreate(BaseModel):
    name: str = Field(min_length=1, max_length=160)
    slug: str | None = Field(default=None, min_length=1, max_length=180, pattern=r"^[a-z0-9-]+$")
    description: str | None = Field(default=None, max_length=4000)
    client_name: str | None = Field(default=None, max_length=160)
    frame_rate: float = Field(default=24.0, gt=0.0, le=240.0)
    resolution: str = Field(default="3840x2160", min_length=3, max_length=32)


class ProjectUpdate(BaseModel):
    name: str | None = Field(default=None, min_length=1, max_length=160)
    slug: str | None = Field(default=None, min_length=1, max_length=180, pattern=r"^[a-z0-9-]+$")
    description: str | None = Field(default=None, max_length=4000)
    client_name: str | None = Field(default=None, max_length=160)
    status: ProjectStatus | None = None
    frame_rate: float | None = Field(default=None, gt=0.0, le=240.0)
    resolution: str | None = Field(default=None, min_length=3, max_length=32)


class ProjectRead(BaseModel):
    model_config = ConfigDict(from_attributes=True)

    id: UUID
    name: str
    slug: str
    description: str | None
    client_name: str | None
    status: ProjectStatus
    frame_rate: float
    resolution: str
    created_at: datetime
    updated_at: datetime
