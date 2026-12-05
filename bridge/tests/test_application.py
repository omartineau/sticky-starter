from datetime import datetime
from zoneinfo import ZoneInfo
from fastapi.testclient import TestClient
import pytest
from conftest import ACCOUNT, config, csrf, pair, sign_in
from service import create_app
from store import OpFailed


def test_manual_pairing_requires_browser_and_device_secrets(app):
    device, stranger = TestClient(app), TestClient(app)
    pending = device.post("/v1/pair", json={"device_id": "test-sticky"}).json()
    assert device.get("/v1/pair/test-sticky").status_code == 404
    secret = {"Authorization": f"Bearer {pending['secret']}"}
    assert device.get("/v1/pair/test-sticky", headers=secret).json()["status"] == "pending"
    assert stranger.post("/settings/link", data={"code": pending["code"]}, follow_redirects=False).status_code == 303
    sign_in(stranger)
    assert stranger.post("/settings/link", data={"code": pending["code"]}).status_code == 403
    stranger.post("/settings/link", data={"code": pending["code"], "csrf": csrf(stranger)})
    claimed = device.get("/v1/pair/test-sticky", headers=secret)
    assert claimed.json()["status"] == "paired"
    assert device.get("/v1/pair/test-sticky", headers=secret).status_code == 404


def test_full_sync_then_delta_and_persistent_task_action(app, tmp_path):
    device, browser = pair(app)
    first = device.get("/v1/sync").json()
    assert first["full"] and len(first["tasks"]["upserts"]) == 4
    same = device.get(f"/v1/sync?since={first['version']}").json()
    assert same["version"] == first["version"] and same["tasks"]["upserts"] == []
    action = {"id": "click-1", "op": "task.done", "key": "hello"}
    assert device.post("/v1/ops", json={"ops": [action]}).json()["results"][0]["status"] == "applied"
    assert device.post("/v1/ops", json={"ops": [action]}).json()["results"][0]["status"] == "duplicate"
    delta = device.get(f"/v1/sync?since={first['version']}").json()
    assert not delta["full"] and len(delta["tasks"]["upserts"]) == 1
    assert delta["tasks"]["upserts"][0]["done"] is True
    restarted = TestClient(create_app(config(tmp_path)))
    restarted.headers.update(device.headers)
    current = restarted.get("/v1/sync").json()
    assert current["tasks"]["upserts"][0]["done"] is True
    assert restarted.post("/v1/ops", json={"ops": [action]}).json()["results"][0]["status"] == "duplicate"
    assert "Your desk, in sync." in browser.get("/preview").text


def test_preview_edits_the_same_provider_as_the_device(app):
    device, browser = pair(app)
    response = browser.post("/preview/task", data={"csrf": csrf(browser), "key": "hello", "done": "1"})
    assert response.status_code == 200
    assert device.get("/v1/sync").json()["tasks"]["upserts"][0]["done"]
    assert browser.post("/preview/task", data={"key": "hello", "done": "0"}).status_code == 403


def test_bad_actions_do_not_block_valid_actions(app):
    device, _ = pair(app)
    ops = [{"id": "one", "op": "unsupported", "key": "hello"}, {"id": "two", "op": "task.done", "key": "missing"},
           {"id": "three", "op": "task.done", "key": "hello"}]
    results = device.post("/v1/ops", json={"ops": ops}).json()["results"]
    assert [r["status"] for r in results] == ["failed", "failed", "applied"]
    assert not results[0]["retry"]
    assert device.post("/v1/ops", json={"ops": [{}] * 101}).status_code == 400


def test_custom_provider_is_used_and_failures_are_retryable(tmp_path):
    class Custom:
        async def read(self, account, now):
            assert account == ACCOUNT
            return {"tasks": [{"key": "custom", "title": "From my service"}]}
        async def perform(self, account, op):
            raise ConnectionError("secret-remote-url")
    app = create_app(config(tmp_path), Custom())
    device, _ = pair(app)
    assert device.get("/v1/sync").json()["tasks"]["upserts"][0]["title"] == "From my service"
    response = device.post("/v1/ops", json={"ops": [{"id": "remote-1", "op": "task.done", "key": "custom"}]})
    assert response.json()["results"][0]["retry"] is True
    assert "secret-remote-url" not in response.text


