from fastapi.testclient import TestClient
from conftest import ACCOUNT, config, pair
from service import create_app

ID = "D20261205-140000"
HEADERS = {"X-Kind": "dictation", "X-Started-At": "1796479200", "X-Total-Bytes": "90000", "X-Duration-Ms": "3000"}
AUDIO = bytes(range(250)) * 360


def test_resumable_audio_survives_restart_and_duplicate_chunks(app, tmp_path):
    device, browser = pair(app)
    assert device.get(f"/v1/recordings/{ID}").json()["received"] == 0
    first = device.put(f"/v1/recordings/{ID}?offset=0", content=AUDIO[:65536], headers=HEADERS)
    assert first.status_code == 200 and first.json()["received"] == 65536
    # Simulate both a lost response and a torn audio write.
    path = next(tmp_path.rglob("*.audio"))
    with path.open("ab") as f:
        f.write(b"unfinished block")
    restarted = create_app(config(tmp_path))
    retry = TestClient(restarted)
    retry.headers.update(device.headers)
    duplicate = retry.put(f"/v1/recordings/{ID}?offset=0", content=AUDIO[:65536], headers=HEADERS)
    assert duplicate.status_code == 409 and duplicate.json()["received"] == 65536
    done = retry.put(f"/v1/recordings/{ID}?offset=65536", content=AUDIO[65536:], headers=HEADERS)
    assert done.json()["complete"] is True
    assert b"".join(restarted.state.recordings.audio(ACCOUNT, "test-sticky", ID)) == AUDIO
    download = browser.get(f"/recordings/{ID}.opus?download=1")
    assert download.content == AUDIO and "attachment" in download.headers["content-disposition"]
    assert AUDIO[:100] not in path.read_bytes()


def test_audio_limits_and_device_isolation(app):
    one, _ = pair(app, "one")
    two, _ = pair(app, "two")
    assert one.put(f"/v1/recordings/{ID}?offset=0", content=b"a" * 65537, headers=HEADERS).status_code == 413
    assert one.put(f"/v1/recordings/{ID}?offset=0", content=b"a", headers=HEADERS | {"X-Total-Bytes": "999999999"}).status_code == 400
    assert one.put(f"/v1/recordings/{ID}?offset=0", content=AUDIO[:100], headers=HEADERS).status_code == 200
    assert two.get(f"/v1/recordings/{ID}").json()["received"] == 0
    assert two.put(f"/v1/recordings/{ID}?offset=100", content=b"b", headers=HEADERS).status_code == 409
    assert TestClient(app).get(f"/recordings/{ID}.opus", follow_redirects=False).status_code == 303
    assert one.get("/v1/recordings/invalid").status_code == 400
