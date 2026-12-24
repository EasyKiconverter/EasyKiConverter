"""为 Windows 打包目录写入可供更新检查识别的分发身份。"""

import argparse
import json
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
        "channel": info["channel"],
        "version": info["display"],
    }


def main():
    """在已准备好的分发目录写入身份，失败时终止打包。"""
    parser = argparse.ArgumentParser(description=__doc__)  # 打包参数。
    parser.add_argument("directory", type=Path)
    parser.add_argument("version")
    parser.add_argument("architecture")
    parser.add_argument("distribution")
    parser.add_argument("--check", action="store_true", help="只校验已解包的分发身份")
    args = parser.parse_args()  # 工作流传入的制品信息。
    if not (args.directory / "easykiconverter.exe").is_file():
        parser.error("分发目录缺少主程序")
    if args.distribution == "installer" and not (args.directory / "easyki-update-worker.exe").is_file():
        parser.error("安装版缺少独立更新助手")
    data = identity(args.version, args.architecture, args.distribution)  # 当前包的身份。
    target = args.directory / "distribution.json"  # 仅写入目标打包目录。
    if args.check:
        if not target.is_file() or json.loads(target.read_text(encoding="utf-8")) != data:
            parser.error("分发身份缺失或与目标制品不符")
        return
    target.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
