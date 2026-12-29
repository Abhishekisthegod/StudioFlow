from fastapi.testclient import TestClient


def test_project_crud_and_slug_collision(client: TestClient) -> None:
    # Create first project with auto-generated slug.
    create_resp = client.post(
        "/api/v1/projects",
        json={
            "name": "Horizon Launch Film",
            "client_name": "Acme Pictures",
            "frame_rate": 23.976,
            "resolution": "3840x2160",
        },
    )
    assert create_resp.status_code == 201
    project = create_resp.json()
    assert project["slug"] == "horizon-launch-film"
    assert project["status"] == "active"

    # Creating another project with same name auto-suffixes slug.
    dup_name = client.post("/api/v1/projects", json={"name": "Horizon Launch Film"})
    assert dup_name.status_code == 201
    assert dup_name.json()["slug"] == "horizon-launch-film-2"

    # Explicit duplicate slug returns structured 409 conflict.
    conflict = client.post(
        "/api/v1/projects",
        json={"name": "Another", "slug": "horizon-launch-film"},
    )
    assert conflict.status_code == 409
    assert conflict.json()["error"]["code"] == "conflict"
    assert conflict.json()["error"]["request_id"] is not None

    # List & filter.
    listing = client.get("/api/v1/projects?limit=10&offset=0")
    assert listing.status_code == 200
    assert listing.json()["total"] == 2

    # Update.
    project_id = project["id"]
    patch_resp = client.patch(
        f"/api/v1/projects/{project_id}",
        json={"status": "on_hold", "description": "Waiting on final color grade."},
    )
    assert patch_resp.status_code == 200
    assert patch_resp.json()["status"] == "on_hold"
    assert patch_resp.json()["description"] == "Waiting on final color grade."

    # Delete.
    del_resp = client.delete(f"/api/v1/projects/{project_id}")
    assert del_resp.status_code == 204

    missing = client.get(f"/api/v1/projects/{project_id}")
    assert missing.status_code == 404
    assert missing.json()["error"]["code"] == "not_found"


def test_project_validation_error_envelope(client: TestClient) -> None:
    resp = client.post("/api/v1/projects", json={"name": "", "frame_rate": -1})
    assert resp.status_code == 422
    body = resp.json()
    assert body["error"]["code"] == "validation_error"
    assert isinstance(body["error"]["details"], list)
