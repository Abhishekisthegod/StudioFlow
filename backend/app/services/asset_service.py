from uuid import UUID

from fastapi import HTTPException, status
from sqlalchemy import func, select
from sqlalchemy.orm import Session

from app.models.asset import AssetKind, IngestStatus, MediaAsset
from app.schemas.asset import AssetCreate, AssetUpdate
from app.services.project_service import get_project_or_404


def list_assets(
    db: Session,
    *,
    project_id: UUID | None = None,
    asset_kind: AssetKind | None = None,
    ingest_status: IngestStatus | None = None,
    limit: int = 50,
    offset: int = 0,
) -> tuple[list[MediaAsset], int]:
    stmt = select(MediaAsset)
    count_stmt = select(func.count(MediaAsset.id))

    if project_id is not None:
        stmt = stmt.where(MediaAsset.project_id == project_id)
        count_stmt = count_stmt.where(MediaAsset.project_id == project_id)
    if asset_kind is not None:
        stmt = stmt.where(MediaAsset.asset_kind == asset_kind)
        count_stmt = count_stmt.where(MediaAsset.asset_kind == asset_kind)
    if ingest_status is not None:
        stmt = stmt.where(MediaAsset.ingest_status == ingest_status)
        count_stmt = count_stmt.where(MediaAsset.ingest_status == ingest_status)

    total = int(db.scalar(count_stmt) or 0)
    items = list(
        db.scalars(stmt.order_by(MediaAsset.created_at.desc()).limit(limit).offset(offset))
    )
    return items, total


def get_asset_or_404(db: Session, asset_id: UUID) -> MediaAsset:
    asset = db.get(MediaAsset, asset_id)
    if asset is None:
        raise HTTPException(status_code=status.HTTP_404_NOT_FOUND, detail="Media asset not found.")
    return asset


def create_asset(db: Session, payload: AssetCreate) -> MediaAsset:
    get_project_or_404(db, payload.project_id)
    asset = MediaAsset(**payload.model_dump())
    db.add(asset)
    db.commit()
    db.refresh(asset)
    return asset


def update_asset(db: Session, asset_id: UUID, payload: AssetUpdate) -> MediaAsset:
    asset = get_asset_or_404(db, asset_id)
    for key, value in payload.model_dump(exclude_unset=True).items():
        setattr(asset, key, value)
    db.commit()
    db.refresh(asset)
    return asset


def delete_asset(db: Session, asset_id: UUID) -> None:
    asset = get_asset_or_404(db, asset_id)
    db.delete(asset)
    db.commit()
