"""GitHub Actions 的只读发布判定。写权限仅留给上传和审批后的发布步骤。"""

from __future__ import annotations

import hashlib
import json
import os
import re
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path

if __package__:
    from .versioning import ROOT, current, parse
else:
    from versioning import ROOT, current, parse


def release_version(tag):
    """只接受规范标签，兼容历史大写前缀。"""
    version = parse(tag)
    if not version.tag or tag not in (version.tag, "V" + version.display):
        raise ValueError(f"非法发布标签 {tag}")
    return version


def previous_release(version, root=ROOT, target="HEAD"):
    """在目标提交可达的标签中按阶段和数字优先级选择基线，首次发布返回空值。"""

    def git(*args):
        return subprocess.check_output(["git", *args], cwd=root, text=True).strip()

    if git("rev-parse", "--is-shallow-repository") != "false":
        raise ValueError("发布说明需要完整 Git 历史")
    # 显式剥离附注标签，避免同名分支参与解析。
    commit = git("rev-parse", "--verify", f"{target}^{{commit}}")
    tags = git(
        "for-each-ref", f"--merged={commit}", "--format=%(refname:strip=2)", "refs/tags"
    )
    candidates = []
    for tag in tags.splitlines():
        try:
            prior = release_version(tag)
        except ValueError:
            continue
        if prior.key >= version.key:
            continue
        same_series = version.base == prior.base
        if prior.kind == "rc" and not (version.kind == "rc" and same_series):
            continue
        # 同系列 RC 优先于稳定版回退，维护版优先同系列稳定标签。
        priority = same_series and (prior.kind == "rc" or version.kind == "maintenance")
        candidates.append((priority, prior.key, tag == prior.tag, tag))
    return max(candidates)[-1] if candidates else None


def release_range(version, root=ROOT, target="HEAD"):
    """返回统一日志范围及上个标签，缺少历史标签时包含全部可达提交。"""
    previous = previous_release(version, root, target)
    return (f"refs/tags/{previous}..{target}" if previous else target), previous


def validate_target(tag, ref, expected, head, peeled, branches, project):
    """校验执行引用、授权的提交和远程分支包含关系。"""
    version = release_version(tag)
    if (
        ref != "refs/tags/" + tag
        or not re.fullmatch("[0-9a-f]{40}", expected)
        or expected != peeled
        or head != peeled
    ):
        raise ValueError("执行 ref、标签提交、HEAD 或指定 SHA 不一致")
    if version.display != project.display:
        raise ValueError("标签与 VERSION.txt 不一致")
    allowed = {"origin/" + version.branch}
    if version.kind != "rc":
        allowed.add("origin/master")
    if not allowed.intersection(branches):
        raise ValueError(f"发布提交不在允许的分支上 {sorted(allowed)}")
    return version


def publication(version, releases):
    """从所有已公开的稳定版决定 Latest，不依赖 API 的时间排序。"""
    latest = bool(version.mapping()["linux"])
    for item in releases:
        if item["draft"]:
            continue
        tag = item["tag_name"]
        try:
            other = parse(tag)
        except ValueError:
            # 不将非版本标签解释为稳定版。
            continue
        if version.key == other.key:
            raise ValueError("等价版本已发布")
        if (
            not item["prerelease"]
            and other.kind in ("feature", "maintenance")
            and other.key > version.key
        ):
            latest = False
    return latest


def command(*args):
    """执行固定的只读命令并要求成功。"""
    return subprocess.check_output(args, text=True).strip()


def outputs(**values):
    """输出单行工作流字段。"""
    with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as stream:
        for key, value in values.items():
            if "\n" in value or "\r" in value:
                raise ValueError("非法工作流输出")
            print(f"{key}={value}", file=stream)


def nightly(env, project, head):
    """每次运行只计算一次，跨日的矩阵任务仍共享同一标识。"""
    target = env.get("NIGHTLY_TARGET_SHA") or env["GITHUB_SHA"]
    source_ref = env.get("NIGHTLY_SOURCE_REF")
    if env["GITHUB_REF_TYPE"] != "branch" or head != target:
        raise ValueError("夜间构建仅允许指定分支提交")
    if source_ref is not None and source_ref != f"refs/heads/{project.branch}":
        raise ValueError("夜间源码分支与 VERSION.txt 不一致")
    attempt = int(env["GITHUB_RUN_ATTEMPT"])
    if not 1 <= attempt <= 99:
        raise ValueError("重跑次数超出序号范围")
    serial = int(env["GITHUB_RUN_NUMBER"]) * 100 + attempt
    return project.nightly(
        datetime.now(timezone.utc).strftime("%Y%m%d"), serial, head[:12]
    )


