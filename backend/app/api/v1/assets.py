from uuid import UUID

from fastapi import APIRouter, Depends, Query, Response, status
from sqlalchemy.orm import Session

from app.core.database import get_db
from app.models.asset import AssetKind, IngestStatus
from app.schemas.asset import AssetCreate, AssetRead, AssetUpdate
from app.schemas.common import PageResponse
from app.services import asset_service

router = APIRouter(prefix="/assets", tags=["assets"])


@router.get("", response_model=PageResponse[AssetRead])
def list_assets(
    project_id: UUID | None = Query(default=None),
    asset_kind: AssetKind | None = Query(default=None),
    ingest_status: IngestStatus | None = Query(default=None),
    limit: int = Query(default=50, ge=1, le=200),
    offset: int = Query(default=0, ge=0),
    db: Session = Depends(get_db),
) -> PageResponse[AssetRead]:
    items, total = asset_service.list_assets(
        db,
        project_id=project_id,
        asset_kind=asset_kind,
        ingest_status=ingest_status,
        limit=limit,
        offset=offset,
    )
    return PageResponse(
        items=[AssetRead.model_validate(item) for item in items],
        total=total,
        limit=limit,
        offset=offset,
    )


@router.post("", response_model=AssetRead, status_code=status.HTTP_201_CREATED)
def create_asset(
    payload: AssetCreate,
    db: Session = Depends(get_db),
) -> AssetRead:
    asset = asset_service.create_asset(db, payload)
    return AssetRead.model_validate(asset)


@router.get("/{asset_id}", response_model=AssetRead)
def get_asset(
    asset_id: UUID,
    db: Session = Depends(get_db),
) -> AssetRead:
    asset = asset_service.get_asset_or_404(db, asset_id)
    return AssetRead.model_validate(asset)


@router.patch("/{asset_id}", response_model=AssetRead)
def update_asset(
    asset_id: UUID,
    payload: AssetUpdate,
    db: Session = Depends(get_db),
) -> AssetRead:
    asset = asset_service.update_asset(db, asset_id, payload)
    return AssetRead.model_validate(asset)


@router.delete("/{asset_id}", status_code=status.HTTP_204_NO_CONTENT)
def delete_asset(
    asset_id: UUID,
    db: Session = Depends(get_db),
) -> Response:
    asset_service.delete_asset(db, asset_id)
    return Response(status_code=status.HTTP_204_NO_CONTENT)