def test_malformed_provider_data_preserves_last_snapshot(app):
    device, _ = pair(app)
    first = device.get("/v1/sync").json()
    async def broken(account, now):
        return {"notes": [{"key": "a", "title": "a", "text": "a" * 4001, "updated": "2026-01-01"}]}
    app.state.provider.read = broken
    assert device.get(f"/v1/sync?since={first['version']}").status_code == 503
    record = next(iter(app.state.devices.records.values()))
    assert record["snapshots"][-1]["version"] == first["version"]


def test_custom_provider_factory_requires_password_and_can_pair(tmp_path):
    settings = config(tmp_path, demo=False, provider="providers.example:create")
    with pytest.raises(ValueError, match="ADMIN_PASSWORD"):
        create_app(settings)
    app = create_app(settings | {"admin_password": "a-strong-local-password"})
    browser = TestClient(app)
    assert "message=error" in sign_in(browser, "wrong").headers["location"]
    sign_in(browser, "a-strong-local-password")
    device = TestClient(app)
    pending = device.post("/v1/pair", json={"device_id": "custom"}).json()
    browser.post("/settings/link", data={"csrf": csrf(browser), "code": pending["code"]})
    token = device.get("/v1/pair/custom", headers={"Authorization": f"Bearer {pending['secret']}"}).json()["token"]
    device.headers["Authorization"] = f"Bearer {token}"
    assert device.get("/v1/sync").json()["notes"]["upserts"][0]["key"] == "example"


def test_unpair_revokes_token_and_generated_key_survives_restart(tmp_path):
    settings = config(tmp_path, secret_key="")
    app = create_app(settings)
    device, browser = pair(app)
    key = (tmp_path / ".secret-key").read_bytes()
    record = next(iter(app.state.devices.records.values()))
    browser.post("/settings/forget", data={"csrf": csrf(browser), "device": record["id"]})
    assert device.get("/v1/sync").status_code == 401
    restarted = TestClient(create_app(settings))
    assert (tmp_path / ".secret-key").read_bytes() == key
    restarted.headers.update(device.headers)
    assert restarted.get("/v1/sync").status_code == 401


def test_pairing_and_login_input_bounds(app):
    client = TestClient(app)
    assert client.post("/v1/pair", json={"device_id": "../bad"}).status_code == 400
    assert client.post("/v1/pair", content=b"x" * 1025).status_code == 413
    assert client.post("/login", data={"csrf": "x", "password": "x" * 9000}).status_code == 413
    assert client.get("/v1/sync").status_code == 401


def test_card_reaches_device_with_vcard(app):
    device, browser = pair(app)
    first = device.get("/v1/sync").json()
    response = browser.post("/settings/card", data={"csrf": csrf(browser), "first_name": "Sam", "last_name": "Example", "email": "sam@example.com"})
    assert response.status_code == 200
    changed = device.get(f"/v1/sync?since={first['version']}").json()
    assert changed["card"]["first_name"] == "Sam" and "FN:Sam Example" in changed["card"]["vcard"]


def test_picture_upload_and_exact_device_format(app):
    import io
    from PIL import Image
    device, browser = pair(app)
    output = io.BytesIO()
    Image.new("RGB", (40, 60), "white").save(output, format="PNG")
    response = browser.post("/settings/picture", data={"csrf": csrf(browser)}, files={"picture": ("demo.png", output.getvalue(), "image/png")})
    assert response.status_code == 200
    picture = device.get("/v1/sync").json()["pictures"][0]["id"]
    bits = device.get(f"/v1/pictures/{picture}")
    assert bits.status_code == 200 and len(bits.content) == 48000
    assert browser.get(f"/pictures/{picture}.png").status_code == 200
    assert TestClient(app).get(f"/v1/pictures/{picture}").status_code == 401


def test_duplicate_provider_keys_are_rejected(app):
    device, _ = pair(app)
    async def duplicate(account, now):
        return {"tasks": [{"key": "same", "title": "One"}, {"key": "same", "title": "Two"}]}
    app.state.provider.read = duplicate
    assert device.get("/v1/sync").status_code == 503
    assert next(iter(app.state.devices.records.values()))["snapshots"] == []
