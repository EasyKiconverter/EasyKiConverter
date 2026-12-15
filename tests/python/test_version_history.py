"""通过隔离的真实 Git 图验证发布区间。"""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from tools.python.release_policy import previous_release, release_range
from tools.python.versioning import parse


class ReleaseHistory(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.git("init", "-q")
        self.git("config", "user.name", "Test")
        self.git("config", "user.email", "test@example.invalid")
        self.git("config", "commit.gpgsign", "false")
        self.git("config", "tag.gpgsign", "false")
        self.commit("initial")

    def git(self, *args):
        # 排除外部工作树环境，测试引用只存在于临时仓库。
        env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
        return subprocess.check_output(
            ["git", *args], cwd=self.root, env=env, text=True
        ).strip()

    def commit(self, message):
        self.git("commit", "--allow-empty", "-qm", message)

    def test_complete_feature_and_incremental_rc(self):
        self.assertIsNone(previous_release(parse("3.2"), self.root))
        self.git("tag", "-a", "v3.1.15", "-m", "legacy")
        for name, expected in [
            ("3.2-rc1", "v3.1.15"),
            ("3.2-rc2", "v3.2-rc1"),
            ("3.2-rc10", "v3.2-rc2"),
            ("3.2-rc12", "v3.2-rc10"),
            ("3.2", "v3.1.15"),
        ]:
            self.commit(name)
            self.git("tag", "v" + name)
            self.assertEqual(previous_release(parse(name), self.root), expected)
        self.git("branch", "v3.2", "refs/tags/v3.1.15")
        self.commit("after")
        span, _ = release_range(parse("3.2"), self.root, "refs/tags/v3.2")
        self.assertEqual(
            self.git("log", "--reverse", "--format=%s", span).splitlines(),
            ["3.2-rc1", "3.2-rc2", "3.2-rc10", "3.2-rc12", "3.2"],
        )
        self.assertEqual(previous_release(parse("3.2.1"), self.root), "v3.2")

    def test_parallel_maintenance(self):
        self.git("tag", "v3.2")
        self.commit("maintenance")
        self.git("tag", "-a", "v3.2.1", "-m", "patch")
        self.assertEqual(previous_release(parse("3.2.2"), self.root), "v3.2.1")
        self.commit("next series")
        for tag in ["v3.3", "v3.2.8", "v3.2-rc99"]:
            self.git("tag", tag)
        self.git("checkout", "-q", "--detach", "refs/tags/v3.2.1")
        self.commit("backport")
        for tag in [
            "v3.2-dev.20261212",
            "v3.2.3-bad",
            "v3.2.01",
            "v3.2.7-beta.1",
            "v3.1.99",
        ]:
            self.git("tag", tag)
        self.assertEqual(previous_release(parse("3.2.10"), self.root), "v3.2.1")
        self.assertEqual(previous_release(parse("3.3"), self.root), "v3.2.1")
        self.assertEqual(previous_release(parse("3.2-rc100"), self.root), "v3.1.99")

    def test_no_suitable_history(self):
        for tag in ["v3.2-rc1", "v3.2-dev.20261212", "junk", "v4.0"]:
            self.git("tag", tag)
        self.assertEqual(release_range(parse("3.2"), self.root), ("HEAD", None))
