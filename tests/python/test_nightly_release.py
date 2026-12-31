"""夜间发布事务只使用隔离目录和内存 GitHub。"""

import hashlib
import tempfile
import unittest
from pathlib import Path

from tools.python import nightly_release as nr


class NightlyTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()  # 独立下载目录。
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)  # 六个平台制品的根目录。
        self.build = nr.Build("v3.1.15", "a" * 40, "3.1.15-dev.20261213.101+git.aaaaaaaaaaaa", 100, 1)  # 首次构建。
        self.make_assets(self.build, self.root)

    def make_assets(self, build, root):
        """为指定构建模拟打包器生成的文件和校验和。"""
        for name in build.packages():  # 平台包文件名。
            data = name.encode() * 20000  # 足够发现空包或明显截断的样本。
            (root / name).write_bytes(data)
            (root / (name + ".sha256sum")).write_text(hashlib.sha256(data).hexdigest() + " *" + name)

    def test_workflow_revision(self):
        workflows = Path(__file__).resolve().parents[2] / ".github/workflows"  # 工作流目录。
        entry = (workflows / "nightly-release.yml").read_text("utf8")  # 入口与工具取自同一次运行。
        self.assertIn("uses: ./.github/workflows/nightly-packages.yml", entry)
        self.assertIn("tooling_sha: ${{ github.sha }}", entry)
        matrix = (workflows / "nightly-packages.yml").read_text("utf8")  # 检查预检及工具检出。
        self.assertGreaterEqual(matrix.count("ref: ${{ inputs.tooling_sha }}"), 3)
        plan = matrix.split("\n  plan:")[1].split("\n  package-linux:")[0]  # 构建前的检查作业。
        self.assertIn("contents: write", plan)
        self.assertIn("nightly_release.py plan", plan)

    def test_detached_draft(self):
        from unittest.mock import patch
        api = nr.GitHub()  # 使用真实分页筛选逻辑，隔离网络。
        draft = dict(draft=True, name=nr.TITLE, tag_name="untagged-123")  # 关联丢失的草稿。
        with patch.object(api, "api", return_value=[draft]):
            with self.assertRaisesRegex(ValueError, "草稿"):
                api.release()

    def test_draft_updates_preserve_tag(self):
        api = FakeGitHub(self.build.sha)  # 模拟更新草稿省略标签后服务端改名。
        api.failure = "replace-tag"
        files = nr.prepare(self.build, self.root)  # 首次发布的完整清单。
        nr.publish(api, self.build, self.root, files)
        self.assertFalse(api.item["draft"])
        self.assertEqual(api.item["tag_name"], "nightly")
        self.assertEqual(len(api.item["assets"]), 8)

    def test_interrupted_creation(self):
        api = FakeGitHub(self.build.sha)  # 标签创建后、草稿写入前中断。
        api.failure = "create-draft"
        with self.assertRaises(RuntimeError):
            nr.publish(api, self.build, self.root, nr.prepare(self.build, self.root))
        self.assertEqual(api.tag(), self.build.sha)
        self.assertIsNone(api.release())
        with self.assertRaisesRegex(ValueError, "孤立标签"):
            nr.eligible(api, self.build, False)

    def test_manifest(self):
        files = nr.prepare(self.build, self.root)  # 已验证的文件摘要。
        self.assertEqual(len(files), 8)
        self.assertEqual(len(self.build.packages()), 6)
        for name in self.build.packages():  # 检查每个架构缺失或内容损坏。
            path = self.root / name  # 本轮待破坏的包。
            data = path.read_bytes()  # 恢复所需的原内容。
            path.unlink()
            with self.assertRaises(ValueError):
                nr.prepare(self.build, self.root)
            path.write_bytes(data + b"x")
            with self.assertRaises(ValueError):
                nr.prepare(self.build, self.root)
            path.write_bytes(data)

    def test_roll_and_recover(self):
        for failure in ("upload", "switch", "delete", "digest", "advance", "latest", "body"):  # 分阶段注入可恢复错误。
            with self.subTest(failure=failure), tempfile.TemporaryDirectory() as directory:
                api = FakeGitHub(self.build.sha)  # 上一次成功发布。
                files = nr.prepare(self.build, self.root)  # 第一批远程资产。
                nr.publish(api, self.build, self.root, files)
                self.assertFalse(nr.eligible(api, self.build, False))
                old = api.item["body"].split(nr.MARK)[0]  # 用户当前看到的页面。
                build = nr.Build("v3.1.15", "b" * 40, "3.1.15-dev.20261214.201+git.bbbbbbbbbbbb", 101, 1)  # 次日版本。
                root = Path(directory)  # 新运行的制品目录。
                self.make_assets(build, root)
                new = nr.prepare(build, root)  # 第二批远程资产。
                api.head = build.sha
                api.failure = failure
                with self.assertRaises((ValueError, RuntimeError)):
                    nr.publish(api, build, root, new)
                if failure in ("latest", "body"):
                    with self.assertRaises(ValueError):
                        nr.publish(api, build, root, new)
                    self.assertEqual(len(api.item["assets"]), 16)
                elif failure != "delete":
                    self.assertTrue(api.item["body"].startswith(old))
                    self.assertTrue(set(files) <= {a["name"] for a in api.item["assets"]})
                if failure == "upload":
                    body = api.item["body"]  # 保留事务记录但破坏当前下载表。
                    api.item["body"] = nr.MARK + body.split(nr.MARK)[1]
                    with self.assertRaises(ValueError):
                        nr.publish(api, build, root, new)
                    self.assertEqual(len(api.item["assets"]), 9)
                    api.item["body"] = body
                api.failure = None
                api.head = build.sha
                nr.publish(api, build, root, new)
                self.assertEqual(api.tag(), build.sha)
                self.assertEqual({a["name"] for a in api.item["assets"]}, set(new))
                self.assertIn("/compare/" + self.build.sha, api.item["body"])
                self.assertFalse(api.item["draft"])
                self.assertTrue(api.item["prerelease"])
                self.assertEqual(api.item["make_latest"], "false")
                self.assertEqual(api.item["name"], nr.TITLE)
                api.head = self.build.sha
                with self.assertRaises(ValueError):
                    nr.eligible(api, self.build, True)

    def test_ownership_and_rebuild(self):
        api = FakeGitHub(self.build.sha)  # 模拟未知标签和正常重建。
        api.ref = self.build.sha
        with self.assertRaises(ValueError):
            nr.eligible(api, self.build, True)
        api.ref = None
        nr.publish(api, self.build, self.root, nr.prepare(self.build, self.root))
        build = nr.Build("v3.1.15", self.build.sha, "3.1.15-dev.20261213.201+git.aaaaaaaaaaaa", 101, 1)  # 同一提交新运行。
        self.assertFalse(nr.eligible(api, build, False))
        self.assertTrue(nr.eligible(api, build, True))
        for field, value in (("immutable", True), ("author", {"login": "other"}), ("prerelease", False)):
            saved = api.item[field]  # 恢复前一项设置。
            api.item[field] = value
            with self.assertRaises(ValueError):
                nr.eligible(api, build, True)
            api.item[field] = saved

    def test_abandoned_draft(self):
        api = FakeGitHub(self.build.sha)  # 模拟首次上传时网络中断。
        api.failure = "upload"
        with self.assertRaises(RuntimeError):
            nr.publish(api, self.build, self.root, nr.prepare(self.build, self.root))
        self.assertTrue(api.item["draft"])
        self.assertTrue(nr.eligible(api, self.build, False))
        api.failure = None
        api.head = "b" * 40
        next_build = nr.Build("v3.1.15", api.head, "3.1.15-dev.20261214.201+git.bbbbbbbbbbbb", 101, 1)  # 最新构建。
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)  # 独立的第二批制品。
            self.make_assets(next_build, root)
            nr.publish(api, next_build, root, nr.prepare(next_build, root))
        self.assertFalse(api.item["draft"])
        self.assertEqual(api.tag(), api.head)
        self.assertEqual(len(api.item["assets"]), 8)

    def test_rebuild_and_skip(self):
        api = FakeGitHub(self.build.sha)  # 重建必须显式开启。
        nr.publish(api, self.build, self.root, nr.prepare(self.build, self.root))
        rebuild = nr.Build("v3.1.15", api.head, "3.1.15-dev.20261214.201+git.aaaaaaaaaaaa", 101, 1)  # 次日同一提交。
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)  # 重建输出。
            self.make_assets(rebuild, root)
            files = nr.prepare(rebuild, root)  # 已核验资产摘要。
            nr.publish(api, rebuild, root, files)
            self.assertEqual(api.sequence, 8)
            nr.publish(api, rebuild, root, files, force=True)
            nr.publish(api, rebuild, root, files, force=True)
        self.assertEqual(api.sequence, 16)
        self.assertEqual({a["name"] for a in api.item["assets"]}, set(files))

    def test_tag_before_draft_and_repair(self):
        api = FakeGitHub(self.build.sha)  # 首次写标签时中断。
        files = nr.prepare(self.build, self.root)  # 完整制品。
        api.failure = "create-tag"
        with self.assertRaises(RuntimeError):
            nr.publish(api, self.build, self.root, files)
        self.assertIsNone(api.item)  # 标签未写入时草稿不会先行创建。
        self.assertIsNone(api.ref)
        api.failure = None
        nr.publish(api, self.build, self.root, files)
        api.item["assets"].pop()
        with self.assertRaises(ValueError):
            nr.eligible(api, self.build, False)
        rebuild = nr.Build("v3.1.15", api.head, "3.1.15-dev.20261214.201+git.aaaaaaaaaaaa", 101, 1)  # 重新生成损坏的批次。
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)  # 新一批资产。
            self.make_assets(rebuild, root)
            nr.publish(api, rebuild, root, nr.prepare(rebuild, root), force=True)
        self.assertEqual(len(api.item["assets"]), 8)
        self.assertFalse(nr.eligible(api, rebuild, False))

    def test_bad_source(self):
        with self.assertRaises(ValueError):
            nr.Build("v3.1.15", "b" * 40, self.build.version, 100, 1)
        with self.assertRaises(ValueError):
            nr.Build("refs/tags/nightly", self.build.sha, self.build.version, 100, 1)

    def test_retry_after_rate_limit(self):
        from unittest.mock import patch
        from subprocess import CompletedProcess
        with patch.object(nr.time, "sleep"), patch.object(nr.subprocess, "run") as call:
            call.side_effect = [CompletedProcess([], 1, "", "429"), CompletedProcess([], 0, "[]", "")]
            self.assertIsNone(nr.GitHub().tag())
            self.assertEqual(call.call_count, 2)


