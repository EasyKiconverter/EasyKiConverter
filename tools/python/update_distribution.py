"""为 Windows 打包目录写入可供更新检查识别的分发身份。"""

import argparse
import hashlib
import json
import os
import stat
from pathlib import Path

if __package__:
    from .versioning import parse
else:
    from versioning import parse


def identity(version, architecture, distribution):
    """复用项目版本规则，禁止预发布包冒用正式安装身份。"""
    info = parse(version).mapping()  # 项目版本及对应通道。
    if architecture not in ("x86_64", "arm64"):
        raise ValueError("不支持的 Windows 架构")
    if distribution not in ("installer", "portable", "msix"):
        raise ValueError("不支持的 Windows 分发类型")
    if info["channel"] != "stable" and distribution != "portable":
        raise ValueError("预发布版本仅支持便携包")
    return {
        "schemaVersion": 1,
        "applicationId": "EasyKiConverter",
        "platform": "windows",
        "architecture": architecture,
        "distribution": distribution,
        "channel": "beta" if info["channel"] == "preview" else info["channel"],
        "version": info["display"],
    }


INVENTORY = "EasyKiConverter.files"  # 仅管理交付文件，不接管用户自行添加的内容。


def check_entry(path):
    """拒绝链接、连接点和其他重解析对象，检查后才可降入子目录。"""
    attrs = path.lstat()  # 不跟随待检查的路径。
    if stat.S_ISLNK(attrs.st_mode) or getattr(attrs, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        raise ValueError("分发目录不得包含链接或重解析点")


def portable_files(root):
    """为便携包生成按相对路径排序的唯一文件清单。"""
    check_entry(root)
    rows = {}  # 路径到摘要的映射。
    folded = set()  # Windows 不区分大小写的文件名不能重复。

    def fail(error):
        """不能因为访问权限不足而遗漏文件。"""
        raise error

    for directory, directories, files in os.walk(root, onerror=fail):
        for name in directories + files:
            path = Path(directory) / name  # 准备扫描的条目。
            check_entry(path)
            rel = path.relative_to(root).as_posix()  # 统一为正斜杠。
            if (name.rstrip(". ") != name or any(c in name for c in '\\:*?"<>|')
                    or any(ord(c) < 32 for c in name) or rel.casefold() in folded):
                raise ValueError("非法或重复的便携包路径")
            folded.add(rel.casefold())
            if name in directories or rel == INVENTORY:
                continue
            if not path.is_file():
                raise ValueError("便携包只允许普通文件")
            digest = hashlib.sha256()  # 逐块读取，避免将整个运行库载入内存。
            with path.open("rb") as stream:
                for block in iter(lambda: stream.read(1024 * 1024), b""):
                    digest.update(block)
            rows[rel] = digest.hexdigest()
    return "".join(f"{rows[key]}  {key}\n" for key in sorted(rows)).encode("utf-8")


def main():
    """在已准备好的分发目录写入身份，失败时终止打包。"""
    parser = argparse.ArgumentParser(description=__doc__)  # 打包参数。
    parser.add_argument("directory", type=Path)
    parser.add_argument("version")
    parser.add_argument("architecture")
    parser.add_argument("distribution")
    parser.add_argument("--check", action="store_true", help="只校验已解包的分发身份")
    parser.add_argument("--check-pe", action="store_true", help="检查待签名 Windows 二进制架构")
    args = parser.parse_args()  # 工作流传入的制品信息。
    check_entry(args.directory)
    if not (args.directory / "easykiconverter.exe").is_file():
        parser.error("分发目录缺少主程序")
    if args.distribution in ("installer", "portable") and not (args.directory / "easyki-update-worker.exe").is_file():
        parser.error("分发目录缺少独立更新助手")
    data = identity(args.version, args.architecture, args.distribution)  # 当前包的身份。
    if args.check_pe:
        if __package__:
            from .verify_update_artifacts import check_pe
        else:
            from verify_update_artifacts import check_pe
        for name in ("easykiconverter.exe", "easyki-update-worker.exe", "easyki-log-worker.exe"):
            path = args.directory / name  # 仅允许入口程序及两种独立助手进入签名流程。
            check_entry(path)
            with path.open("rb") as stream:
                check_pe(stream, args.architecture)
    target = args.directory / "distribution.json"  # 仅写入目标打包目录。
    if os.path.lexists(target):
        check_entry(target)
    if args.check:
        if not target.is_file() or json.loads(target.read_text(encoding="utf-8")) != data:
            parser.error("分发身份缺失或与目标制品不符")
    else:
        target.write_bytes((json.dumps(data, indent=2) + "\n").encode("utf-8"))
    if args.distribution == "portable":
        inventory = args.directory / INVENTORY  # 与更新助手共享的原始文件清单。
        expected = portable_files(args.directory)  # 对解包后的每个文件重新计算摘要。
        if args.check:
            if not inventory.is_file() or inventory.read_bytes() != expected:
                parser.error("便携包文件清单与实际文件不符")
        else:
            inventory.write_bytes(expected)


if __name__ == "__main__":
    main()
