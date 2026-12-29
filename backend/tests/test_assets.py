from fastapi.testclient import TestClient


def test_asset_lifecycle_and_filtering(client: TestClient) -> None:
    project = client.post("/api/v1/projects", json={"name": "Documentary Cut"}).json()
    project_id = project["id"]

    create_resp = client.post(
        "/api/v1/assets",
        json={
            "project_id": project_id,
            "filename": "A001_C004_20261229.mov",
            "asset_kind": "video",
            "storage_uri": "s3://studioflow-media/doc-cut/raw/A001_C004.mov",
            "mime_type": "video/quicktime",
            "size_bytes": 1024000000,
            "duration_ms": 48200,
            "codec": "ProRes 422 HQ",
            "resolution": "3840x2160",
            "metadata_json": {"camera": "RED V-Raptor"},
        },
    )
    assert create_resp.status_code == 201
    asset = create_resp.json()
    assert asset["ingest_status"] == "pending"
    assert asset["metadata_json"]["camera"] == "RED V-Raptor"

    listing = client.get(f"/api/v1/assets?project_id={project_id}&asset_kind=video")
    assert listing.status_code == 200
    assert listing.json()["total"] == 1

    patch = client.patch(f"/api/v1/assets/{asset['id']}", json={"ingest_status": "ready"})
    assert patch.status_code == 200
    assert patch.json()["ingest_status"] == "ready"

    delete = client.delete(f"/api/v1/assets/{asset['id']}")
    assert delete.status_code == 204
    assert client.get(f"/api/v1/assets/{asset['id']}").status_code == 404
