#!/usr/bin/env python3
"""Build and run selected CTest targets without building unrelated applications."""

import argparse
import json
import os
import re
import subprocess
import sys


def main():
    """Select registered tests and invoke their corresponding CMake targets."""
    parser = argparse.ArgumentParser()  # 命令行参数解析器。
    parser.add_argument("build_dir")
    parser.add_argument("--config", default="RelWithDebInfo")
    parser.add_argument("--parallel", default="4")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--build-only", action="store_true")
    mode.add_argument("--run-only", action="store_true")
    args = parser.parse_args()  # 本次构建和测试参数。

    scope = os.environ.get("CI_TEST_SCOPE", "all")  # 选择的测试标签。
    name = os.environ.get("CI_TEST_NAME", "").strip()  # 可选的精确测试名称。
    if scope not in {"all", "fast", "integration", "export-flow", "slow", "smoke"}:
        parser.error("unsupported test scope")
    if name and not re.fullmatch(r"[A-Za-z0-9_]+", name):
        parser.error("test_name must contain only letters, digits, and underscores")
    # 精确名称优先，其余选择使用 CTest 标签或快速反馈集合。
    if name:
        selection = ["-R", "^" + re.escape(name) + "$"]
    elif scope == "smoke":
        selection = ["-R", "^(test_text_parsers|test_cadstar_parser|test_pcad_parser)$"]
    else:
        selection = [] if scope == "all" else ["-L", "^" + scope + "$"]
    base = ["ctest", "--test-dir", args.build_dir, "-C", args.config]  # CTest 通用参数。
    if args.build_only:
        result = subprocess.run(  # CTest 注册的测试清单。
            base + selection + ["--show-only=json-v1"], check=True, capture_output=True, text=True
        )
        tests = json.loads(result.stdout)["tests"]  # 已选择的测试。
        targets = list(dict.fromkeys(test["name"] for test in tests))  # 对应的 CMake 目标。
        if not targets:
            raise ValueError("No CTest tests match the requested selection")
        if any(not re.fullmatch(r"[A-Za-z0-9_]+", target) for target in targets):
            raise ValueError("Selected CTest name is not a valid CMake target name")
        print("Building test targets: " + ", ".join(targets), flush=True)
        subprocess.run(
            ["cmake", "--build", args.build_dir, "--config", args.config, "--parallel", args.parallel,
             "--target", *targets],
            check=True,
        )
    else:
        subprocess.run(base + selection + ["--output-on-failure", "--no-tests=error"], check=True)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, subprocess.CalledProcessError) as exc:
        print(exc, file=sys.stderr)
        sys.exit(1)
