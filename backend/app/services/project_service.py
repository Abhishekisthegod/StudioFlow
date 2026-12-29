import re
from uuid import UUID

from fastapi import HTTPException, status
from sqlalchemy import func, select
from sqlalchemy.orm import Session

from app.models.project import Project, ProjectStatus
from app.schemas.project import ProjectCreate, ProjectUpdate


def slugify(value: str) -> str:
    slug = re.sub(r"[^a-z0-9]+", "-", value.lower()).strip("-")
    return slug or "project"


def _unique_slug(db: Session, base: str) -> str:
    candidate = base[:180]
    counter = 2
    while db.scalar(select(Project.id).where(Project.slug == candidate)) is not None:
        suffix = f"-{counter}"
        candidate = f"{base[: 180 - len(suffix)]}{suffix}"
        counter += 1
    return candidate


def list_projects(
    db: Session,
    *,
    status_filter: ProjectStatus | None = None,
    limit: int = 50,
    offset: int = 0,
) -> tuple[list[Project], int]:
    stmt = select(Project)
    count_stmt = select(func.count(Project.id))
    if status_filter is not None:
        stmt = stmt.where(Project.status == status_filter)
        count_stmt = count_stmt.where(Project.status == status_filter)

    total = int(db.scalar(count_stmt) or 0)
    items = list(db.scalars(stmt.order_by(Project.created_at.desc()).limit(limit).offset(offset)))
    return items, total


def get_project_or_404(db: Session, project_id: UUID) -> Project:
    project = db.get(Project, project_id)
    if project is None:
        raise HTTPException(status_code=status.HTTP_404_NOT_FOUND, detail="Project not found.")
    return project


def create_project(db: Session, payload: ProjectCreate) -> Project:
    if payload.slug is not None:
        if db.scalar(select(Project.id).where(Project.slug == payload.slug)) is not None:
            raise HTTPException(
                status_code=status.HTTP_409_CONFLICT,
                detail=f"A project with slug '{payload.slug}' already exists.",
            )
        slug = payload.slug
    else:
        slug = _unique_slug(db, slugify(payload.name))

    project = Project(
        name=payload.name.strip(),
        slug=slug,
        description=payload.description,
        client_name=payload.client_name,
        frame_rate=payload.frame_rate,
        resolution=payload.resolution,
    )
    db.add(project)
    db.commit()
    db.refresh(project)
    return project


def update_project(db: Session, project_id: UUID, payload: ProjectUpdate) -> Project:
    project = get_project_or_404(db, project_id)
    updates = payload.model_dump(exclude_unset=True)

    if "slug" in updates and updates["slug"] != project.slug:
        existing = db.scalar(select(Project.id).where(Project.slug == updates["slug"]))
        if existing is not None:
            raise HTTPException(
                status_code=status.HTTP_409_CONFLICT,
                detail=f"A project with slug '{updates['slug']}' already exists.",
            )

    if "name" in updates and updates["name"] is not None:
        updates["name"] = updates["name"].strip()

    for key, value in updates.items():
        setattr(project, key, value)

    db.commit()
    db.refresh(project)
    return project


def delete_project(db: Session, project_id: UUID) -> None:
    project = get_project_or_404(db, project_id)
    db.delete(project)
    db.commit()
