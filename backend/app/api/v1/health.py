from fastapi import APIRouter, Depends, Request, Response, status
from sqlalchemy.orm import Session

from app.core.config import Settings, get_settings
from app.core.database import check_database_ready, get_db
from app.schemas.common import HealthResponse, LivenessResponse

router = APIRouter(prefix="/health", tags=["health"])


def _current_settings(request: Request) -> Settings:
    return getattr(request.app.state, "settings", None) or get_settings()


@router.get("", response_model=HealthResponse)
def health_summary(
    request: Request,
    response: Response,
    db: Session = Depends(get_db),
) -> HealthResponse:
    settings = _current_settings(request)
    db_ok = check_database_ready(db)
    if not db_ok:
        response.status_code = status.HTTP_503_SERVICE_UNAVAILABLE
    return HealthResponse(
        status="ok" if db_ok else "degraded",
        service=settings.app_name,
        version=settings.app_version,
        environment=settings.environment,
        database="ok" if db_ok else "unavailable",
    )


@router.get("/live", response_model=LivenessResponse)
def liveness() -> LivenessResponse:
    return LivenessResponse(status="ok")


@router.get("/ready", response_model=HealthResponse)
def readiness(
    request: Request,
    response: Response,
    db: Session = Depends(get_db),
) -> HealthResponse:
    return health_summary(request=request, response=response, db=db)
