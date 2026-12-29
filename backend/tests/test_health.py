from fastapi.testclient import TestClient


def test_root_endpoint(client: TestClient) -> None:
    resp = client.get("/")
    assert resp.status_code == 200
    body = resp.json()
    assert body["service"] == "StudioFlow API"
    assert body["health"] == "/api/v1/health"
    assert "X-Request-ID" in resp.headers


def test_health_endpoints(client: TestClient) -> None:
    live = client.get("/api/v1/health/live")
    assert live.status_code == 200
    assert live.json() == {"status": "ok"}

    ready = client.get("/api/v1/health/ready")
    assert ready.status_code == 200
    data = ready.json()
    assert data["status"] == "ok"
    assert data["database"] == "ok"
    assert data["environment"] == "test"

    summary = client.get("/api/v1/health", headers={"X-Request-ID": "trace-abc-123"})
    assert summary.status_code == 200
    assert summary.headers["X-Request-ID"] == "trace-abc-123"


def test_invalid_request_id_is_replaced(client: TestClient) -> None:
    resp = client.get("/api/v1/health/live", headers={"X-Request-ID": "bad header value!"})
    assert resp.status_code == 200
    assert resp.headers["X-Request-ID"] != "bad header value!"
