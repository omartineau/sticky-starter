import re
import pytest
from fastapi.testclient import TestClient
from service import create_app

KEY = "local-test-secret-that-is-long-enough-123"
ACCOUNT = "owner@sticky.local"


def config(folder, **extra):
    return {"secret_key": KEY, "public_url": "http://testserver", "demo": True, "provider": "demo",
            "demo_autopair": 0, "data_dir": str(folder), "timezone": "Europe/Paris", "admin_password": ""} | extra


def csrf(client):
    return re.search(r'name="csrf" value="([^"]+)"', client.get("/settings").text).group(1)


def sign_in(client, password=""):
    return client.post("/login", data={"csrf": csrf(client), "password": password}, follow_redirects=False)


def pair(app, device_id="test-sticky"):
    browser, device = TestClient(app), TestClient(app)
    sign_in(browser)
    pending = device.post("/v1/pair", json={"device_id": device_id}).json()
    response = browser.post("/settings/link", data={"csrf": csrf(browser), "code": pending["code"]}, follow_redirects=False)
    assert response.status_code == 303 and "linked" in response.headers["location"]
    token = device.get(f"/v1/pair/{device_id}", headers={"Authorization": f"Bearer {pending['secret']}"}).json()["token"]
    device.headers["Authorization"] = f"Bearer {token}"
    return device, browser


@pytest.fixture
def app(tmp_path):
    return create_app(config(tmp_path))
