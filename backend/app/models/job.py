from datetime import datetime
from enum import StrEnum
from typing import TYPE_CHECKING, Any
from uuid import UUID

from sqlalchemy import (
    CheckConstraint,
    DateTime,
    Enum,
    Float,
    ForeignKey,
    Index,
    Integer,
    Text,
    Uuid,
)
from sqlalchemy.orm import Mapped, mapped_column, relationship

from app.models.base import JSON_TYPE, Base, TimestampMixin, UuidPrimaryKeyMixin

if TYPE_CHECKING:
    from app.models.asset import MediaAsset
    from app.models.project import Project


class JobType(StrEnum):
    INGEST_PROBE = "ingest_probe"
    TRANSCODE = "transcode"
    PROXY_GENERATE = "proxy_generate"
    RENDER = "render"
    AI_TRANSCRIBE = "ai_transcribe"
    AI_UPSCALE = "ai_upscale"
    AI_DENOISE = "ai_denoise"


class JobStatus(StrEnum):
    QUEUED = "queued"
    RUNNING = "running"
    COMPLETED = "completed"
    FAILED = "failed"
    CANCELLED = "cancelled"


TERMINAL_JOB_STATUSES: frozenset[JobStatus] = frozenset(
    {JobStatus.COMPLETED, JobStatus.FAILED, JobStatus.CANCELLED}
)


class PipelineJob(UuidPrimaryKeyMixin, TimestampMixin, Base):
    __tablename__ = "pipeline_jobs"
    __table_args__ = (
        CheckConstraint("priority >= 1 AND priority <= 10", name="ck_pipeline_jobs_priority_range"),
        CheckConstraint(
            "progress_pct >= 0.0 AND progress_pct <= 100.0",
            name="ck_pipeline_jobs_progress_range",
        ),
        Index("ix_pipeline_jobs_project_id", "project_id"),
        Index("ix_pipeline_jobs_asset_id", "asset_id"),
        Index("ix_pipeline_jobs_job_type", "job_type"),
        Index("ix_pipeline_jobs_status", "status"),
    )

    project_id: Mapped[UUID] = mapped_column(
        Uuid(),
        ForeignKey("projects.id", name="fk_pipeline_jobs_project_id", ondelete="CASCADE"),
        nullable=False,
    )
    asset_id: Mapped[UUID | None] = mapped_column(
        Uuid(),
        ForeignKey("media_assets.id", name="fk_pipeline_jobs_asset_id", ondelete="SET NULL"),
        nullable=True,
    )
    job_type: Mapped[JobType] = mapped_column(
        Enum(
            JobType,
            name="job_type",
            native_enum=False,
            create_constraint=True,
            length=32,
            values_callable=lambda enum_cls: [member.value for member in enum_cls],
        ),
        nullable=False,
    )
    status: Mapped[JobStatus] = mapped_column(
        Enum(
            JobStatus,
            name="job_status",
            native_enum=False,
            create_constraint=True,
            length=32,
            values_callable=lambda enum_cls: [member.value for member in enum_cls],
        ),
        nullable=False,
        default=JobStatus.QUEUED,
    )
    priority: Mapped[int] = mapped_column(Integer(), nullable=False, default=5)
    progress_pct: Mapped[float] = mapped_column(Float(), nullable=False, default=0.0)
    params_json: Mapped[dict[str, Any]] = mapped_column(JSON_TYPE, nullable=False, default=dict)
    result_json: Mapped[dict[str, Any] | None] = mapped_column(JSON_TYPE, nullable=True)
    error_message: Mapped[str | None] = mapped_column(Text(), nullable=True)
    started_at: Mapped[datetime | None] = mapped_column(DateTime(timezone=True), nullable=True)
    completed_at: Mapped[datetime | None] = mapped_column(DateTime(timezone=True), nullable=True)

    project: Mapped["Project"] = relationship(back_populates="jobs")
    asset: Mapped["MediaAsset | None"] = relationship(back_populates="jobs")
