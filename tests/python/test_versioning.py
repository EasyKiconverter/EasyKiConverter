"""使用与 Qt 相同的版本优先级向量。"""

import hashlib
import json
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path
from unittest import mock
from xml.etree import ElementTree

from tools.python import manage_version as manager
from tools.python import release_policy as policy
from tools.python.classify_ci_changes import classify_paths
from tools.python.versioning import parse


class Versions(unittest.TestCase):
    def test_root_does_not_shadow_cpp_version_header(self):
        # 模拟大小写不敏感的头文件查找，覆盖 Windows 和 macOS 默认文件系统。
        names = {
            entry.name.casefold() for entry in manager.ROOT.iterdir() if entry.is_file()
        }
        self.assertNotIn("version", names)
        self.assertTrue((manager.ROOT / "VERSION.txt").is_file())

    def test_vectors(self):
        # 两端解析同一个文件。
        data = json.loads(
            (Path(__file__).parents[1] / "version-vectors.json").read_text()
        )
        keys = [parse(v).key for v in data["ordered"]]
        self.assertEqual(keys, sorted(set(keys)))
        self.assertEqual({parse(v).key for v in data["equal"]}, {parse("3.2").key})
        for value in data["invalid"]:
            with self.subTest(value=value), self.assertRaises(ValueError):
                parse(value)


