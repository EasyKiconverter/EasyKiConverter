#!/usr/bin/env python3
"""Check Run 生命周期：queued / in_progress / success / failure / cancelled。

同一 name+head_sha 只维护一个 Check Run，更新而非重复创建。
"""

from __future__ import annotations

import argparse
import json
import os
import sys
import urllib.error
import urllib.request

API = "https://api.github.com"
HEADERS = {
    "Accept": "application/vnd.github+json",
    "X-GitHub-Api-Version": "2022-11-28",
}


def _token() -> str:
    return os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN") or ""


def _request(method: str, path: str, body: dict | None = None) -> object:
    headers = dict(HEADERS)
    token = _token()
    if token:
        headers["Authorization"] = f"Bearer {token}"
    data = json.dumps(body).encode() if body is not None else None
    req = urllib.request.Request(f"{API}{path}", data=data, headers=headers, method=method)
    with urllib.request.urlopen(req, timeout=30) as resp:
        raw = resp.read()
    return json.loads(raw) if raw else {}


def find_check_run(repo: str, sha: str, name: str) -> str:
    """查找同名 Check Run，返回 node/database id 或空串。"""
    data = _request("GET", f"/repos/{repo}/commits/{sha}/check-runs?per_page=100")
    for run in data.get("check_runs") or []:
        if run.get("name") == name:
            return str(run.get("id"))
    return ""


def upsert(
    repo: str,
    sha: str,
    name: str,
    status: str,
    conclusion: str | None = None,
    title: str = "",
    summary: str = "",
) -> str:
    """创建或更新 Check Run；status ∈ queued/in_progress/completed。"""
    payload = {
        "name": name,
        "head_sha": sha,
        "status": status,
        "output": {"title": title, "summary": summary},
    }
    if status == "completed" and conclusion:
        payload["conclusion"] = conclusion
    existing = find_check_run(repo, sha, name)
    if existing:
        return str(_request("PATCH", f"/repos/{repo}/check-runs/{existing}", payload).get("id"))
    return str(_request("POST", f"/repos/{repo}/check-runs", payload).get("id"))


def main() -> int:
    """命令行：--set 状态写入。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo", default=os.environ.get("REPO", os.environ.get("GITHUB_REPOSITORY", "")))
    parser.add_argument("--sha", default=os.environ.get("SHA") or os.environ.get("HEAD_SHA") or "")
    parser.add_argument("--name", default="PR Validation")
    parser.add_argument("--status", default="completed", choices=["queued", "in_progress", "completed"])
    parser.add_argument("--conclusion", default="")
    parser.add_argument("--title", default="")
    parser.add_argument("--summary", default="")
    args = parser.parse_args()
    if not args.repo or not args.sha:
        print("need --repo and --sha", file=sys.stderr)
        return 2
    rid = upsert(
        args.repo,
        args.sha,
        args.name,
        args.status,
        args.conclusion or None,
        args.title,
        args.summary,
    )
    print(f"check_run id={rid} name={args.name} status={args.status} conclusion={args.conclusion}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
