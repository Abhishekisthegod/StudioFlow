from datetime import UTC, datetime
from uuid import UUID

from fastapi import HTTPException, status
from sqlalchemy import func, select
from sqlalchemy.orm import Session

from app.models.job import TERMINAL_JOB_STATUSES, JobStatus, JobType, PipelineJob
from app.schemas.job import JobCreate
from app.services.asset_service import get_asset_or_404
from app.services.project_service import get_project_or_404


def list_jobs(
    db: Session,
    *,
    project_id: UUID | None = None,
    asset_id: UUID | None = None,
    job_type: JobType | None = None,
    status_filter: JobStatus | None = None,
    limit: int = 50,
    offset: int = 0,
) -> tuple[list[PipelineJob], int]:
    stmt = select(PipelineJob)
    count_stmt = select(func.count(PipelineJob.id))

    if project_id is not None:
        stmt = stmt.where(PipelineJob.project_id == project_id)
        count_stmt = count_stmt.where(PipelineJob.project_id == project_id)
    if asset_id is not None:
        stmt = stmt.where(PipelineJob.asset_id == asset_id)
        count_stmt = count_stmt.where(PipelineJob.asset_id == asset_id)
    if job_type is not None:
        stmt = stmt.where(PipelineJob.job_type == job_type)
        count_stmt = count_stmt.where(PipelineJob.job_type == job_type)
    if status_filter is not None:
        stmt = stmt.where(PipelineJob.status == status_filter)
        count_stmt = count_stmt.where(PipelineJob.status == status_filter)

    total = int(db.scalar(count_stmt) or 0)
    items = list(
        db.scalars(stmt.order_by(PipelineJob.created_at.desc()).limit(limit).offset(offset))
    )
    return items, total


def get_job_or_404(db: Session, job_id: UUID) -> PipelineJob:
    job = db.get(PipelineJob, job_id)
    if job is None:
        raise HTTPException(status_code=status.HTTP_404_NOT_FOUND, detail="Pipeline job not found.")
    return job


def create_job(db: Session, payload: JobCreate) -> PipelineJob:
    project = get_project_or_404(db, payload.project_id)

    if payload.asset_id is not None:
        asset = get_asset_or_404(db, payload.asset_id)
        if asset.project_id != project.id:
            raise HTTPException(
                status_code=status.HTTP_409_CONFLICT,
                detail="Referenced media asset does not belong to the specified project.",
            )

    job = PipelineJob(
        project_id=payload.project_id,
        asset_id=payload.asset_id,
        job_type=payload.job_type,
        priority=payload.priority,
        params_json=payload.params_json,
        status=JobStatus.QUEUED,
        progress_pct=0.0,
    )
    db.add(job)
    db.commit()
    db.refresh(job)
    return job


def cancel_job(db: Session, job_id: UUID) -> PipelineJob:
    job = get_job_or_404(db, job_id)
    if job.status in TERMINAL_JOB_STATUSES:
        raise HTTPException(
            status_code=status.HTTP_409_CONFLICT,
            detail=f"Cannot cancel job in terminal status '{job.status.value}'.",
        )
    job.status = JobStatus.CANCELLED
    job.completed_at = datetime.now(UTC)
    db.commit()
    db.refresh(job)
    return job
