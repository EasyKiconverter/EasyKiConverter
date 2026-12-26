"""静态校验 Inno Setup 旧版实例检测规则，并在临时目录运行真实 Win32 子进程和便携包文件切换，不请求管理员权限。"""

import hashlib
import json
import shutil
import stat
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path


def check_installer_process_guard(repo_root):
    """解析 resources/windows_setup.iss，断言互斥体与进程名两层检测及中止路径的关键行存在。"""
    text = (Path(repo_root) / "resources" / "windows_setup.iss").read_text(encoding="utf-8")
    requirements = {
        "主程序进程名前缀常量": '#define AppProcessPrefix "easykiconverter"',
        "主程序进程名后缀常量": '#define AppProcessSuffix ".exe"',
        "更新助手名常量": '#define UpdateWorkerName "easyki-update-worker"',
        "更新助手副本名常量": '#define UpdateWorkerCopyPrefix "worker-"',
        "安装器自身命名标记常量": '#define SetupExeMarker "_setup"',
        "前缀常量被检测代码引用": "AppProcessPrefix = '{#AppProcessPrefix}'",
        "后缀常量被检测代码引用": "AppProcessSuffix = '{#AppProcessSuffix}'",
        "助手名常量被检测代码引用": "UpdateWorkerName = '{#UpdateWorkerName}'",
        "助手副本常量被检测代码引用": "UpdateWorkerCopyPrefix = '{#UpdateWorkerCopyPrefix}'",
        "安装器标记常量被检测代码引用": "SetupExeMarker = '{#SetupExeMarker}'",
        "进程快照入口": "CreateToolhelp32Snapshot@kernel32.dll",
        "进程快照首项枚举": "Process32FirstW@kernel32.dll",
        "进程快照后续枚举": "Process32NextW@kernel32.dll",
        "自身进程识别": "GetCurrentProcessId@kernel32.dll",
        "进程名按字符读取": "ExeName := ExeName + Entry.szExeFile[Index]",
        "传递已转换的进程名": "IsAppInstanceProcessName(ExeName)",
        "自身进程不计入实例": "Entry.th32ProcessID <> SetupProcessId()",
        "更新助手排除规则": "Pos(UpdateWorkerName, Lower) <> 1",
        "更新助手副本排除规则": "Pos(UpdateWorkerCopyPrefix, Lower) <> 1",
        "安装器命名排除规则": "Pos(SetupExeMarker, Lower) = 0",
        "互斥体检测层保留": r"CheckForMutexes('Global\EasyKiConverter.Running.' + Key)",
        "进程名检测层调用": "else if not Authorized and AnyAppInstanceProcessRunning() then",
        "静默安装直接中止": "WizardSilent()",
        "静默安装中止提示": "请退出后重新运行安装程序",
        "交互提示使用重试取消": "MB_RETRYCANCEL",
        "用户拒绝按取消处理": "IDRETRY",
        "拒绝路径中止提示": "Result := '安装已取消",
        "拒绝路径释放安装锁": "ReleaseInstallLock();",
        "关闭应用程序策略保持": "CloseApplications=no",
    }
    missing = [label for label, fragment in requirements.items() if fragment not in text]
    if missing:
        raise AssertionError("windows_setup.iss 缺少旧版实例检测要素：" + "、".join(missing))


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
        if (root / "portable/keep.txt").read_bytes() != b"user-backup":
            raise AssertionError("回滚或后续升级丢失用户添加的备份文件")
        for suffix in ("13-14", "15-16"):
            history = root / f"portable.easyki-{suffix}.old"
            for name, expected in package("3.1.15").items():
                if (history / name).read_bytes() != expected:
                    raise AssertionError("未关联事务的历史备份被修改")
        if (root / "escaped").exists():
            raise AssertionError("解压路径越界")
        if (root / "portable/exports/chip.kicad_sym").read_bytes() != b"user":
            raise AssertionError("用户导出文件丢失")


if __name__ == "__main__":
    check_installer_process_guard(Path(__file__).resolve().parents[2])  # 静态校验安装脚本，跨平台可运行
    if len(sys.argv) == 3:
        run(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
    elif len(sys.argv) != 1:
        raise SystemExit("用法: test_windows_lifecycle.py [测试主程序 更新助手]")
