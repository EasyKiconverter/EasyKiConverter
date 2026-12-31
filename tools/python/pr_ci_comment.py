"""处理普通 PR 的 CI 指令。写操作只在默认分支的 issue_comment 作业执行。"""

import json
import os
from pathlib import Path
import re
import subprocess
import time
from urllib.parse import quote

APPROVE = "/ci-approved"
# Flathub 风格别名映射到同一动作
ALIASES = {
    "bot, build": APPROVE,
    "bot, status": "/ci-status",
    "bot, retry": "/ci-retry",
    "bot, cancel": "/ci-cancel",
}
COMMANDS = {APPROVE, "/ci-status", "/ci-retry", "/ci-cancel", *ALIASES}
GATE = "Check CI request"
WAIT_STEP = "Waiting for /ci-approved"
WORKFLOW = ".github/workflows/pr-ci.yml"


def api(path, body=None):
    """使用 Actions 提供的短期令牌；不拼接 shell 命令或打印响应中的用户内容。"""
    args = ["gh", "api", f"repos/{os.environ['GITHUB_REPOSITORY']}/{path}"]
    if body is not None:
        args += ["-X", "POST", "--input", "-"]
    data = subprocess.check_output(args, input=json.dumps(body).encode() if body is not None else None, timeout=30)
    return json.loads(data) if data.strip() else {}


def command(comment):
    """只接受人类用户新建的单行完整指令。"""
    if comment.get("user", {}).get("type") != "User" or comment.get("performed_via_github_app"):
        return None
    if not comment.get("created_at") or comment["created_at"] != comment.get("updated_at"):
        return None
    text = comment.get("body", "")
    return ALIASES.get(text, text if text in COMMANDS else None)


def live_head(number):
    """草稿、已关闭或目标分支不受支持的 PR 不得调度。"""
    pr = api(f"pulls/{number}")
    if pr["state"] != "open" or pr["draft"]:
        return None
    base = pr["base"]["ref"]
    if base not in ("master", "dev", "ci_test") and not re.fullmatch(r"v[^/]*", base):
        return None
    sha = pr["head"]["sha"]
    return sha if re.fullmatch("[0-9a-f]{40}", sha) else None


def matches(run, number, sha):
    """同时匹配工作流路径、事件、PR 编号和提交，防止相同 SHA 的其他 PR 被触发。"""
    return (run["event"] == "pull_request" and run["path"] == WORKFLOW
            and run["head_sha"] == sha and run["display_title"] == f"PR CI #{number} @ {sha}")


def latest(number, sha):
    """只查当前提交，绝不回退到旧提交或同名的其他工作流。"""
    runs = api(f"actions/runs?event=pull_request&head_sha={sha}&per_page=100")["workflow_runs"]
    return max((r for r in runs if matches(r, number, sha)), key=lambda r: r["id"], default=None)


def waiting_job(run):
    """仅可唤醒明确停在等待指令步骤的作业，不能借重复评论重试构建失败。"""
    if run["status"] != "completed" or run["conclusion"] != "failure":
        return None
    jobs = api(f"actions/runs/{run['id']}/jobs?filter=latest&per_page=100")["jobs"]
    return next((job["id"] for job in jobs if job["name"] == GATE and job["conclusion"] == "failure"
                 and any(s["name"] == WAIT_STEP and s["conclusion"] == "failure" for s in job["steps"])), None)


def dispatch(event):
    """评论端不检出 PR，不接受用户传入的仓库、SHA、工作流或作业编号。"""
    issue = event.get("issue", {})
    comment = event.get("comment", {})
    cmd = command(comment)
    if event.get("action") != "created" or not issue.get("pull_request") or not cmd:
        return
    number = int(issue["number"])
    sha = live_head(number)
    if not sha:
        return
    if cmd in ("/ci-retry", "/ci-cancel"):
        login = quote(comment["user"]["login"], safe="")
        if api(f"collaborators/{login}/permission")["permission"] not in ("admin", "write", "maintain"):
            return
    run = latest(number, sha)
    if cmd == "/ci-status":
        status = "当前提交还没有 PR CI 运行。"
        if run:
            state = "等待 /ci-approved" if waiting_job(run) else run["conclusion"] or run["status"]
            status = f"[PR CI #{run['id']}]({run['html_url']}) · {state}"
        api(f"issues/{number}/comments", {"body": f"`{sha[:12]}` · {status}"})
        return
    if not run or (cmd == APPROVE and comment["created_at"] <= run["created_at"]):
        return
    run_id = run["id"]
    if cmd == APPROVE:
        # 处理评论与首次门禁结束的竞态。矩阵一旦启动，不再等待或重跑。
        for _ in range(18):
            if run["status"] == "completed":
                break
            jobs = api(f"actions/runs/{run_id}/jobs?filter=latest&per_page=100")["jobs"]
            if any(j["name"] == GATE and j["conclusion"] in ("success", "skipped") for j in jobs):
                return
            time.sleep(5)
            run = api(f"actions/runs/{run_id}")
        job = waiting_job(run)
        if not job:
            return
        endpoint = f"actions/jobs/{job}/rerun"
    elif cmd == "/ci-retry" and run["conclusion"] == "failure" and not waiting_job(run):
        endpoint = f"actions/runs/{run_id}/rerun-failed-jobs"
    elif cmd == "/ci-cancel" and run["status"] in ("queued", "in_progress", "waiting", "pending"):
        endpoint = f"actions/runs/{run_id}/cancel"
    else:
        return
    # 核对评论未删除、编辑，PR 未换头，最新运行未被替换。
    current = api(f"issues/comments/{int(comment['id'])}")
    if command(current) != cmd or live_head(number) != sha:
        return
    now = latest(number, sha)
    if now and (now["id"], now["run_attempt"], now["status"]) == (run_id, run["run_attempt"], run["status"]):
        api(endpoint, {})


