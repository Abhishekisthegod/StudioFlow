from uuid import UUID

from fastapi import APIRouter, Depends, Query, status
from sqlalchemy.orm import Session

from app.core.database import get_db
from app.models.job import JobStatus, JobType
from app.schemas.common import PageResponse
from app.schemas.job import JobCreate, JobRead
from app.services import job_service

router = APIRouter(prefix="/jobs", tags=["jobs"])


@router.get("", response_model=PageResponse[JobRead])
def list_jobs(
    project_id: UUID | None = Query(default=None),
    asset_id: UUID | None = Query(default=None),
    job_type: JobType | None = Query(default=None),
    job_status: JobStatus | None = Query(default=None, alias="status"),
    limit: int = Query(default=50, ge=1, le=200),
    offset: int = Query(default=0, ge=0),
    db: Session = Depends(get_db),
) -> PageResponse[JobRead]:
    items, total = job_service.list_jobs(
        db,
        project_id=project_id,
        asset_id=asset_id,
        job_type=job_type,
        status_filter=job_status,
        limit=limit,
        offset=offset,
    )
    return PageResponse(
        items=[JobRead.model_validate(item) for item in items],
        total=total,
        limit=limit,
        offset=offset,
    )


@router.post("", response_model=JobRead, status_code=status.HTTP_201_CREATED)
def create_job(
    payload: JobCreate,
    db: Session = Depends(get_db),
) -> JobRead:
    job = job_service.create_job(db, payload)
    return JobRead.model_validate(job)


@router.get("/{job_id}", response_model=JobRead)
def get_job(
    job_id: UUID,
    db: Session = Depends(get_db),
) -> JobRead:
    job = job_service.get_job_or_404(db, job_id)
    return JobRead.model_validate(job)


@router.post("/{job_id}/cancel", response_model=JobRead)
def cancel_job(
    job_id: UUID,
    db: Session = Depends(get_db),
) -> JobRead:
    job = job_service.cancel_job(db, job_id)
    return JobRead.model_validate(job)