class VersionTools(unittest.TestCase):
    """所有写操作都在隔离副本中运行。"""

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        for name in [
            "VERSION.txt",
            "CMakeLists.txt",
            "resources/windows_meta.rc.in",
            "src/core/Version.h.in",
            "deploy/nfpm.yaml",
            "Doxyfile",
            "mkdocs.yml",
            "vcpkg.json",
            manager.APPX,
            manager.META,
            "tools/python/manage_version.py",
            "tools/python/release_policy.py",
            "tools/python/versioning.py",
        ]:
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(manager.ROOT / name, path)
        # 复用仓库图片，测试在独立副本内删除或扩充截图。
        for image in (manager.ROOT / "resources/imgs").glob("screenshot*.png"):
            dest = self.root / image.relative_to(manager.ROOT)
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(image, dest)
        shutil.copytree(
            manager.ROOT / "deploy/archlinux", self.root / "deploy/archlinux"
        )

    def invoke(self, *args):
        return json.loads(
            subprocess.check_output(
                [sys.executable, "tools/python/manage_version.py", *args, "--json"],
                cwd=self.root,
            )
        )

    def _reset_lifecycle(self):
        # 不依赖开发分支当前处于哪一阶段。
        (self.root / "VERSION.txt").write_text("3.1.15\n")
        path = self.root / manager.META
        # 仅替换临时副本的发布列表，仓库将来裁剪旧记录也能重放测试。
        xml = path.read_text(encoding="utf-8")
        header, releases = xml.split("<releases>", 1)
        footer = releases.split("</releases>", 1)[1]
        baseline = '<releases>\n    <release version="3.1.15" date="2026-11-25"/>\n  </releases>'
        path.write_bytes((header + baseline + footer).encode())
        # 同步临时副本中的截图链接与派生文件，生产环境仍禁止改写历史。
        manager.apply(manager.plan(self.root, parse("3.1.15")))

    def test_simulated_lifecycle(self):
        path = self.root / manager.META
        self._reset_lifecycle()
        for value in [
            "3.1.15",
            "3.2-dev.20261212",
            "3.2-rc1",
            "3.2-rc10",
            "3.2",
            "3.2.1",
            "3.2.10",
            "3.3",
            "4.0",
        ]:
            with self.subTest(value=value):
                before = manager.current(self.root)
                dry = self.invoke(value, "--dry-run")
                self.assertEqual(manager.current(self.root), before)
                self.assertEqual(self.invoke(value), dry)
                result = self.invoke("--check")
                self.assertEqual(result["display"], value)
                self.assertEqual(result["changes"], [])
                numeric = value.split("-")[0]
                if numeric.count(".") == 1:
                    numeric += ".0"
                self.assertEqual(result["cmake"], numeric)
                self.assertEqual(
                    subprocess.check_output(
                        [sys.executable, "tools/python/versioning.py"],
                        cwd=self.root,
                        text=True,
                    ).strip(),
                    value + ";" + numeric,
                )
                preview = "-" in value
                self.assertEqual(result["windows"], None if preview else numeric + ".0")
                self.assertEqual(result["linux"], None if preview else value)
                self.assertEqual(result["macos"], None if preview else numeric)
                if not preview:
                    self.assertEqual(
                        ElementTree.parse(path).find("releases/release").get("version"),
                        value,
                    )

    def test_bad_arguments_and_template_drift(self):
        for options in [
            ("--show", ""),
            ("--nightly", "20261212.2"),
            ("--nightly", "20261212", "--build", "0"),
            ("3.2.0",),
        ]:
            result = subprocess.run(
                [sys.executable, "tools/python/manage_version.py", *options, "--json"],
                cwd=self.root,
                capture_output=True,
                check=False,
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("error", json.loads(result.stderr))
        (self.root / "src/core/Version.h.in").write_text("old-version")
        with self.assertRaisesRegex(ValueError, "Version.h.in"):
            manager.plan(self.root, parse("3.2"))

    def test_next(self):
        self.assertEqual(parse("3.1.15").next_version("feature").display, "3.2")
        self.assertEqual(parse("3.2").next_version("patch").display, "3.2.1")
        self.assertEqual(parse("3.3-rc9").next_version("rc").display, "3.3-rc10")
        self.assertEqual(
            parse("3.2.1").nightly("20261212", 2, "abc1234").display,
            "3.3-dev.20261212.2+git.abc1234",
        )
        self.assertEqual(self.invoke("--compare", "v3.2", "3.2.0")["comparison"], 0)
        with self.assertRaises(ValueError):
            parse("3.2-rc1").next_version("patch")

    def test_original_line_endings(self):
        paths = [
            self.root / name
            for name in (
                "VERSION.txt",
                "vcpkg.json",
                "mkdocs.yml",
                "Doxyfile",
                manager.APPX,
                manager.META,
            )
        ]
        for style in ("lf", "crlf", "mixed"):
            with self.subTest(style=style):
                for index, path in enumerate(paths):
                    newline = (
                        b"\r\n"
                        if style == "crlf" or (style == "mixed" and index % 2)
                        else b"\n"
                    )
                    path.write_bytes(
                        (manager.ROOT / path.relative_to(self.root))
                        .read_bytes()
                        .replace(b"\r\n", b"\n")
                        .replace(b"\n", newline)
                    )
                    path.chmod(0o640)

                def snapshot():
                    return {
                        p: (p.read_bytes(), p.stat().st_mode, p.stat().st_mtime_ns)
                        for p in self.root.rglob("*")
                        if p.is_file()
                    }

                original = snapshot()
                self.assertEqual(self.invoke("--check")["changes"], [])
                self.invoke("9.9", "--dry-run")
                self.assertEqual(original, snapshot())
                self.invoke("9.9")
                for path in paths:
                    data = path.read_bytes()
                    self.assertNotEqual(data, original[path][0])
                    self.assertFalse(data.startswith(b"\xef\xbb\xbf"))
                    self.assertEqual(path.stat().st_mode, original[path][1])
                    self.assertEqual(b"\r\n" in data, b"\r\n" in original[path][0])
                    if b"\r\n" in data:
                        self.assertNotIn(b"\n", data.replace(b"\r\n", b""))
                updated = snapshot()
                self.assertEqual(self.invoke("9.9")["changes"], [])
                self.assertEqual(snapshot(), updated)
                paths[1].write_bytes(paths[1].read_bytes().replace(b'"9.9"', b'"9.8"'))
                with self.assertRaises(subprocess.CalledProcessError):
                    self.invoke("--check")

    def test_mixed_lines_preserve_unrelated_bytes(self):
        path = self.root / "mkdocs.yml"
        data = path.read_bytes().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n", 3)
        path.write_bytes(data)
        target = manager.plan(self.root, parse("9.9"))
        self.assertEqual(
            target[path],
            data.replace(
                b"  version: " + manager.current(self.root).display.encode(),
                b"  version: 9.9",
            ),
        )

    def test_rollback(self):
        (self.root / "VERSION.txt").write_bytes(b"3.1.15\r\n")
        entries = set(self.root.rglob("*"))
        changes = manager.plan(self.root, parse("9.8-dev.20261212"))
        original = {path: path.read_bytes() for path in changes}
        replace_file = os.replace

        def fail_second(src, dst):
            if dst.name == "vcpkg.json":
                raise OSError("写入失败")
            replace_file(src, dst)

        with (
            mock.patch.object(os, "replace", side_effect=fail_second),
            self.assertRaises(OSError),
        ):
            manager.apply(changes)
        self.assertEqual(original, {path: path.read_bytes() for path in changes})
        self.assertEqual(entries, set(self.root.rglob("*")))

    def test_lifecycle_reset_after_future_releases(self):
        self._reset_lifecycle()
        manager.apply(manager.plan(self.root, parse("3.2")))
        for version in ("3.2.1", "3.3", "4.0"):
            with self.subTest(version=version):
                manager.apply(manager.plan(self.root, parse(version)))
                with self.assertRaisesRegex(ValueError, "历史 AppStream"):
                    manager.plan(self.root, parse("3.2"))
                self._reset_lifecycle()
                manager.apply(manager.plan(self.root, parse("3.2")))
                self.assertEqual(manager.current(self.root).display, "3.2")

    def test_stable_screenshot_lifecycle(self):
        self._reset_lifecycle()
        path = self.root / manager.META
        xml = path.read_text(encoding="utf-8")
        old = ElementTree.fromstring(xml).findtext("screenshots/screenshot/image")
        other = old.replace("EasyKiconverter/", "third-party/")
        extra = "resources/imgs/extra.png"
        shutil.copyfile(self.root / "resources/imgs/screenshot1.png", self.root / extra)
        added = old.rsplit("/resources/", 1)[0] + "/" + extra
        xml = xml.replace(
            "</screenshots>",
            f"<screenshot><image>{other}</image><image>{added}</image></screenshot></screenshots>",
        )
        xml = xml.replace("<releases>", f"<url>{old}</url>\n  <releases>")
        path.write_bytes(xml.encode())
        history = xml.split("<releases>")[1]
        for version in ("3.2", "3.2.1", "3.3-rc1", "3.3-dev.20261212"):
            before = path.read_bytes()
            manager.apply(manager.plan(self.root, parse(version)))
            actual = path.read_text(encoding="utf-8")
            stable = "3.2.1" if "-" in version else version
            if "-" in version:
                self.assertEqual(path.read_bytes(), before)
            self.assertIn(history, actual)
            self.assertIn(f"<url>{old}</url>", actual)
            links = [
                e.text
                for e in ElementTree.fromstring(actual).findall(
                    "screenshots/screenshot/image"
                )
            ]
            self.assertIn(other, links)
            self.assertTrue(any(link.endswith(extra) for link in links))
            self.assertTrue(
                all(f"/v{stable}/" in link for link in links if link != other)
            )
            self.assertFalse(manager.plan(self.root, parse(version)))

    def test_invalid_screenshot(self):
        path = self.root / manager.META
        original = path.read_bytes()
        # 即使开发分支处于候选阶段，也按上一稳定版校验。
        version = parse(
            ElementTree.fromstring(original).find("releases/release").get("version")
        )
        path.write_bytes(
            original.replace(
                b"/v" + version.display.encode() + b"/resources/",
                b"/v0.1/resources/",
                1,
            )
        )
        with self.assertRaises(subprocess.CalledProcessError):
            self.invoke("--check")
        with self.assertRaises(ValueError):
            manager.plan(self.root, parse("3.3-rc1"))
        self.assertEqual(manager.plan(self.root, version)[path], original)
        (self.root / "resources/imgs/screenshot1.png").unlink()
        with self.assertRaisesRegex(ValueError, "截图"):
            manager.plan(self.root, version)

    def test_distribution(self):
        # 构造离线归档，不创建标签或访问外部仓库。
        target = parse("9.8.1")
        manager.apply(manager.plan(self.root, target))
        sha = "a" * 40
        archive = self.root / "source.tar.gz"
        with tarfile.open(
            archive, "w:gz", format=tarfile.PAX_FORMAT, pax_headers={"comment": sha}
        ) as tar:
            for name in [
                "VERSION.txt",
                manager.META,
                *(
                    p.relative_to(self.root).as_posix()
                    for p in (self.root / "resources/imgs").glob("*.png")
                ),
            ]:
                tar.add(
                    self.root / name, arcname=f"EasyKiConverter-{target.display}/{name}"
                )
        with mock.patch.object(subprocess, "check_output", return_value=sha):
            files = manager.distribution(self.root, target, archive, sha, 2)
            for name in ("PKGBUILD", ".SRCINFO"):
                self.assertIn(
                    hashlib.sha256(archive.read_bytes()).hexdigest(), files[name]
                )
                self.assertNotIn("SKIP", files[name])
                self.assertIn("v9.8.1.tar.gz", files[name])
            self.assertIn("pkgrel=2", files["PKGBUILD"])
            self.assertEqual(json.loads(files["flathub-source.json"])["commit"], sha)
            self.assertIn("/v9.8.1/resources/imgs/", files[Path(manager.META).name])
            screenshot = self.root / "resources/imgs/screenshot1.png"
            with screenshot.open("ab") as stream:
                stream.write(b"changed")
            with self.assertRaisesRegex(ValueError, "归档截图"):
                manager.distribution(self.root, target, archive, sha, 2)
            for value in ["9.8-rc1", "9.8-dev.20261212"]:
                with self.assertRaises(ValueError):
                    manager.distribution(self.root, parse(value), archive, sha, 1)
            with self.assertRaises(ValueError):
                manager.distribution(self.root, target, archive, "b" * 40, 1)


class Publication(unittest.TestCase):
    def test_branch_and_tag(self):
        sha = "d" * 40
        for tag, branch in [
            ("v3.1.15", "v3.1.15"),
            ("v3.2", "v3.2"),
            ("v3.2.1", "v3.2"),
            ("v3.2.10", "v3.2"),
            ("v3.3-rc1", "v3.3"),
            ("v3.3-rc10", "v3.3"),
        ]:
            version = parse(tag)
            self.assertEqual(version.tag, tag)
            self.assertEqual(version.branch, branch)
            args = [
                tag,
                "refs/tags/" + tag,
                sha,
                sha,
                sha,
                ["origin/" + branch],
                version,
            ]
            self.assertEqual(policy.validate_target(*args), version)
            for index, value in [
                (1, "refs/heads/" + tag),
                (2, "c" * 40),
                (3, "f" * 40),
                (4, "b" * 40),
                (5, ["origin/feat/" + branch]),
                (6, parse("9.7")),
            ]:
                wrong = args.copy()
                wrong[index] = value
                with self.assertRaises(ValueError):
                    policy.validate_target(*wrong)
        for invalid in [
            "3.2",
            "v3.2.0",
            "v3.3-dev.20261212",
            "v3.2+foo",
            "v3.2-rc0",
            "v3.2.0-beta.1",
        ]:
            with self.assertRaises(ValueError):
                policy.release_version(invalid)

    def test_latest(self):
        published = [{"tag_name": "v3.3", "draft": False, "prerelease": False}]
        self.assertFalse(policy.publication(parse("3.2.10"), published))
        self.assertFalse(policy.publication(parse("4.0-rc10"), published))
        self.assertTrue(policy.publication(parse("3.3.1"), published))
        with self.assertRaises(ValueError):
            policy.publication(parse("3.3"), published)
        self.assertTrue(
            policy.publication(parse("3.3"), [dict(published[0], draft=True)])
        )

    def test_nightly(self):
        env = {
            "GITHUB_REF_TYPE": "branch",
            "GITHUB_SHA": "a" * 40,
            "GITHUB_RUN_NUMBER": "20",
            "GITHUB_RUN_ATTEMPT": "1",
        }
        first = policy.nightly(env, parse("3.1.15"), env["GITHUB_SHA"])
        second = policy.nightly(
            dict(env, GITHUB_RUN_ATTEMPT="2"), parse("3.1.15"), env["GITHUB_SHA"]
        )
        self.assertLess(first.key, second.key)
        self.assertTrue(first.display.startswith("3.1.15-dev."))
        self.assertLess(first.key, parse("3.1.15").key)
        self.assertEqual(first.branch, "v3.1.15")
        self.assertEqual(parse("3.1.0").branch, "v3.1.0")
        self.assertIsNone(first.tag)
        self.assertTrue(first.display.endswith("+git." + "a" * 12))
        with self.assertRaises(ValueError):
            policy.nightly(
                dict(env, GITHUB_REF_TYPE="tag"), parse("3.1.15"), env["GITHUB_SHA"]
            )

    def test_nightly_explicit_target(self):
        env = {
            "GITHUB_REF_TYPE": "branch",
            "GITHUB_SHA": "a" * 40,
            "NIGHTLY_TARGET_SHA": "b" * 40,
            "NIGHTLY_SOURCE_REF": "refs/heads/v3.1.15",
            "GITHUB_RUN_NUMBER": "20",
            "GITHUB_RUN_ATTEMPT": "1",
        }
        result = policy.nightly(env, parse("3.1.15"), "b" * 40)
        self.assertTrue(result.display.endswith("+git." + "b" * 12))
        with self.assertRaises(ValueError):
            policy.nightly(env, parse("3.1.15"), "a" * 40)
        with self.assertRaisesRegex(ValueError, "夜间源码分支"):
            policy.nightly(env, parse("3.2"), "b" * 40)

    def test_nightly_package_requires_matching_source_and_version(self):
        head = "a" * 40
        project = parse("3.1.15")
        nightly = project.nightly("20261212", 101, head[:12])
        env = {"NIGHTLY_VERSION": nightly.display, "RELEASE_TAG": ""}
        with (
            mock.patch.object(policy, "current", return_value=project),
            mock.patch.object(policy, "command", return_value=head),
            mock.patch.object(policy, "outputs") as emit,
        ):
            with mock.patch.dict(os.environ, env):
                policy.main("build")
            self.assertEqual(emit.call_args.kwargs["VERSION"], nightly.display)
            self.assertEqual(emit.call_args.kwargs["GIT_HASH"], head[:12])
            self.assertEqual(emit.call_args.kwargs["WINDOWS"], "")
            for invalid in (
                {"NIGHTLY_VERSION": "3.1.15-dev.20261212.101+git." + "b" * 12},
                {"NIGHTLY_VERSION": "3.1.14-dev.20261212.101+git." + head[:12]},
                {"RELEASE_TAG": "v3.1.15"},
            ):
                with (
                    self.subTest(invalid=invalid),
                    mock.patch.dict(os.environ, env | invalid),
                    self.assertRaisesRegex(ValueError, "夜间构建目标不一致"),
                ):
                    policy.main("build")

    def test_approval_binding(self):
        pairs = [("asset", "sha256:" + "e" * 64), ("SHA256SUMS", "sha256:" + "a" * 64)]
        key = policy.asset_fingerprint(pairs)
        self.assertEqual(key, policy.asset_fingerprint(reversed(pairs)))
        self.assertNotEqual(key, policy.asset_fingerprint(pairs[:1]))
        with self.assertRaises(ValueError):
            policy.asset_fingerprint([("asset", None)])

    def test_scope(self):
        self.assertTrue(classify_paths(["VERSION.txt"])["run_full"])
        self.assertFalse(classify_paths(["docs/developer/VERSIONING.md"])["run_full"])

    def test_policy_documents(self):
        # 逐格核对双语平台表，拒绝过期规则。
        developer = manager.ROOT / "docs/developer"
        ai = developer / "ai-development"
        rules = json.loads(
            (ai / "verification-policy.json").read_text(encoding="utf-8")
        )
        self.assertIn("versioning", rules["classification_profiles"]["full"])
        self.assertIn("version_vectors", rules["minimum_policy"]["versioning"])
        for filename in ["VERSIONING.md", "VERSIONING_en.md"]:
            guide = (developer / filename).read_text(encoding="utf-8")
            rows = [line for line in guide.splitlines() if line.startswith("| 3.")]
            self.assertEqual(len(rows), 5)
            for row in rows:
                fields = [cell.strip() for cell in row.strip("|").split("|")]
                mapping = parse(fields[0]).mapping()
                self.assertEqual(
                    fields,
                    [
                        mapping[k] or "—"
                        for k in [
                            "display",
                            "tag",
                            "branch",
                            "cmake",
                            "windows",
                            "macos",
                            "linux",
                        ]
                    ],
                )
            for term in (
                "release-approval",
                "target_sha",
                "cherry-pick -x",
                "GITHUB_TOKEN",
                "--distribution",
            ):
                self.assertIn(term, guide)
        index = json.loads((ai / "skill-index.json").read_text(encoding="utf-8"))
        self.assertEqual(
            set(index["versioning"]["skills"]),
            {"development", "testing", "documentation", "code-review", "release"},
        )
        for name in index["versioning"]["skills"]:
            meta = json.loads(
                (ai / "skills" / name / "SKILL.meta.json").read_text(encoding="utf-8")
            )
            self.assertIn(index["versioning"]["guide"], meta["required_sources"])

    def test_release_jobs(self):
        # 用完整的工作流接口验证手动执行、草稿复用及审批复查，全程模拟 Git 和 GitHub。
        sha = "c" * 40
        assets = [{"name": "SHA256SUMS", "digest": "sha256:" + "a" * 64}]
        draft = {"tag_name": "v3.2-rc10", "draft": True, "assets": assets}
        responses = [sha, sha, "origin/v3.2", json.dumps([[draft]])]
        env = {
            "RELEASE_TAG": "v3.2-rc10",
            "GITHUB_REF": "refs/tags/v3.2-rc10",
            "GITHUB_SHA": sha,
            "EXPECTED_SHA": sha,
            "EXPECTED_ASSETS": policy.asset_fingerprint(
                [(assets[0]["name"], assets[0]["digest"])]
            ),
        }
        for mode in ("resolve", "stage", "publish"):
            with (
                mock.patch.dict(os.environ, env),
                mock.patch.object(policy, "current", return_value=parse("3.2-rc10")),
                mock.patch.object(policy, "command", side_effect=responses),
                mock.patch.object(policy, "outputs") as emit,
            ):
                policy.main(mode)
                self.assertEqual(emit.call_args.kwargs["prerelease"], "true")
                self.assertEqual(emit.call_args.kwargs["latest"], "false")
                self.assertEqual(emit.call_args.kwargs["draft"], "true")
        for key in (
            "EXPECTED_ASSETS",
            "GITHUB_SHA",
            "EXPECTED_SHA",
            "RELEASE_TAG",
            "GITHUB_REF",
        ):
            with (
                mock.patch.dict(os.environ, {**env, key: ""}),
                mock.patch.object(policy, "current", return_value=parse("3.2-rc10")),
                mock.patch.object(policy, "command", side_effect=responses),
                self.assertRaises(ValueError),
            ):
                policy.main("publish")