def check_request(number, sha, run_id):
    """只读门禁按本轮运行创建时间查询，排除旧提交的评论及事后编辑。"""
    run = api(f"actions/runs/{run_id}")
    if not matches(run, number, sha) or live_head(number) != sha:
        raise RuntimeError("PR 已关闭、转为草稿或提交已变化")
    since = run["created_at"]
    page = 1
    while True:
        comments = api(f"issues/{number}/comments?since={quote(since)}&per_page=100&page={page}")
        for item in comments:
            if command(item) == APPROVE and item["created_at"] > since:
                return True
        if len(comments) < 100:
            return False
        page += 1


def retry_capacity(run):
    """仅对托管运行器未分配的失败补跑一次，不重试测试失败或人工取消。"""
    title = re.fullmatch(r"PR CI #([1-9][0-9]*) @ ([a-f0-9]{40})", run.get("display_title", ""))
    if not title or run.get("conclusion") != "failure" or run["run_attempt"] > 2:
        return
    number, sha = int(title[1]), title[2]
    if not matches(run, number, sha) or live_head(number) != sha:
        return
    run_id = int(run["id"])
    if run["run_attempt"] == 2:
        # 首次运行可能已经直接接收评论。只允许把一次等待门禁的失败排除在预算之外。
        first = api(f"actions/runs/{run_id}/attempts/1/jobs?per_page=100")["jobs"]
        if not any(j["name"] == GATE and any(step["name"] == WAIT_STEP and step["conclusion"] == "failure"
                                             for step in j["steps"]) for j in first):
            return
    jobs = api(f"actions/runs/{run_id}/jobs?filter=latest&per_page=100")
    if jobs["total_count"] != len(jobs["jobs"]):
        return
    retry = False
    for job in jobs["jobs"]:
        if job["name"] in ("PR Validation", "Legacy required checks") or job["conclusion"] in ("success", "skipped"):
            continue
        if job["conclusion"] != "cancelled" or not job["name"].startswith(("Build / ", "Test / ")):
            return
        notes = api(f"check-runs/{int(job['id'])}/annotations")
        if not any(note["message"].startswith("The job was not acquired by Runner of type hosted") for note in notes):
            return
        retry = True
    if retry:
        current = latest(number, sha)
        if (current and current["id"] == run_id and current["run_attempt"] == run["run_attempt"]
                and current["status"] == "completed" and live_head(number) == sha):
            api(f"actions/runs/{run_id}/rerun-failed-jobs", {})


