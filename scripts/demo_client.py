#!/usr/bin/env python3
"""Exercise the complete device protocol without owning a Sticky."""
import argparse
import json
import time
from urllib.request import Request, urlopen


def request(base, path, token=None, body=None):
    headers = {"Content-Type": "application/json"}
    if token:
        headers["Authorization"] = f"Bearer {token}"
    req = Request(base.rstrip("/") + path, headers=headers,
                  data=json.dumps(body).encode() if body is not None else None)
    with urlopen(req, timeout=15) as response:
        return json.load(response)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--url", default="http://localhost:8090")
    args = parser.parse_args()
    name = f"demo-client-{time.time_ns()}"
    pairing = request(args.url, "/v1/pair", body={"device_id": name})
    print(f"Open {args.url}/settings and enter {pairing['code']}.", flush=True)
    deadline = time.monotonic() + pairing["expires_in"]
    while time.monotonic() < deadline:
        status = request(args.url, f"/v1/pair/{name}", token=pairing["secret"])
        if status["status"] == "paired":
            break
        time.sleep(2)
    else:
        raise SystemExit("Pairing expired. Run the client again.")
    token = status["token"]
    first = request(args.url, "/v1/sync", token)
    print(json.dumps(first, indent=2))
    tasks = first["tasks"]["upserts"]
    if tasks:
        task = tasks[0]
        op = {"id": f"demo-{time.time_ns()}", "op": "task.reopen" if task["done"] else "task.done", "key": task["key"]}
        print("Action:", request(args.url, "/v1/ops", token, {"ops": [op]}))
        print("Replay:", request(args.url, "/v1/ops", token, {"ops": [op]}))
        print("Delta:", json.dumps(request(args.url, f"/v1/sync?since={first['version']}", token), indent=2))


if __name__ == "__main__":
    main()
