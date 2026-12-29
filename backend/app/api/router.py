from fastapi import APIRouter

from app.api.v1 import assets, health, jobs, projects

api_router = APIRouter(prefix="/api/v1")
api_router.include_router(health.router)
api_router.include_router(projects.router)
api_router.include_router(assets.router)
api_router.include_router(jobs.router)