def manual_dispatch(number, action, requester):
    """手动 workflow_dispatch 与评论共用同一 PR CI 任务。

    Returns:
        dict: result in Accepted/Already running/Already verified/Not found/Denied/Stale/Failed
    """
    number = int(number)
    sha = live_head(number)
    if not sha:
        return {"status": "Stale", "detail": "PR 已关闭或转为草稿"}
    if action in ("retry", "cancel"):
        login = quote(requester, safe="")
        if api(f"collaborators/{login}/permission")["permission"] not in ("admin", "write", "maintain"):
            return {"status": "Denied", "detail": f"{requester} 无权 {action}"}
    run = latest(number, sha)
    if action == "status":
        if not run:
            return {"status": "Not found", "detail": "当前提交没有 PR CI 运行", "sha": sha}
        state = "等待放行" if waiting_job(run) else (run.get("conclusion") or run.get("status"))
        return {
            "status": "Already verified" if run.get("conclusion") == "success" else "Already running",
            "detail": state,
            "run_id": run["id"],
            "url": run.get("html_url", ""),
            "sha": sha,
        }
    if not run:
        return {"status": "Not found", "detail": "无可操作的 PR CI 任务", "sha": sha}
    run_id = run["id"]
    if action == "build":
        if run.get("conclusion") == "success":
            return {"status": "Already verified", "run_id": run_id, "url": run.get("html_url", ""), "sha": sha}
        if run.get("status") in ("queued", "in_progress", "waiting", "pending"):
            return {"status": "Already running", "run_id": run_id, "url": run.get("html_url", ""), "sha": sha}
        for _ in range(18):
            if run["status"] == "completed":
                break
            jobs = api(f"actions/runs/{run_id}/jobs?filter=latest&per_page=100")["jobs"]
            if any(j["name"] == GATE and j["conclusion"] in ("success", "skipped") for j in jobs):
                return {"status": "Already running", "run_id": run_id, "sha": sha}
            time.sleep(5)
            run = api(f"actions/runs/{run_id}")
        job = waiting_job(run)
        if not job:
            return {"status": "Failed", "detail": "未找到等待放行的门禁", "run_id": run_id, "sha": sha}
        endpoint = f"actions/jobs/{job}/rerun"
    elif action == "retry" and run["conclusion"] == "failure" and not waiting_job(run):
        endpoint = f"actions/runs/{run_id}/rerun-failed-jobs"
    elif action == "cancel" and run["status"] in ("queued", "in_progress", "waiting", "pending"):
        endpoint = f"actions/runs/{run_id}/cancel"
    else:
        return {"status": "Failed", "detail": f"操作 {action} 与当前状态不匹配", "run_id": run_id, "sha": sha}
    if live_head(number) != sha:
        return {"status": "Stale", "detail": "head 已变化", "sha": sha}
    now = latest(number, sha)
    if now and (now["id"], now["run_attempt"], now["status"]) == (run_id, run["run_attempt"], run["status"]):
        try:
            api(endpoint, {})
        except Exception as exc:
            return {"status": "Failed", "detail": str(exc), "run_id": run_id, "sha": sha}
        return {"status": "Accepted", "run_id": run_id, "url": now.get("html_url", ""), "sha": sha, "action": action}
    return {"status": "Stale", "detail": "任务已被更新运行取代", "run_id": run_id, "sha": sha}


def main():
    """调度与只读门禁使用不同事件和权限，禁止从 PR 作业调用写入入口。"""
    event = json.loads(Path(os.environ["GITHUB_EVENT_PATH"]).read_text(encoding="utf-8"))
    if os.environ["GITHUB_EVENT_NAME"] == "workflow_run":
        retry_capacity(event["workflow_run"])
        return
    if os.environ["GITHUB_EVENT_NAME"] == "issue_comment":
        dispatch(event)
        return
    if os.environ["GITHUB_EVENT_NAME"] == "workflow_dispatch":
        manual_dispatch(
            os.environ.get("PR_NUMBER") or os.environ.get("INPUT_PR_NUMBER") or "",
            os.environ.get("MANUAL_ACTION") or "build",
            os.environ.get("REQUESTER") or "",
        )
        return
    if os.environ["GITHUB_EVENT_NAME"] != "pull_request":
        raise RuntimeError("不支持的事件")
    pr = event["pull_request"]
    number, sha = int(pr["number"]), pr["head"]["sha"]
    if not check_request(number, sha, int(os.environ["GITHUB_RUN_ID"])):
        with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as output:
            print("waiting=true", file=output)
        return

    if __package__:
        from .pr_review_gate import REQUIRED_FAST_CHECKS, require_fast_checks_pass
    else:
        from pr_review_gate import REQUIRED_FAST_CHECKS, require_fast_checks_pass

    checks = tuple(c for c in REQUIRED_FAST_CHECKS if c != "dependency-review" or pr["base"]["ref"] != "ci_test")
    for _ in range(30):
        ok, reason = require_fast_checks_pass(os.environ["GITHUB_REPOSITORY"], sha, os.environ["GH_TOKEN"], checks)
        if ok:
            break
        if reason.startswith("快速检查失败"):
            raise RuntimeError(reason)
        time.sleep(10)
    else:
        raise RuntimeError(reason)
    if not check_request(number, sha, int(os.environ["GITHUB_RUN_ID"])):
        raise RuntimeError("快速检查期间放行评论已被撤回")
    print(f"已确认 PR #{number} 的当前提交 {sha}，启动只读构建和测试。")


if __name__ == "__main__":
    main()
