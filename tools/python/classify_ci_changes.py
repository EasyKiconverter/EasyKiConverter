#!/usr/bin/env python3
"""根据 PR 的完整变更范围选择需要执行的 CI 检查。"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path


DOC_SUFFIXES = {".md", ".mdx", ".rst"}
DOCUMENT_CONFIG_FILES = {"Doxyfile", "mkdocs.yml", "mkdocs.yaml"}
DOCUMENT_ROOT_FILES = {"LICENSE", "NOTICE"}
STATIC_SUFFIXES = {".gif", ".ico", ".jpeg", ".jpg", ".png", ".svg", ".webp"}
WORKFLOW_PREFIXES = (".github/workflows/", ".github/actions/")
FULL_PREFIXES = ("src/", "tests/", "tools/", "deploy/")
CI_CLASSIFIER_FILES = {
    "tools/python/classify_ci_changes.py",
    "tests/python/test_classify_ci_changes.py",
}
BUILD_FILE_NAMES = {
    "VERSION.txt",  # 构建版本定义。
    "CMakeLists.txt",
    "CMakePresets.json",
    "CMakeSettings.json",
    "vcpkg.json",
    "vcpkg-configuration.json",
    "conanfile.py",
    "conanfile.txt",
    "pyproject.toml",
    "requirements.txt",
}


def parse_name_status_z(raw: bytes) -> list[str]:
    """解析 git 的 NUL 分隔变更列表，并保留重命名的旧路径和新路径。"""
    fields = raw.decode("utf-8", errors="surrogateescape").split("\0")
    paths: list[str] = []
    index = 0
    while index < len(fields) - 1:
        status = fields[index]
        index += 1
        if not status:
            continue
        path_count = 2 if status[0] in {"C", "R"} else 1
        for _ in range(path_count):
            if index >= len(fields) - 1:
                return []
            path = fields[index]
            index += 1
            if not path or "\x00" in path:
                return []
            paths.append(path)
    return paths


def is_workflow_document(path: str) -> bool:
    """判断路径是否为工作流目录中的文档，而不是可执行配置。"""
    normalized = path.replace("\\", "/")
    return normalized.startswith(WORKFLOW_PREFIXES) and Path(normalized).suffix.lower() in DOC_SUFFIXES


def is_workflow_change(path: str) -> bool:
    """判断路径是否会影响 GitHub Actions 工作流或复合 Action 配置。"""
    normalized = path.replace("\\", "/")
    return normalized.startswith(WORKFLOW_PREFIXES) and not is_workflow_document(normalized)


def is_document(path: str) -> bool:
    """判断路径是否只属于文档内容，不把可执行工作流配置当作文档。"""
    normalized = path.replace("\\", "/")
    name = Path(normalized).name
    if is_workflow_document(normalized):
        return True
    if normalized.startswith(WORKFLOW_PREFIXES):
        return False
    if normalized in DOCUMENT_CONFIG_FILES or normalized in DOCUMENT_ROOT_FILES:
        return True
    if normalized.startswith("docs/") or normalized.startswith(".github/ISSUE_TEMPLATE/"):
        return normalized.endswith(tuple(DOC_SUFFIXES)) or name in DOCUMENT_ROOT_FILES
    return Path(name).suffix in DOC_SUFFIXES


def is_qml(path: str) -> bool:
    """判断路径是否为不涉及 C++ 接口的 QML/UI 源文件。"""
    normalized = path.replace("\\", "/")
    return normalized.startswith("src/ui/qml/") and Path(normalized).suffix in {".qml", ".qmltypes"}


def is_static_resource(path: str) -> bool:
    """判断路径是否为可以独立校验的静态资源。"""
    normalized = path.replace("\\", "/")
    if normalized.startswith(("src/", "deploy/", ".github/")):
        return False
    return normalized.startswith(("assets/", "resources/")) or Path(normalized).suffix.lower() in STATIC_SUFFIXES


def is_full_validation(path: str) -> bool:
    """判断路径是否可能影响编译、测试、打包或 CI 本身。"""
    normalized = path.replace("\\", "/")
    name = Path(normalized).name
    suffix = Path(normalized).suffix.lower()
    if is_workflow_document(normalized):
        return False
    if is_workflow_change(normalized) or normalized.startswith(FULL_PREFIXES):
        return True
    if name in BUILD_FILE_NAMES or name.startswith(("CMake", "Dockerfile")):
        return True
    if suffix in {
        ".c",
        ".cc",
        ".cpp",
        ".h",
        ".hpp",
        ".cmake",
        ".json",
        ".lock",
        ".qrc",
        ".rc",
        ".py",
        ".sh",
        ".bat",
        ".ps1",
        ".yml",
        ".yaml",
    }:
        return True
    return False


def is_ci_classifier_file(path: str) -> bool:
    """判断路径是否只影响变更范围分类器及其回归测试。"""
    return path.replace("\\", "/") in CI_CLASSIFIER_FILES


def classify_paths(paths: list[str]) -> dict[str, str | bool | int]:
    """按最保守规则生成 CI 范围分类，无法判断时选择完整验证。"""
    if not paths:
        return {
            "classification": "unknown",
            "run_full": True,
            "run_ui": False,
            "run_resources": False,
            "run_classifier_tests": False,
            "run_workflow": True,
            "docs_changed": False,
            "safe_fallback": True,
            "changed_files": 0,
        }

    categories: set[str] = set()
    for path in paths:
        if not path or "\x00" in path:
            categories.add("full")
        elif is_ci_classifier_file(path):
            categories.add("classifier")
        elif is_document(path):
            categories.add("docs")
        elif is_qml(path):
            categories.add("qml")
        elif is_static_resource(path):
            categories.add("resources")
        elif is_full_validation(path):
            categories.add("full")
        else:
            categories.add("full")

    if categories == {"docs"}:
        classification = "docs-only"
    elif categories == {"classifier"}:
        classification = "classifier-only"
    elif categories <= {"docs", "classifier"}:
        classification = "docs-and-classifier-only"
    elif categories == {"resources"}:
        classification = "resources-only"
    elif categories == {"qml"}:
        classification = "qml-only"
    elif "full" in categories:
        classification = "full"
    else:
        classification = "mixed"

    return {
        "classification": classification,
        "run_full": "full" in categories,
        "run_ui": "qml" in categories,
        "run_resources": "resources" in categories,
        "run_classifier_tests": "classifier" in categories,
        "run_workflow": any(is_workflow_change(path) for path in paths),
        "docs_changed": "docs" in categories,
        "safe_fallback": False,
        "changed_files": len(paths),
    }


def changed_paths(base: str, head: str, repository: Path) -> tuple[list[str], bool, str]:
    """读取 base...head 的完整变更，异常时返回安全回退标志。"""
    if not base or not head:
        return [], True, "base 或 head SHA 缺失"
    command = [
        "git",
        "-C",
        str(repository),
        "diff",
        "--name-status",
        "-z",
        "--find-renames",
        "--find-copies",
        f"{base}...{head}",
    ]
    try:
        result = subprocess.run(command, check=True, capture_output=True)
    except (OSError, subprocess.CalledProcessError) as error:
        return [], True, f"无法读取完整 diff：{error}"
    paths = parse_name_status_z(result.stdout)
    if not paths and result.stdout:
        return [], True, "无法解析 git diff 的文件列表"
    return paths, False, ""


RELEASE_PR_QUERY = """
query($owner: String!, $repo: String!, $branch: String!) {
  repository(owner: $owner, name: $repo) {
    pullRequests(states: OPEN, baseRefName: "master", headRefName: $branch, first: 20) {
      nodes {
        number state headRefName headRefOid baseRefName mergeable
        headRepository { nameWithOwner }
      }
    }
  }
}
"""


def matching_release_pr(repository: str, branch: str, head: str) -> int | None:
    """只信任同仓库、同分支、同一提交且能生成合并结果的开放发布 PR。"""
    owner, repo = repository.split("/", 1)
    result = subprocess.run(
        [
            "gh", "api", "graphql", "-f", f"query={RELEASE_PR_QUERY}",
            "-f", f"owner={owner}", "-f", f"repo={repo}", "-f", f"branch={branch}",
        ],
        check=True, capture_output=True, text=True, timeout=10,
    )
    response = json.loads(result.stdout)
    if response.get("errors"):
        raise ValueError("GitHub GraphQL 返回错误")
    for pr in response["data"]["repository"]["pullRequests"]["nodes"]:
        if (
            pr["state"] == "OPEN"
            and pr["baseRefName"] == "master"
            and pr["headRefName"] == branch
            and pr["headRefOid"] == head
            and pr["mergeable"] == "MERGEABLE"
            and (pr["headRepository"] or {}).get("nameWithOwner") == repository
            and type(pr["number"]) is int and pr["number"] > 0
        ):
            return pr["number"]
    return None


def deduplicate_version_push(values: dict[str, str | bool | int], head: str) -> None:
    """只关闭重复 push 的执行开关，保留原始 diff 分类和验证计划。"""
    branch = os.environ.get("GITHUB_REF_NAME", "")
    repository = os.environ.get("GITHUB_REPOSITORY", "")
    if (
        os.environ.get("GITHUB_EVENT_NAME") != "push"
        or os.environ.get("GITHUB_REF_TYPE") != "branch"
        or not re.fullmatch(r"v[0-9]+\.[0-9]+(?:\.[0-9]+)?", branch)
        or not re.fullmatch(r"[0-9a-f]{40}", head)
        or head != os.environ.get("GITHUB_SHA")
        or not repository
        or not os.environ.get("GH_TOKEN")
    ):
        return
    try:
        number = matching_release_pr(repository, branch, head)
    except (OSError, subprocess.SubprocessError, ValueError, KeyError, TypeError, AttributeError) as exc:
        print(f"查询发布 PR 失败（{type(exc).__name__}），按原变更范围执行。", file=sys.stderr)
        return
    if number is None:
        return
    print(f"发布 PR #{number} 已覆盖 {branch}@{head}，跳过重复 push 任务。", file=sys.stderr)
    values.update(
        duplicate_release_pr=number,
        run_full=False,
        run_ui=False,
        run_resources=False,
        run_classifier_tests=False,
    )


def write_outputs(values: dict[str, str | bool | int], output_path: str) -> None:
    """写入 GitHub Actions 输出，同时在本地打印同样的键值。"""
    lines = [f"{key}={str(value).lower() if isinstance(value, bool) else value}" for key, value in values.items()]
    if output_path:
        with open(output_path, "a", encoding="utf-8") as output:
            output.write("\n".join(lines) + "\n")
    print("\n".join(lines))


def main() -> int:
    """执行分类并在异常输入时选择完整验证。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--deduplicate-version-push", action="store_true", help="跳过发布 PR 已覆盖的版本分支推送")
    parser.add_argument("--base", default="")
    parser.add_argument("--head", default="")
    parser.add_argument("--repository", type=Path, default=Path.cwd())
    parser.add_argument("--github-output", default="")
    args = parser.parse_args()

    paths, fallback, reason = changed_paths(args.base, args.head, args.repository)
    values = classify_paths(paths)
    if fallback:
        values.update(
            classification="full-fallback",
            run_full=True,
            run_ui=False,
            run_resources=False,
            run_classifier_tests=False,
            run_workflow=True,
            docs_changed=False,
            safe_fallback=True,
            changed_files=0,
        )
    if args.deduplicate_version_push:
        deduplicate_version_push(values, args.head)
        # 版本分支进入 master 时验证完整合并结果，即使末次修改仅涉及文档。
        if (os.environ.get("GITHUB_EVENT_NAME") == "pull_request"
                and os.environ.get("GITHUB_BASE_REF") == "master"
                and re.fullmatch(r"v[0-9]+\.[0-9]+(?:\.[0-9]+)?", os.environ.get("GITHUB_HEAD_REF", ""))):
            values.update(classification="full", run_full=True)
    write_outputs(values, args.github_output)
    if reason:
        print(f"分类回退原因：{reason}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
