"""从 VERSION.txt 校验和同步版本。分发材料仅在验证源码归档后生成，不执行远程写入。"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from datetime import datetime, timezone
from pathlib import Path
from xml.etree import ElementTree
from xml.parsers import expat
from xml.sax.saxutils import escape

if __package__:
    from .release_policy import release_range
    from .versioning import ROOT, current, parse
else:
    sys.dont_write_bytecode = True  # 查询命令不在源码目录中创建字节码。
    from release_policy import release_range
    from versioning import ROOT, current, parse

META = "deploy/metainfo/io.github.tangsangsimida.easykiconverter.metainfo.xml"
APPX = "deploy/windows/AppxManifest.xml"
SOURCE = "https://github.com/EasyKiconverter/EasyKiConverter"


def replace(text, pattern, replacement):
    """只操作唯一的目标字段，避免模板漂移后误写。"""
    result, count = re.subn(
        pattern, lambda match: match[1] + replacement, text, flags=re.MULTILINE
    )
    if count != 1:
        raise ValueError(f"模板字段应唯一匹配 {pattern}，实际 {count}")
    return result


def version_text(path):
    """按 UTF-8 原样读取版本文件，保留每一处原始换行。"""
    text = path.read_bytes().decode("utf-8")
    if text.startswith("\ufeff"):
        raise ValueError(f"版本文件不能包含 BOM {path}")
    return text


def validate_release_metadata(root, xml, appx, target, *, archive=None):
    """校验稳定版字段和截图来源，仅对正式版返回已同步的 XML。"""
    latest = ElementTree.fromstring(xml).find("releases/release")
    identity = ElementTree.fromstring(appx).find("{*}Identity")
    if latest is None or identity is None:
        raise ValueError("缺少稳定版商店元数据")
    stable = parse(latest.get("version", ""))
    mapping = stable.mapping()
    publish = target.mapping()["linux"] is not None
    if (
        latest.get("version") != stable.display
        or not mapping["windows"]
        or identity.get("Version") != mapping["windows"]
        or (publish and target != stable)
    ):
        raise ValueError("AppStream、MSIX 与稳定版本不一致")

    # 用解析器定位截图元素的字节范围，不序列化整份 XML 或替换历史记录。
    raw = xml.encode("utf-8")
    parser = expat.ParserCreate()
    stack = []
    edits = []
    project = re.compile(
        rb"https://raw\.githubusercontent\.com/EasyKiconverter/EasyKiConverter/(?:refs/tags/)?",
        re.IGNORECASE,
    )

    def start(name, _attributes):
        stack.append((name, parser.CurrentByteIndex))

    def end(_name):
        names = [name for name, _ in stack]
        _, offset = stack.pop()
        if names != ["component", "screenshots", "screenshot", "image"]:
            return
        stop = parser.CurrentByteIndex
        begin = raw.find(b">", offset, stop) + 1
        content = raw[begin:stop]
        link = project.match(content.lstrip())
        if not link:
            return
        ref_start = begin + len(content) - len(content.lstrip()) + link.end()
        ref, separator, relative = raw[ref_start:stop].strip().partition(b"/")
        path = relative.decode("utf-8")
        image = root / path
        if (
            not separator
            or not ref
            or not path
            or any(part in ("", ".", "..") for part in path.split("/"))
            or "\\" in path
            or not image.is_file()
            or root.resolve() not in image.resolve().parents
        ):
            raise ValueError(f"AppStream 截图不存在或路径非法 {path}")
        if archive is not None:
            member = archive.getmember(f"EasyKiConverter-{stable.display}/{path}")
            if (
                not member.isfile()
                or archive.extractfile(member).read() != image.read_bytes()
            ):
                raise ValueError(f"归档截图不一致 {path}")
        if ref != stable.tag.encode():
            if not publish or archive is not None:
                raise ValueError("稳定版截图与 AppStream 发布版本不一致")
            edits.append((ref_start, ref_start + len(ref)))

    parser.StartElementHandler = start
    parser.EndElementHandler = end
    parser.Parse(raw, True)
    for begin, stop in reversed(edits):
        raw = raw[:begin] + stable.tag.encode() + raw[stop:]
    ElementTree.fromstring(raw)
    return raw.decode("utf-8")


def plan(root, target, notes=False):
    """先校验全部输入及生成结果，再把修改交给事务写入。"""
    # 构建模板消费动态字段，不能再把硬编码版本当作一致。
    for name, fields in {
        "CMakeLists.txt": (
            "tools/python/versioning.py",
            "APP_DISPLAY_VERSION",
            "PROJECT_VERSION_SANITIZED",
        ),
        "src/core/Version.h.in": ('APP_VERSION = "@APP_DISPLAY_VERSION@"',),
        "resources/windows_meta.rc.in": (
            '"ProductVersion", "${APP_DISPLAY_VERSION}"',
            '"FileVersion", "${APP_DISPLAY_VERSION}"',
        ),
        "deploy/nfpm.yaml": ('version: "${VERSION}"', "version_schema: none"),
    }.items():
        template = (root / name).read_text(encoding="utf-8")
        if not all(field in template for field in fields):
            raise ValueError(f"版本模板已偏离构建映射 {name}")
    current(root)  # 验证当前版本定义。
    display = target.display
    values = target.mapping()
    if not target.tag and target.kind != "dev":
        raise ValueError("不能用历史别名或构建元数据定义发布版本")
    files = {
        "VERSION.txt": re.sub(r"^[^\r\n]+", display, version_text(root / "VERSION.txt"))
    }
    for name, pattern in [
        ("vcpkg.json", r'("version-string"\s*:\s*")[^"]+'),
        ("mkdocs.yml", r"^(  version: )[^\r\n]+"),
        ("Doxyfile", r"^(PROJECT_NUMBER[ \t]*=[ \t]*)[^\r\n]+"),
    ]:
        files[name] = replace(version_text(root / name), pattern, display)
    json.loads(files["vcpkg.json"])
    xml = version_text(root / META)
    appx = version_text(root / APPX)
    if values["linux"]:
        if not values["windows"]:
            raise ValueError("MSIX 主版本必须大于零")
        files[APPX] = replace(
            appx,
            r'(\sVersion=")[^"]+',
            values["windows"],
        )
        appx = files[APPX]
        releases = ElementTree.fromstring(xml).findall("releases/release")
        versions = [entry.get("version") for entry in releases]
        if not versions or not versions[0]:
            raise ValueError("缺少 AppStream 基线")
        if display not in versions:
            commits = []
            previous = versions[0]
            if notes:
                # 版本准备时标签尚不存在，按当前 HEAD 的祖先计算。
                history_range, tag = release_range(target, root)
                previous = tag[1:] if tag else None
                history = subprocess.check_output(
                    [
                        "git",
                        "log",
                        "--no-merges",
                        "--format=%h %s",
                        history_range,
                    ],
                    cwd=root,
                    text=True,
                )
                commits = [
                    line.split(" ", 1) for line in history.splitlines() if " " in line
                ]
            entry = generate_release_description(previous, display, commits)
            # 新增行沿用发布列表自身的换行，历史内容逐字保留。
            newline = "\r\n" if "<releases>\r\n" in xml else "\n"
            xml = replace(
                xml, r"(^  <releases>)", newline + entry.replace("\n", newline)
            )
        elif versions[0] != display or versions.count(display) != 1:
            raise ValueError("不能重写历史 AppStream 记录")
    files[META] = validate_release_metadata(root, xml, appx, target)
    return {
        root / name: body.encode()
        for name, body in files.items()
        if (root / name).read_bytes() != body.encode()
    }


def apply(changes):
    """同目录暂存，全部准备就绪后替换；失败时逆序还原。"""
    staged = {}
    backups = {}
    committed = []
    try:
        for path, data in changes.items():
            if path.is_symlink() or not path.is_file():
                raise ValueError(f"拒绝非常规文件 {path}")
            for table in (staged, backups):
                with tempfile.NamedTemporaryFile(
                    dir=path.parent, delete=False
                ) as stream:
                    table[path] = Path(stream.name)
                    stream.write(data if table is staged else path.read_bytes())
                shutil.copymode(path, table[path])
        for path, prepared in staged.items():
            os.replace(prepared, path)
            committed.append(path)
    except BaseException:
        for path in reversed(committed):
            saved = backups.pop(path)  # 恢复失败时保留备份
            os.replace(saved, path)
        raise
    finally:
        for scratch in [*staged.values(), *backups.values()]:
            scratch.unlink(missing_ok=True)


def distribution(root, version, archive, sha, pkgrel):
    """校验本地标签、归档提交和版本文件，生成独立分发材料。"""
    if (
        not version.mapping()["linux"]
        or not re.fullmatch("[a-f0-9]{40}", sha)
        or pkgrel < 1
    ):
        raise ValueError("分发需要稳定版本、完整提交 SHA 和正整数 pkgrel")
    actual = subprocess.check_output(
        ["git", "rev-parse", "--verify", f"refs/tags/{version.tag}^{{commit}}"],
        cwd=root,
        text=True,
    ).strip()
    checkout = subprocess.check_output(
        ["git", "rev-parse", "HEAD"], cwd=root, text=True
    ).strip()
    if actual != sha or checkout != sha or plan(root, version):
        raise ValueError("标签或版本文件与目标不一致")
    display = version.display
    with tarfile.open(archive, "r:gz") as source:
        if source.pax_headers.get("comment") != sha:
            raise ValueError("源码归档缺少匹配的 Git 提交")
        validate_release_metadata(
            root,
            version_text(root / META),
            version_text(root / APPX),
            version,
            archive=source,
        )
        for file in ("VERSION.txt", META):
            member = source.getmember(f"EasyKiConverter-{display}/{file}")
            if not member.isfile() or source.extractfile(member).read().replace(
                b"\r\n", b"\n"
            ) != (root / file).read_bytes().replace(b"\r\n", b"\n"):
                raise ValueError(f"归档内容不一致 {file}")
    digest = hashlib.sha256()
    with archive.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    checksum = digest.hexdigest()
    url = f"{SOURCE}/archive/refs/tags/{version.tag}.tar.gz"
    directory = root / "deploy/archlinux"
    package = (directory / "PKGBUILD").read_text(encoding="utf-8")
    info = (directory / ".SRCINFO").read_text(encoding="utf-8")
    for key, value in (("pkgver", display), ("pkgrel", str(pkgrel))):
        package = replace(package, rf"^({key}=).+$", value)
        info = replace(info, rf"^(\s*{key} = ).+$", value)
    package = replace(package, r"^(sha256sums=).+$", f"('{checksum}')")
    package = replace(
        package, r"^(source=).+$", f'("easykiconverter-{display}.tar.gz::{url}")'
    )
    info = replace(info, r"^(\s*sha256sums = ).+$", checksum)
    info = replace(
        info, r"^(\s*source = ).+$", f"easykiconverter-{display}.tar.gz::{url}"
    )
    manifest = {
        "type": "git",
        "tag": version.tag,
        "commit": sha,
        "url": SOURCE + ".git",
    }
    return {
        "PKGBUILD": package,
        ".SRCINFO": info,
        "easykiconverter.install": (directory / "easykiconverter.install").read_text(
            encoding="utf-8"
        ),
        "flathub-source.json": json.dumps(manifest, indent=2) + "\n",
        Path(META).name: version_text(root / META),
    }


def run(args):
    """只在明确传入目标版本时更新仓库，查询始终只读。"""
    version = current()
    if args.compare:
        left, right = [parse(v).key for v in args.compare]
        return {"comparison": (left > right) - (left < right)}
    if args.show is not None:
        return parse(args.show).mapping()
    if args.next:
        return version.next_version(args.next).mapping()
    if args.nightly is not None:
        return version.nightly(args.nightly, args.build, args.sha).mapping()
    if args.distribution:
        if not args.archive:
            raise ValueError("缺少 --archive")
        files = distribution(ROOT, version, args.archive, args.sha, args.pkgrel)
        if not args.dry_run:
            # 新目录整体提交，禁止写入已有维护仓库。
            if args.distribution.exists():
                raise ValueError("分发输出目录已存在")
            with tempfile.TemporaryDirectory(dir=args.distribution.parent) as temp:
                for name, body in files.items():
                    (Path(temp) / name).write_bytes(body.encode())
                Path(temp).rename(args.distribution)
        return {"files": list(files), "tag": version.tag, "sha": args.sha}
    target = parse(args.version) if args.version is not None else version
    result = target.mapping()
    if args.check and args.metainfo_only:
        raise ValueError("--check 不能缩小到单个文件")
    if args.version or args.check or args.force or args.metainfo_only:
        changes = plan(ROOT, target, args.generate_release_notes)
        if args.metainfo_only:
            if target.display != version.display:
                raise ValueError("只更新 AppStream 时必须与 VERSION.txt 一致")
            changes = {p: b for p, b in changes.items() if p == ROOT / META}
        result["changes"] = [str(p.relative_to(ROOT)) for p in changes]
        if args.check and changes:
            raise ValueError(f"版本文件不同步 {result['changes']}")
        if not args.check and not args.dry_run:
            apply(changes)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_mutually_exclusive_group()
    actions.add_argument("version", nargs="?", help="同步目标版本")
    actions.add_argument("--check", action="store_true")
    actions.add_argument("--show", metavar="VERSION")
    actions.add_argument("--compare", nargs=2)
    actions.add_argument("--next", choices=["feature", "patch", "rc"])
    actions.add_argument(
        "--nightly", nargs="?", const=datetime.now(timezone.utc).strftime("%Y%m%d")
    )
    actions.add_argument("--distribution", type=Path, metavar="NEW_DIR")
    parser.add_argument("--archive", type=Path)
    parser.add_argument("--sha", default="")
    parser.add_argument("--pkgrel", type=int, default=1)
    parser.add_argument("--build", type=int, default=1)
    for flag in ("dry-run", "json", "metainfo-only", "generate-release-notes", "force"):
        parser.add_argument("--" + flag, action="store_true")
    args = parser.parse_args()
    if args.distribution is None and (args.archive or args.pkgrel != 1):
        parser.error("--archive 和 --pkgrel 仅用于 --distribution")
    if args.nightly is None and (
        args.build != 1 or (args.sha and args.distribution is None)
    ):
        parser.error("构建号仅用于 --nightly，提交 SHA 需指定夜间构建或分发")
    try:
        result = run(args)
    except (
        OSError,
        ValueError,
        KeyError,
        ElementTree.ParseError,
        tarfile.TarError,
        subprocess.CalledProcessError,
    ) as error:
        print(
            json.dumps({"error": str(error)}, ensure_ascii=False)
            if args.json
            else str(error),
            file=sys.stderr,
        )
        return 1
    print(
        json.dumps(result, ensure_ascii=False)
        if args.json
        else "\n".join(f"{key}: {value}" for key, value in result.items())
    )
    return 0


def generate_release_description(old_version, new_version, commits):
    """
    生成 release 描述

    Args:
        old_version: 上个版本号
        new_version: 新版本号
        commits: 提交信息列表

    Returns:
        str: 格式化的 release 描述 XML
    """
    if not commits:
        # 如果没有提交，使用默认描述
        return f"""    <release version="{new_version}" date="{datetime.now().strftime("%Y-%m-%d")}">
      <description>
        <p>Version {new_version} release</p>
        <p xml:lang="zh_CN">{new_version} 版本发布</p>
      </description>
    </release>"""

    # 分类提交
    categories = {
        "feat": [],
        "fix": [],
        "refactor": [],
        "chore": [],
        "docs": [],
        "perf": [],
        "test": [],
        "i18n": [],
        "other": [],
    }

    for commit_hash, commit_message in commits:
        # 解析提交类型 (遵循约定式提交)
        commit_type = "other"
        if commit_message.startswith(("feat(", "feat:")):
            commit_type = "feat"
        elif commit_message.startswith(("fix(", "fix:")):
            commit_type = "fix"
        elif commit_message.startswith(("refactor(", "refactor:")):
            commit_type = "refactor"
        elif commit_message.startswith(("chore(", "chore:")):
            commit_type = "chore"
        elif commit_message.startswith(("docs(", "docs:")):
            commit_type = "docs"
        elif commit_message.startswith(("perf(", "perf:")):
            commit_type = "perf"
        elif commit_message.startswith(("test(", "test:")):
            commit_type = "test"
        elif commit_message.startswith(("i18n(", "i18n:")):
            commit_type = "i18n"

        # 提取提交主体（移除类型前缀）
        message_body = commit_message
        if "(" in commit_message and ")" in commit_message:
            # 格式: type(scope): message
            parts = commit_message.split(")", 1)
            if len(parts) >= 2:
                message_body = parts[1].strip(": ")
        elif ":" in commit_message:
            # 格式: type: message
            parts = commit_message.split(":", 1)
            if len(parts) >= 2:
                message_body = parts[1].strip()

        categories[commit_type].append(escape(message_body))

    # 生成 XML 描述
    xml_parts = []
    xml_parts.append(
        f'    <release version="{new_version}" date="{datetime.now().strftime("%Y-%m-%d")}">'
    )
    xml_parts.append("      <description>")

    # 添加版本描述
    if old_version:
        xml_parts.append(f"        <p>Changes from {old_version} to {new_version}</p>")
        xml_parts.append(
            f'        <p xml:lang="zh_CN">从 {old_version} 到 {new_version} 的变更</p>'
        )
    else:
        xml_parts.append(f"        <p>Version {new_version} release</p>")
        xml_parts.append(f'        <p xml:lang="zh_CN">{new_version} 版本发布</p>')

    # 生成分类列表
    category_order = [
        "feat",
        "fix",
        "perf",
        "refactor",
        "test",
        "docs",
        "i18n",
        "chore",
        "other",
    ]
    category_names = {
        "feat": ("New Features", "新功能"),
        "fix": ("Bug Fixes", "修复"),
        "perf": ("Performance Improvements", "性能改进"),
        "refactor": ("Refactoring", "重构"),
        "test": ("Testing", "测试"),
        "docs": ("Documentation", "文档"),
        "i18n": ("Internationalization", "国际化"),
        "chore": ("Chores", "其他"),
        "other": ("Other Changes", "其他变更"),
    }

    has_items = False
    for cat_type in category_order:
        items = categories[cat_type]
        if items:
            has_items = True
            cat_name_en, cat_name_zh = category_names[cat_type]
            xml_parts.append(f"        <p>{cat_name_en}:</p>")
            xml_parts.append(f'        <p xml:lang="zh_CN">{cat_name_zh}:</p>')
            xml_parts.append("        <ul>")
            for item in items:
                # 简单的中文翻译检测（如果包含中文字符）
                if any("\u4e00" <= char <= "\u9fff" for char in item):
                    xml_parts.append(f'          <li xml:lang="zh_CN">{item}</li>')
                else:
                    xml_parts.append(f"          <li>{item}</li>")
            xml_parts.append("        </ul>")

    if not has_items:
        xml_parts.append("        <p>No significant changes</p>")
        xml_parts.append('        <p xml:lang="zh_CN">无重大变更</p>')

    xml_parts.append("      </description>")
    xml_parts.append("    </release>")

    return "\n".join(xml_parts)


if __name__ == "__main__":
    sys.exit(main())
