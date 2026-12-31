"""从本地打包目录独立复算更新清单。只检查文件，不执行包内程序。"""

from __future__ import annotations

import hashlib
import json
import stat
import zipfile
from pathlib import Path

if __package__:
    from .update_distribution import INVENTORY, check_entry, identity
    from .update_manifest import MAX_FILE, inventory, require
else:
    from update_distribution import INVENTORY, check_entry, identity
    from update_manifest import MAX_FILE, inventory, require


def digest(stream):
    """单次最多读取 1 MiB，不把整个安装包读入内存。"""
    result = hashlib.sha256()  # 对实际读取到的全部字节负责。
    for block in iter(lambda: stream.read(1024 * 1024), b""):
        result.update(block)
    return result.hexdigest()


def check_pe(stream, cpu):
    """读取归档内主程序和助手的真实 PE 机器类型。"""
    header = stream.read(64)  # DOS 头中的 PE 偏移量。
    offset = int.from_bytes(header[60:64], "little")
    require(header.startswith(b"MZ") and 64 <= offset <= 1024 * 1024, "PE 头损坏")
    stream.read(offset - 64)
    machine = b"\x64\x86" if cpu == "x86_64" else b"\x64\xaa"  # AMD64 或 ARM64。
    require(stream.read(6) == b"PE\x00\x00" + machine, "PE 架构不符")


def check_zip(path, version, cpu, kind):
    """禁止 ZIP 穿越、链接、重复条目和超大元数据，复核已登记的便携文件。"""
    with zipfile.ZipFile(path) as archive:
        members = {}  # 只使用归档内数据，不提取到工作区。
        seen = set()  # 防止在 Windows 上别名碰撞。
        total = 0  # 防止压缩炸弹消耗过多资源。
        for entry in archive.infolist():
            name = entry.filename.replace("\\", "/")  # ZIP 目录分隔符。
            if name.endswith("/"):
                name = name[:-1]
            total += entry.file_size
            require(total <= 4 * MAX_FILE and len(seen) < 50000 and entry.file_size <= MAX_FILE, "归档超限")
            require(not stat.S_ISLNK(entry.external_attr >> 16) and not entry.flag_bits & 1
                    and name.casefold() not in seen and all(
                        p and p.rstrip(". ") == p and not any(ord(c) < 32 or c in ':*?"<>|' for c in p)
                        for p in name.split("/")), "归档条目冲突或不安全")
            seen.add(name.casefold())
            if not entry.is_dir():
                members[name] = entry
        marker = members.get("distribution.json")  # 分发身份与目标版本和实际分发类型必须一致。
        require(marker and marker.file_size <= 4096
                and json.loads(archive.read(marker)) == identity(version, cpu, kind), "Windows 分发身份无效")
        for executable in ("easykiconverter.exe", "easyki-update-worker.exe"):
            require(executable in members, "缺少应用或安装助手")
            with archive.open(members[executable]) as stream:
                check_pe(stream, cpu)
        if kind == "portable":
            index = members.pop(INVENTORY, None)  # 自身不参与摘要。
            require(index and index.file_size <= 8 * 1024 * 1024, "便携版缺少受控文件清单")
            rows = []  # 清单必须与每个实际文件逐一对应。
            for name in sorted(members):
                with archive.open(members[name]) as stream:
                    rows.append(f"{digest(stream)}  {name}\n")
            require(archive.read(index) == "".join(rows).encode("utf-8"), "便携包实际内容与文件清单不符")


def inspect(path, target, meta):
    """校验可直接读取的元数据。原生容器还由对应平台打包任务复核架构。"""
    kind, cpu = meta["distribution"], meta["architecture"]
    if kind in ("portable", "msix"):
        check_zip(path, target.version, cpu, kind)
        return
    with path.open("rb") as stream:
        header = stream.read(20)  # Linux 原生容器及安装器的标记。
        if kind == "appimage":
            machine = 62 if cpu == "x86_64" else 183  # ELF 机器类型。
            require(header.startswith(b"\x7fELF\x02\x01") and header[8:11] == b"AI\x02"
                    and int.from_bytes(header[18:20], "little") == machine, "AppImage 架构或格式不匹配")
        elif kind == "dmg":
            require(path.stat().st_size >= 512, "磁盘映像过小")
            stream.seek(-512, 2)
            require(stream.read(4) == b"koly", "磁盘映像缺少 UDIF 标记")
        else:
            magic = {"installer": b"MZ", "deb": b"!<arch>\n", "rpm": b"\xed\xab\xee\xdb",
                     "arch": b"\x28\xb5\x2f\xfd"}  # 不用 Inno 引导程序本身推断负载架构。
            require(header.startswith(magic[kind]), "安装包容器错误")


def collect(root: Path, target):
    """重新读取并验证精确资产集合、文件大小、单包 SHA256 和汇总清单。"""
    check_entry(root)
    expected = inventory(target.channel, target.version)  # 未列入矩阵的文件不能自动进入签名。
    nightly = target.channel == "nightly"
    sums = f"SHA256SUMS-{target.version}" if nightly else "SHA256SUMS"  # 必须与原发布校验逻辑一致。
    names = set(expected) | {name + ".sha256sum" for name in expected} | {sums}
    if nightly:
        names.add(f"build-{target.version}.json")
    paths = list(root.iterdir())  # 禁止使用目录或指向其他文件的链接。
    require({p.name for p in paths} == names, "制品或校验文件缺失或多余")
    for path in paths:
        check_entry(path)
        require(path.is_file(), "制品必须是普通文件")
    result = []  # 按名称排序以确保同一组制品只有一种序列化结果。
    for name, meta in sorted(expected.items()):
        path = root / name
        size = path.stat().st_size
        require(0 < size <= MAX_FILE, "包大小超出更新服务限制")
        inspect(path, target, meta)
        with path.open("rb") as stream:
            actual = digest(stream)
        sidecar = root / (name + ".sha256sum")
        require(sidecar.stat().st_size <= 1024 and sidecar.read_text(encoding="ascii").rstrip("\r\n")
                in (actual + "  " + name, actual + " *" + name), "单包校验不一致")
        result.append(dict(meta, name=name, size=size, sha256=actual))
    aggregate = root / sums
    require(aggregate.stat().st_size <= 65536 and sorted(aggregate.read_text(encoding="ascii").splitlines())
            == sorted(a["sha256"] + "  " + a["name"] for a in result), "汇总校验不一致")
    return result