def asset_fingerprint(pairs):
    """按文件名绑定全部制品及校验和，不依赖上传顺序。"""
    records = sorted(pairs)
    if not records or any(
        not digest or not re.fullmatch("sha256:[0-9a-f]{64}", digest)
        for _, digest in records
    ):
        raise ValueError("缺少制品 SHA256")
    return hashlib.sha256(json.dumps(records).encode()).hexdigest()


def local_assets(directory):
    """分块计算，避免大安装包常驻内存。"""
    for path in directory.iterdir():
        digest = hashlib.sha256()
        with path.open("rb") as stream:
            for block in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(block)
        yield path.name, "sha256:" + digest.hexdigest()


def main(mode):
    if mode == "range":
        tag = os.environ["TAG_NAME"]
        print(release_range(release_version(tag), target=f"refs/tags/{tag}")[0])
        return
    if mode == "fingerprint":
        outputs(fingerprint=asset_fingerprint(local_assets(Path("release_assets"))))
        return
    env = os.environ
    head = command("git", "rev-parse", "HEAD")
    project = current()
    if mode == "nightly":
        build = nightly(env, project, head)
        print(env["GITHUB_REF"], head, build.display)
        outputs(version=build.display)
        return
    tag = env.get("RELEASE_TAG", "")
    if mode == "build":
        override = env.get("NIGHTLY_VERSION", "")
        version = project
        if override:
            version = parse(override)
            expected = project.nightly("20260101")  # 同一发布线的夜间版本。
            if (
                tag
                or env.get("NIGHTLY_TARGET_SHA", head) != head
                or version.kind != "dev"
                or not override.endswith("+git." + head[:12])
                or (version.major, version.minor, version.patch) != (
                    expected.major,
                    expected.minor,
                    expected.patch,
                )
            ):
                raise ValueError("夜间构建目标不一致")
        elif tag:
            version = release_version(tag)
            if (
                project != version
                or command("git", "rev-parse", f"refs/tags/{tag}^{{commit}}") != head
            ):
                raise ValueError("打包版本与源码不一致")
        values = version.mapping()
        outputs(
            VERSION=version.display,
            GIT_HASH=head[:12],
            VER_INFO=f"{version.display} ({head})",
            WINDOWS=values["windows"] or "",
            MACOS=values["macos"] or "",
        )
        return
    if mode not in ("resolve", "stage", "publish"):
        raise ValueError("未知模式")
    release_version(tag)
    expected = env["EXPECTED_SHA"]
    if env["GITHUB_SHA"] != expected:
        raise ValueError("事件提交与指定提交不一致")
    peeled = command("git", "rev-parse", "--verify", f"refs/tags/{tag}^{{commit}}")
    branches = command(
        "git",
        "for-each-ref",
        "--format=%(refname:strip=2)",
        "--contains",
        peeled,
        "refs/remotes/origin",
    ).splitlines()
    version = validate_target(
        tag, env["GITHUB_REF"], expected, head, peeled, branches, project
    )
    # 审批等待期间标签、Draft 和 Latest 都可能变化。
    pages = json.loads(
        command(
            "gh",
            "api",
            "--paginate",
            "--slurp",
            "repos/{owner}/{repo}/releases?per_page=100",
        )
    )
    releases = [item for page in pages for item in page]
    latest = publication(version, releases)
    drafts = [item for item in releases if item["draft"] and item["tag_name"] == tag]
    if len(drafts) > 1 or (mode == "publish" and len(drafts) != 1):
        raise ValueError("发布草稿数量不正确")
    if mode == "publish":
        actual = asset_fingerprint(
            (asset["name"], asset["digest"]) for asset in drafts[0]["assets"]
        )
        if actual != env["EXPECTED_ASSETS"]:
            raise ValueError("草稿制品在校验后发生变化")
    outputs(
        tag_name=tag,
        version=version.display,
        target_sha=head,
        prerelease=str(version.kind == "rc").lower(),
        latest=str(latest).lower(),
        draft=str(bool(drafts)).lower(),
    )


if __name__ == "__main__":
    main(sys.argv[1])
