"""发布前离线核对 Nightly 入口与已审查的打包、签名和发布代码。"""

import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ENTRY = ".github/workflows/nightly-release.yml"
FILES = (
    ".github/workflows/nightly-packages.yml",
    ".github/workflows/nightly-version.yml",
    ".github/workflows/pack-windows.yml",
    ".github/workflows/pack-linux.yml",
    ".github/workflows/pack-macos.yml",
    "tools/python/nightly_release.py",
    "tools/python/release_policy.py",
    "tools/python/sign_update_manifest.py",
    "tools/python/update_manifest.py",
    "tools/python/update_distribution.py",
    "tools/python/verify_update_artifacts.py",
    "tools/python/versioning.py",
    "tools/python/sign_windows.ps1",
    "config/update-trust.json",
    "config/windows-signing.json",
    "tools/python/windows_signing.py",
)


def check(root, read_blob):
    """两个引用必须唯一且相同，检查未跟踪的新工具和跨平台换行。"""
    text = (root / ENTRY).read_text(encoding="utf-8")
    workflow = re.findall(
        r"^ +uses: EasyKiconverter/EasyKiConverter/\.github/workflows/nightly-packages\.yml@([a-f0-9]{40}) *$",
        text, re.M)
    tooling = re.findall(r"^ +tooling_sha: '([a-f0-9]{40})' *$", text, re.M)
    if len(workflow) != 1 or workflow != tooling:
        raise ValueError("工作流和 tooling_sha 必须唯一且固定到同一个完整提交")
    sha = workflow[0]
    for name in FILES:
        blob = read_blob(sha, name)
        if blob.replace(b"\r\n", b"\n") != (root / name).read_bytes().replace(b"\r\n", b"\n"):
            raise ValueError(f"{sha} 与当前发布工具不一致，首个差异文件为 {name}")
    return sha


def git_blob(sha, name):
    """仅从本地 Git 对象读取固定提交的文件，不执行被检查的代码。"""
    return subprocess.check_output(["git", "cat-file", "blob", f"{sha}:{name}"], cwd=ROOT)


if __name__ == "__main__":
    try:
        print(check(ROOT, git_blob))
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        raise SystemExit(f"Nightly 固定版本检查失败，须同步经审查的工具提交。{exc}") from exc