class FakeGitHub:
    """记录轻量标签、页面和资产，模拟响应丢失及提交变化。"""

    def __init__(self, head):
        self.head = head  # 维护分支。
        self.ref = None  # 夜间标签。
        self.item = None  # 唯一页面。
        self.failure = None  # 故障阶段。
        self.sequence = 0  # 唯一资产 ID。

    def release(self):
        return self.item

    def tag(self):
        return self.ref

    def move(self, old, new):
        if self.ref != old:
            raise ValueError("标签已变更")
        if self.failure == "create-tag":
            raise RuntimeError("标签写入中断")
        self.ref = new

    def api(self, path, data=None, method="GET", file=None):
        """仅响应发布逻辑明确使用的仓库接口。"""
        if path.startswith("git/ref/heads/"):
            return {"object": {"sha": self.head}}
        if path.startswith("actions/runs/"):
            return {"run_started_at": "2026-12-13T01:02:03Z"}
        if path == "releases/latest":
            return {"id": 1 if self.failure == "latest" and self.ref == self.head else 2}
        if path == "releases/tags/nightly" and self.failure == "body" and self.ref == self.head:
            return dict(self.item, body=nr.MARK + self.item["body"].split(nr.MARK)[1])
        if path == "releases":
            if self.failure == "create-draft":
                raise RuntimeError("草稿写入中断")
            self.item = dict(data, assets=[], author={"login": nr.BOT}, immutable=False, id=1)
        elif path.startswith("releases/assets/") and method == "DELETE":
            if self.failure == "delete":
                raise RuntimeError("回收中断")
            self.item["assets"] = [a for a in self.item["assets"] if str(a["id"]) != path.split("/")[-1]]
        elif path == "releases/1/assets":
            self.sequence += 1
            digest = "sha256:" + hashlib.sha256(file.read_bytes()).hexdigest()  # 模拟服务端复算。
            asset = dict(id=self.sequence, name=file.name, digest=digest, uploader={"login": nr.BOT})  # 上传回执。
            self.item["assets"].append(asset)
            if self.failure == "digest":
                asset["digest"] = None
            if self.failure == "advance":
                self.head = "c" * 40
            if self.failure == "upload":
                raise RuntimeError("上传响应丢失")
            return asset
        elif path == "releases/1" and method == "PATCH":
            if self.failure == "switch" and self.ref == self.head:
                raise RuntimeError("标签已更新，页面写入失败")
            if self.failure == "replace-tag" and self.item["draft"] and "tag_name" not in data:
                self.item["tag_name"] = "untagged-test"
            self.item.update(data)
        elif path not in ("releases/1", "releases/tags/nightly"):
            raise AssertionError(path)
        return self.item
