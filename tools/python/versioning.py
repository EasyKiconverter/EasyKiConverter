"""统一解析、比较和映射项目版本。构建入口只依赖 Python 标准库。"""

from __future__ import annotations

import re
import sys
from dataclasses import dataclass
from datetime import date
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]  # 源码根目录
NUMBER = r"(0|[1-9][0-9]*)"  # 不允许前导零
PATTERN = re.compile(
    rf"[vV]?{NUMBER}\.{NUMBER}"
    rf"(?:\.{NUMBER}(?:-(beta|rc)\.([1-9][0-9]*))?|-rc([1-9][0-9]*))?"
    r"(?:-dev\.([0-9]{8})(?:\.([1-9][0-9]*))?)?"
    r"(?:\+[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*)?"
)
STABLE = ("feature", "maintenance")  # 可进入稳定分发渠道的类型


@dataclass(frozen=True)
class Version:
    """保留展示形式，比较只使用数字键。"""

    display: str  # 完整版本
    major: int  # 主版本
    minor: int  # 功能版本
    patch: int  # 维护序号
    kind: str  # 生命周期阶段
    day: int  # 夜间构建日期
    serial: int  # 候选或当日构建序号

    @property
    def key(self):
        """返回跨语言一致的优先级。"""
        rank = {"dev": 0, "beta": 1, "rc": 2, "feature": 3, "maintenance": 3}
        return (
            self.major,
            self.minor,
            self.patch,
            rank[self.kind],
            self.day,
            self.serial,
        )

    @property
    def base(self):
        return f"{self.major}.{self.minor}"

    @property
    def branch(self):
        # 旧维护分支按完整版本命名。
        if (self.major, self.minor) < (3, 2) and (
            self.kind == "maintenance" or (self.kind == "dev" and self.patch)
        ):
            return f"v{self.base}.{self.patch}"
        return "v" + self.base

    @property
    def tag(self):
        # 两段式正式版与补丁零等价，但不允许重复发布。
        if (
            "+" in self.display
            or self.kind in ("dev", "beta")
            or "-rc." in self.display
            or (
                self.kind == "maintenance"
                and not self.patch
                and (self.major, self.minor) >= (3, 2)
            )
        ):
            return None
        return "v" + self.display

    def next_version(self, target):
        """候选阶段沿用当前系列，正式发布后开启下一功能窗口。"""
        upcoming = (
            self.base if self.kind not in STABLE else f"{self.major}.{self.minor + 1}"
        )
        if target == "feature":
            return parse(upcoming)
        if target == "patch" and self.kind in STABLE:
            return parse(f"{self.base}.{self.patch + 1}")
        if target == "rc":
            return parse(f"{upcoming}-rc{self.serial + 1 if self.kind == 'rc' else 1}")
        raise ValueError("当前阶段不能递增维护版本")

    def nightly(self, day, build=1, sha=""):
        """从当前候选系列或下一功能窗口生成可追溯版本。"""
        if not re.fullmatch("[0-9]{8}", day) or not isinstance(build, int) or build < 1:
            raise ValueError("非法夜间日期或构建序号")
        if sha and not re.fullmatch("[0-9a-f]{7,40}", sha):
            raise ValueError("非法 Git SHA")
        suffix = f"+git.{sha}" if sha else ""
        # 旧版本维护分支沿用完整版本号，避免标成下一功能版本。
        target = (
            self.display.split("+")[0]
            if (self.major, self.minor) < (3, 2) and self.kind == "maintenance"
            else self.next_version("feature").base
        )
        return parse(f"{target}-dev.{day}.{build}{suffix}")

    def mapping(self):
        """预发布只提供便携包，禁止生成与正式版相同的安装标识。"""
        numeric = f"{self.base}.{self.patch}"
        stable = self.kind in STABLE and self.tag is not None
        return {
            "display": self.display,
            "major": self.major,
            "minor": self.minor,
            "patch": self.patch,
            "kind": self.kind,
            "metadata": self.display.partition("+")[2],
            "key": self.key,
            "branch": self.branch,
            "tag": self.tag,
            "cmake": numeric,
            "channel": "stable"
            if self.kind in STABLE
            else "nightly"
            if self.kind == "dev"
            else "preview",
            "windows": numeric + ".0" if stable and self.major else None,
            "macos": numeric if stable else None,
            "linux": self.display if stable else None,
        }


def parse(value):
    """拒绝非法日期、超出平台字段范围的版本和溢出的构建序号。"""
    match = PATTERN.fullmatch(value) if len(value) <= 128 else None
    if not match:
        raise ValueError(f"非法版本 {value!r}")
    major, minor, patch, legacy, old, rc, day, build = match.groups()
    numbers = int(major), int(minor), int(patch or 0)
    serial = int(old or rc or build or 0)
    if (day and (legacy or rc)) or max(numbers) > 65535 or serial > 2147483647:
        raise ValueError("版本字段越界")
    if day:
        date(int(day[:4]), int(day[4:6]), int(day[6:]))
    kind = legacy or (
        "rc" if rc else "dev" if day else "maintenance" if patch else "feature"
    )
    return Version(value.lstrip("vV"), *numbers, kind, int(day or 0), serial)


def current(root=ROOT):
    """读取唯一的项目版本定义。"""
    raw = (root / "VERSION.txt").read_text(encoding="utf-8").rstrip("\n")
    version = parse(raw)
    if version.display != raw:
        raise ValueError("VERSION.txt 不应包含标签前缀")
    return version


if __name__ == "__main__":
    # 供 CMake 配置阶段使用，版本字母表不包含分号。
    version = parse(sys.argv[1]) if len(sys.argv) > 1 else current()
    print(version.display + ";" + version.mapping()["cmake"])
