"""Initial StudioFlow schema: projects, media_assets, pipeline_jobs.

Revision ID: 20261229_0001
Revises:
Create Date: 2026-12-29 18:00:00+00:00
"""

from collections.abc import Sequence

import sqlalchemy as sa
from alembic import op
from sqlalchemy.dialects import postgresql

# revision identifiers, used by Alembic.
revision: str = "20261229_0001"
down_revision: str | None = None
branch_labels: str | Sequence[str] | None = None
depends_on: str | Sequence[str] | None = None

JSON_TYPE = sa.JSON().with_variant(postgresql.JSONB(astext_type=sa.Text()), "postgresql")


def upgrade() -> None:
    op.create_table(
        "projects",
        sa.Column("id", sa.Uuid(), nullable=False),
        sa.Column("name", sa.String(length=160), nullable=False),
        sa.Column("slug", sa.String(length=180), nullable=False),
        sa.Column("description", sa.Text(), nullable=True),
        sa.Column("client_name", sa.String(length=160), nullable=True),
        sa.Column(
            "status",
            sa.Enum("active", "on_hold", "archived", name="project_status", native_enum=False, create_constraint=True, length=32),
            nullable=False,
        ),
        sa.Column("frame_rate", sa.Float(), nullable=False),
        sa.Column("resolution", sa.String(length=32), nullable=False),
        sa.Column("created_at", sa.DateTime(timezone=True), server_default=sa.func.now(), nullable=False),
        sa.Column("updated_at", sa.DateTime(timezone=True), server_default=sa.func.now(), nullable=False),
        sa.PrimaryKeyConstraint("id", name="pk_projects"),
        sa.UniqueConstraint("slug", name="uq_projects_slug"),
    )
    op.create_index("ix_projects_status", "projects", ["status"], unique=False)

    op.create_table(
        "media_assets",
        sa.Column("id", sa.Uuid(), nullable=False),
        sa.Column("project_id", sa.Uuid(), nullable=False),
        sa.Column("filename", sa.String(length=255), nullable=False),
        sa.Column(
            "asset_kind",
            sa.Enum(
                "video",
                "audio",
                "image",
                "subtitle",
                "project_file",
                "proxy",
                "render_output",
                name="asset_kind",
                native_enum=False,
                create_constraint=True,
                length=32,
            ),
            nullable=False,
        ),
        sa.Column("storage_uri", sa.String(length=1024), nullable=False),
        sa.Column("mime_type", sa.String(length=128), nullable=True),
        sa.Column("size_bytes", sa.BigInteger(), nullable=True),
        sa.Column("duration_ms", sa.Integer(), nullable=True),
        sa.Column("codec", sa.String(length=64), nullable=True),
        sa.Column("resolution", sa.String(length=32), nullable=True),
        sa.Column("checksum_sha256", sa.String(length=64), nullable=True),
        sa.Column(
            "ingest_status",
            sa.Enum(
                "pending",
                "ready",
                "failed",
                "archived",
                name="ingest_status",
                native_enum=False,
                create_constraint=True,
                length=32,
            ),
            nullable=False,
        ),
        sa.Column("metadata_json", JSON_TYPE, nullable=False),
        sa.Column("created_at", sa.DateTime(timezone=True), server_default=sa.func.now(), nullable=False),
        sa.Column("updated_at", sa.DateTime(timezone=True), server_default=sa.func.now(), nullable=False),
        sa.ForeignKeyConstraint(["project_id"], ["projects.id"], name="fk_media_assets_project_id", ondelete="CASCADE"),
        sa.PrimaryKeyConstraint("id", name="pk_media_assets"),
    )
    op.create_index("ix_media_assets_project_id", "media_assets", ["project_id"], unique=False)
    op.create_index("ix_media_assets_asset_kind", "media_assets", ["asset_kind"], unique=False)
    op.create_index("ix_media_assets_ingest_status", "media_assets", ["ingest_status"], unique=False)

    op.create_table(
        "pipeline_jobs",
        sa.Column("id", sa.Uuid(), nullable=False),
        sa.Column("project_id", sa.Uuid(), nullable=False),
        sa.Column("asset_id", sa.Uuid(), nullable=True),
        sa.Column(
            "job_type",
            sa.Enum(
                "ingest_probe",
                "transcode",
                "proxy_generate",
                "render",
                "ai_transcribe",
                "ai_upscale",
                "ai_denoise",
                name="job_type",
                native_enum=False,
                create_constraint=True,
                length=32,
            ),
            nullable=False,
        ),
        sa.Column(
            "status",
            sa.Enum(
                "queued",
                "running",
                "completed",
                "failed",
                "cancelled",
                name="job_status",
                native_enum=False,
                create_constraint=True,
                length=32,
            ),
            nullable=False,
        ),
        sa.Column("priority", sa.Integer(), nullable=False),
        sa.Column("progress_pct", sa.Float(), nullable=False),
        sa.Column("params_json", JSON_TYPE, nullable=False),
        sa.Column("result_json", JSON_TYPE, nullable=True),
        sa.Column("error_message", sa.Text(), nullable=True),
        sa.Column("started_at", sa.DateTime(timezone=True), nullable=True),
        sa.Column("completed_at", sa.DateTime(timezone=True), nullable=True),
        sa.Column("created_at", sa.DateTime(timezone=True), server_default=sa.func.now(), nullable=False),
        sa.Column("updated_at", sa.DateTime(timezone=True), server_default=sa.func.now(), nullable=False),
        sa.CheckConstraint("priority >= 1 AND priority <= 10", name="ck_pipeline_jobs_priority_range"),
        sa.CheckConstraint("progress_pct >= 0.0 AND progress_pct <= 100.0", name="ck_pipeline_jobs_progress_range"),
        sa.ForeignKeyConstraint(["asset_id"], ["media_assets.id"], name="fk_pipeline_jobs_asset_id", ondelete="SET NULL"),
        sa.ForeignKeyConstraint(["project_id"], ["projects.id"], name="fk_pipeline_jobs_project_id", ondelete="CASCADE"),
        sa.PrimaryKeyConstraint("id", name="pk_pipeline_jobs"),
    )
    op.create_index("ix_pipeline_jobs_project_id", "pipeline_jobs", ["project_id"], unique=False)
    op.create_index("ix_pipeline_jobs_asset_id", "pipeline_jobs", ["asset_id"], unique=False)
    op.create_index("ix_pipeline_jobs_job_type", "pipeline_jobs", ["job_type"], unique=False)
    op.create_index("ix_pipeline_jobs_status", "pipeline_jobs", ["status"], unique=False)


def downgrade() -> None:
    op.drop_index("ix_pipeline_jobs_status", table_name="pipeline_jobs")
    op.drop_index("ix_pipeline_jobs_job_type", table_name="pipeline_jobs")
    op.drop_index("ix_pipeline_jobs_asset_id", table_name="pipeline_jobs")
    op.drop_index("ix_pipeline_jobs_project_id", table_name="pipeline_jobs")
    op.drop_table("pipeline_jobs")

    op.drop_index("ix_media_assets_ingest_status", table_name="media_assets")
    op.drop_index("ix_media_assets_asset_kind", table_name="media_assets")
    op.drop_index("ix_media_assets_project_id", table_name="media_assets")
    op.drop_table("media_assets")

    op.drop_index("ix_projects_status", table_name="projects")
    op.drop_table("projects")
