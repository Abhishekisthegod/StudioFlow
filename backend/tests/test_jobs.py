from fastapi.testclient import TestClient


def test_job_submission_ownership_check_and_cancel(client: TestClient) -> None:
    proj_a = client.post("/api/v1/projects", json={"name": "Alpha Spot"}).json()
    proj_b = client.post("/api/v1/projects", json={"name": "Beta Spot"}).json()

    asset_a = client.post(
        "/api/v1/assets",
        json={
            "project_id": proj_a["id"],
            "filename": "scene_01.wav",
            "asset_kind": "audio",
            "storage_uri": "nas://vault/alpha/scene_01.wav",
        },
    ).json()

    # Cross-project asset reference must fail with 409.
    mismatch = client.post(
        "/api/v1/jobs",
        json={
            "project_id": proj_b["id"],
            "asset_id": asset_a["id"],
            "job_type": "ai_denoise",
        },
    )
    assert mismatch.status_code == 409
    assert mismatch.json()["error"]["code"] == "conflict"

    # Valid job creation.
    job_resp = client.post(
        "/api/v1/jobs",
        json={
            "project_id": proj_a["id"],
            "asset_id": asset_a["id"],
            "job_type": "ai_transcribe",
            "priority": 8,
            "params_json": {"model": "whisper-large-v3", "language": "en"},
        },
    )
    assert job_resp.status_code == 201
    job = job_resp.json()
    assert job["status"] == "queued"
    assert job["progress_pct"] == 0.0

    # Cancel succeeds once, fails with 409 on repeat.
    cancel_resp = client.post(f"/api/v1/jobs/{job['id']}/cancel")
    assert cancel_resp.status_code == 200
    assert cancel_resp.json()["status"] == "cancelled"
    assert cancel_resp.json()["completed_at"] is not None

    cancel_again = client.post(f"/api/v1/jobs/{job['id']}/cancel")
    assert cancel_again.status_code == 409

    # Deleting the asset sets pipeline_jobs.asset_id to NULL rather than dropping job history.
    assert client.delete(f"/api/v1/assets/{asset_a['id']}").status_code == 204
    refreshed_job = client.get(f"/api/v1/jobs/{job['id']}").json()
    assert refreshed_job["asset_id"] is None
