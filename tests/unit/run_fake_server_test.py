#!/usr/bin/env python3
"""偽 SwitchBot サーバーの失敗・未確認・成功シナリオを C 実装に対して結合検証する"""
import argparse
import os
import socket
import subprocess
import sys
import time


def pick_free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def wait_port_ready(port: int, timeout_sec: float = 5.0) -> bool:
    deadline = time.monotonic() + timeout_sec
    while time.monotonic() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.2):
                return True
        except OSError:
            time.sleep(0.05)
    return False


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--probe", required=True)
    parser.add_argument("--server", required=True)
    args = parser.parse_args()

    cases = [
        (1, "ok"),
        (2, "auth"),
        (3, "device"),
        (5, "unconfirmed"),
        (7, "rate_limit"),
    ]

    for scenario, mode in cases:
        port = pick_free_port()
        srv = subprocess.Popen(
            [
                sys.executable,
                args.server,
                "--port",
                str(port),
                "--scenario",
                str(scenario),
                "--move-sec",
                "0.1",
            ],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        try:
            if not wait_port_ready(port):
                print(f"[FAIL] fake server did not listen on port {port} (scenario={scenario})")
                return 1
            url = f"http://127.0.0.1:{port}/v1.1"
            env = os.environ.copy()
            env["NO_PROXY"] = "127.0.0.1,localhost"
            env["no_proxy"] = "127.0.0.1,localhost"
            for proxy_key in ("HTTP_PROXY", "http_proxy", "HTTPS_PROXY", "https_proxy", "ALL_PROXY", "all_proxy"):
                env.pop(proxy_key, None)
            res = subprocess.run([args.probe, url, mode], capture_output=True, text=True, timeout=15, env=env)
            if res.returncode != 0:
                print(f"[FAIL] scenario={scenario} mode={mode} rc={res.returncode}")
                if res.stdout:
                    print(res.stdout)
                if res.stderr:
                    print(res.stderr)
                srv.terminate()
                out, err = srv.communicate(timeout=3)
                if out:
                    print("[server stdout]", out.decode("utf-8", errors="replace"))
                if err:
                    print("[server stderr]", err.decode("utf-8", errors="replace"))
                return 1
            print(f"[PASS] scenario={scenario} mode={mode}")
        finally:
            srv.terminate()
            try:
                srv.wait(timeout=3)
            except subprocess.TimeoutExpired:
                srv.kill()

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
