"""在临时目录运行真实 Win32 子进程和便携包文件切换，不请求管理员权限。"""

import hashlib
import json
import shutil
import stat
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path


def package(version):
    """创建与打包脚本一致的有界库存，不包含可运行的安装程序。"""
    content = {
        "easykiconverter.exe": version.encode(),
        "easyki-update-worker.exe": b"worker",
        "easyki-log-worker.exe": b"log",
        "distribution.json": json.dumps({"version": version}).encode(),
        "translations/app.qm": version.encode(),
    }
    content["EasyKiConverter.files"] = "".join(
        f"{hashlib.sha256(content[name]).hexdigest()}  {name}\n" for name in sorted(content)
    ).encode()
    return content


def write_zip(path, content):
    """写入真实压缩归档，恶意路径只出现在 ZIP 元数据。"""
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, data in content.items():
            archive.writestr(name, data)


def run(executable, worker):
    """所有受测程序仅从一次性本地目录运行。"""
    with tempfile.TemporaryDirectory(prefix="EasyKi 测试 ") as directory:
        root = Path(directory)
        app = root / "instance"
        for child in (app, root / "other", root / "healthy", root / "crash"):
            child.mkdir()
            shutil.copyfile(executable, child / "easykiconverter.exe")
        shutil.copyfile(worker, root / "worker.exe")
        for name, data in package("3.1.15").items():
            path = root / "portable" / name
            path.parent.mkdir(exist_ok=True, parents=True)
            path.write_bytes(data)
        for name in ("history.json", "config.json", "exports/chip.kicad_sym"):
            path = root / "portable" / name
            path.parent.mkdir(exist_ok=True, parents=True)
            path.write_bytes(b"user")
        next_files = package("3.1.16")
        write_zip(root / "next.zip", next_files)
        write_zip(root / "old.zip", package("3.1.15"))
        write_zip(root / "escape.zip", {**next_files, "../escaped": b"evil"})
        write_zip(root / "alias.zip", {**next_files, "EASYKICONVERTER.exe": b"evil"})
        write_zip(root / "modified.zip", {**next_files, "distribution.json": b"changed"})
        link = zipfile.ZipInfo("symbolic")
        link.create_system = 3
        link.external_attr = (stat.S_IFLNK | 0o777) << 16
        write_zip(root / "link.zip", {**next_files, link: b"../outside"})
        subprocess.run([str(app / "easykiconverter.exe"), "suite"], cwd=root, check=True, timeout=85)
        if (root / "escaped").exists():
            raise AssertionError("解压路径越界")
        if (root / "portable/exports/chip.kicad_sym").read_bytes() != b"user":
            raise AssertionError("用户导出文件丢失")


if __name__ == "__main__":
    run(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
