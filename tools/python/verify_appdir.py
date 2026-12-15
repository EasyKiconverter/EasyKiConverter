"""在 Linux 打包前核对构建来源与可执行文件，拒绝为未知目录补签记录。"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path

if __package__:
    from .versioning import ROOT, parse
else:
    from versioning import ROOT, parse

RECORD = "easykiconverter-build.json"  # 可随 Actions 制品传递的来源记录
MACHINES = {"amd64": 62, "x86_64": 62, "arm64": 183, "aarch64": 183}  # ELF 机器类型


def source_identity(root, ci=False):
    """CI 使用固定检出提交，本地额外覆盖暂存、未暂存和非忽略的新文件。"""

    def git(*args):
        return subprocess.check_output(["git", *args], cwd=root)

    commit = git("rev-parse", "--verify", "HEAD^{commit}").decode().strip()
    if ci:
        return {"commit": commit}
    digest = hashlib.sha256()  # 路径与内容同时参与，捕获删除和重命名
    for name in git(
        "ls-files", "-z", "--cached", "--others", "--exclude-standard"
    ).split(b"\0"):
        if not name:
            continue
        path = root / os.fsdecode(name)
        digest.update(name + b"\0")
        if path.is_symlink():
            digest.update(b"L" + os.readlink(os.fsencode(path)))
        elif path.is_file():
            digest.update(b"F" + hashlib.sha256(path.read_bytes()).digest())
        elif path.exists():
            raise ValueError(f"无法验证源码路径 {path}")
        else:
            digest.update(b"D")
    return {"commit": commit, "source_sha256": digest.hexdigest()}


def verify_artifact_version(binary, version, timeout=10):
    """以完整显示串校验程序，比较等价的别名或不同构建元数据也不能混用。"""
    if not binary.is_file() or binary.is_symlink() or not os.access(binary, os.X_OK):
        raise ValueError(f"程序缺失或不可执行 {binary}")
    env = dict(
        os.environ,
        LD_LIBRARY_PATH=str(binary.parents[1] / "lib"),
        QT_QPA_PLATFORM="offscreen",
    )
    output = subprocess.check_output(
        [str(binary.resolve()), "--version"], env=env, timeout=timeout
    )
    display = parse(version).display  # 不能使用排序键
    if display != version or output not in (
        f"EasyKiConverter {display}".encode(),
        f"EasyKiConverter {display}\n".encode(),
    ):
        raise ValueError(f"程序版本输出不符合预期 {version}，实际 {output[:160]!r}")


def verify_appdir(appdir, version, arch, config, source, record=False):
    """在新构建完成时独占写入记录，复用时先核对摘要再执行程序。"""
    binary = appdir / "usr/bin/easykiconverter"
    manifest = appdir / RECORD
    if (
        not binary.is_file()
        or appdir.is_symlink()
        or binary.resolve() != appdir.resolve() / "usr/bin/easykiconverter"
        or manifest.is_symlink()
    ):
        raise ValueError("拒绝间接 AppDir 或程序路径")
    digest = hashlib.sha256()
    with binary.open("rb") as stream:
        header = stream.read(20)  # ELF64 小端文件头中的 e_machine
        if (
            header[:6] != b"\x7fELF\x02\x01"
            or int.from_bytes(header[18:20], "little") != MACHINES[arch]
        ):
            raise ValueError(f"程序架构与目标 {arch} 不符")
        digest.update(header)
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    expected = dict(
        source,
        version=version,
        machine=MACHINES[arch],
        config=config,
        binary_sha256=digest.hexdigest(),
    )
    if not record and (
        not manifest.is_file()
        or json.loads(manifest.read_text(encoding="utf-8")) != expected
    ):
        raise ValueError("AppDir 来源记录缺失或不匹配，请移走旧目录后重新构建")
    # 仅在核对过来源和摘要后检查动态依赖，与版本探测使用同一库目录。
    if not record and sys.platform.startswith("linux"):
        result = subprocess.run(
            ["ldd", str(binary.resolve())],
            env=dict(os.environ, LC_ALL="C", LD_LIBRARY_PATH=str(binary.parents[1] / "lib")),
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=15,
        )
        missing = [line.strip() for line in result.stdout.splitlines() if "not found" in line]
        if result.returncode or missing:
            raise ValueError("AppDir 动态依赖检查失败：" + ("; ".join(missing) or result.stdout.strip()))
    verify_artifact_version(binary, version)
    if record:
        with manifest.open("x", encoding="utf-8") as stream:
            json.dump(expected, stream, sort_keys=True)


def main():
    """记录新构建或只读复核本地及 CI 的 AppDir。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["snapshot", "record", "verify"])
    parser.add_argument("appdir", type=Path)
    parser.add_argument("version")
    parser.add_argument("arch", choices=MACHINES)
    parser.add_argument("--config", default="RelWithDebInfo")
    parser.add_argument("--ci", action="store_true")
    parser.add_argument("--before")
    parser.add_argument("--output-arch", choices=MACHINES)
    parser.add_argument("--git-hash")
    args = parser.parse_args()
    source = source_identity(ROOT, args.ci)
    if args.output_arch and MACHINES[args.arch] != MACHINES[args.output_arch]:
        raise ValueError("包架构与文件名架构不一致")
    if args.git_hash is not None and source["commit"][:12] != args.git_hash:
        raise ValueError("目标提交与当前检出不一致")
    if args.mode == "snapshot":
        print(json.dumps(source, sort_keys=True))
        return
    if (
        args.mode == "record"
        and not args.ci
        and args.before != json.dumps(source, sort_keys=True)
    ):
        raise ValueError("构建期间源码发生变化，请重新构建")
    verify_appdir(
        args.appdir, args.version, args.arch, args.config, source, args.mode == "record"
    )


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        sys.exit(f"AppDir 验证失败，停止打包。{error}")
