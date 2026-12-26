"""离线生成完整发布矩阵，测试签名、公钥轮换和发布权限边界。"""

import base64
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

from tests.python.test_nightly_release import FakeGitHub
from tools.python import release_policy as policy
from tools.python import check_nightly_pin as pin
from tools.python import nightly_release as nr
from tools.python import sign_update_manifest as cli
from tools.python import update_manifest as manifest
from tools.python.update_distribution import INVENTORY, identity
from tools.python.verify_update_artifacts import collect, inspect

ROOT = Path(__file__).resolve().parents[2]


class NightlyPinTest(unittest.TestCase):
    def test_workflow_and_tool_content_must_match(self):
        def local(sha, name):
            return (ROOT / name).read_bytes()

        self.assertRegex(pin.check(ROOT, local), r"^[0-9a-f]{40}$")
        with self.assertRaisesRegex(ValueError, "sign_update_manifest"):
            pin.check(ROOT, lambda sha, name: b"old" if name.endswith("sign_update_manifest.py")
                      else local(sha, name))

    def test_ci_verifies_pinned_sources_with_history(self):
        workflow = (ROOT / ".github/workflows/actionlint.yml").read_text(encoding="utf-8")
        job = workflow.split("  nightly-pin:", 1)[1].split("  scope-tests:", 1)[0]
        self.assertIn("fetch-depth: 0", job)
        self.assertIn("persist-credentials: false", job)
        self.assertIn("python3 tools/python/check_nightly_pin.py", job)
        self.assertIn("tools/python/release_policy.py", pin.FILES)

    def test_reject_mixed_refs(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / pin.ENTRY
            path.parent.mkdir(parents=True)
            text = (ROOT / pin.ENTRY).read_text(encoding="utf-8")
            path.write_text(text.replace("tooling_sha: '", "tooling_sha: 'x"), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "完整提交"):
                pin.check(Path(directory), None)



SHA = "a" * 40
STABLE = manifest.Target("stable", "3.1.16", "v3.1.16", SHA, 10001)
BETA = manifest.Target("beta", "3.2-rc1", "v3.2-rc1", SHA, 10001)
NIGHTLY = manifest.Target("nightly", "3.1.16-dev.20261224.101+git.aaaaaaaaaaaa", "nightly", SHA, 10001)
NOW = 1800000000  # 固定时钟，仅供独立单元测试使用。


def key_pair():
    """每次使用随机测试种子，不读取或写入正式签名密钥。"""
    key = Ed25519PrivateKey.generate()
    private = key.private_bytes(serialization.Encoding.Raw, serialization.PrivateFormat.Raw,
                                serialization.NoEncryption())
    public = key.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    return base64.b64encode(private), public.hex()


def windows_package(target, cpu, kind, override=None):
    """创建无可执行代码的最小容器，其机器头和文件清单可单独损坏。"""
    marker = identity(target.version, cpu, kind)
    pe = b"MZ" + bytes(58) + b"\x40\x00\x00\x00PE\x00\x00" + (
        b"\x64\x86" if cpu == "x86_64" else b"\x64\xaa"
    )
    if target.channel == "nightly":
        pe += bytes(360000)  # 通过真实发布事务的最低体积校验，三个入口均为无执行代码夹具。
    files = {
        "distribution.json": json.dumps(marker).encode("utf8"),
        "easykiconverter.exe": pe,
        "easyki-update-worker.exe": pe,
        "easyki-log-worker.exe": pe,
        "plugins/subfolder.dll": b"mock",
    }
    if kind == "portable":
        files[INVENTORY] = "".join(f"{hashlib.sha256(files[p]).hexdigest()}  {p}\n" for p in sorted(files)).encode()
    files.update(override or {})
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w") as archive:
        for name, content in files.items():
            archive.writestr(name, content)
    return buffer.getvalue()


def fixture(target, root):
    """不访问网络，以临时目录模拟两种架构的完整打包输出。"""
    sums = []
    for name, meta in manifest.inventory(target.channel, target.version).items():
        cpu, kind = meta["architecture"], meta["distribution"]
        if kind in ("portable", "msix"):
            data = windows_package(target, cpu, kind)
        elif kind == "appimage":
            data = b"\x7fELF\x02\x01\x01\x00AI\x02" + bytes(7) + (b">\x00" if cpu == "x86_64" else b"\xb7\x00")
        else:
            data = {"installer": b"MZ", "dmg": b"koly" + bytes(508), "rpm": b"\xed\xab\xee\xdb",
                    "deb": b"!<arch>\n", "arch": b"\x28\xb5\x2f\xfd"}[kind]
        if target.channel == "nightly":
            data = data.rjust(1024**2, b"\0") if kind == "dmg" else data.ljust(1024**2, b"\0")
        (root / name).write_bytes(data)
        row = hashlib.sha256(data).hexdigest() + "  " + name + "\n"
        (root / (name + ".sha256sum")).write_bytes(row.replace("  ", " *").encode("ascii"))
        sums.append(row)
    suffix = ""
    if target.channel == "nightly":
        suffix = "-" + target.version
        (root / ("build" + suffix + ".json")).write_text("{}", encoding="utf-8")
    (root / ("SHA256SUMS" + suffix)).write_bytes("".join(sums).encode("ascii"))


class ManifestTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.key, self.pub = key_pair()
        self.config = {k: [] for k in ("stable", "beta", "nightly", "publishers", "revoked")}
        self.config["stable"].append(self.pub)

    def test_channel_activation_is_explicit_and_fail_closed(self):
        empty = dict(self.config, stable=[])  # 尚未登记过任何通道。
        signed = dict(self.config, publishers=["b" * 64])  # 正式版已启用，其他通道独立。
        for channel in manifest.LIFETIME:
            self.assertEqual(manifest.signing_policy(empty, channel), "manual")
        self.assertEqual(manifest.signing_policy(signed, "stable"), "signed")
        self.assertEqual(manifest.signing_policy(signed, "beta"), "manual")
        self.assertEqual(manifest.signing_policy(signed, "nightly"), "manual")
        revoked = hashlib.sha256(bytes.fromhex(self.pub)).hexdigest()  # 撤销后不得静默降级。
        for config in (self.config, dict(empty, publishers=["b" * 64]), dict(signed, revoked=[revoked]),
                       dict(signed, revoked=["b" * 64]), dict(signed, stable=["0" * 64]),
                       dict(signed, publishers=["0" * 64]), dict(signed, nightly=[self.pub]), {}):
            with self.assertRaises(ValueError):
                manifest.signing_policy(config, "stable")
        trust = self.root / "duplicate.json"  # 不得用重复字段覆盖非空公钥列表。
        trust.write_text('{"stable":["x"],"stable":[]}', encoding="utf-8")
        with patch.object(cli, "TRUST", trust), self.assertRaises(ValueError):
            cli.read_trust()

    def test_manual_inventory_must_survive_staging_without_signatures(self):
        fixture(BETA, self.root)
        unsigned = cli.generate(BETA, self.root, int(cli.time.time()))  # 只读任务的原始验收记录。
        env = {"UPDATE_UNSIGNED": base64.b64encode(unsigned).decode()}
        with patch.object(cli, "read_trust", return_value=dict(self.config, stable=[])):
            cli.receive(BETA, env, self.root)
            self.assertFalse(list(self.root.glob("update-*")))
            for field in ("UPDATE_SIGNATURE", "UPDATE_PAYLOAD"):
                with self.assertRaises(ValueError):
                    cli.receive(BETA, dict(env, **{field: "unexpected"}), self.root)
            # 即使攻击者同时替换包及两种校验文件，也不能越过只读验收。
            asset = next(self.root.glob("*.AppImage"))
            data = asset.read_bytes()
            asset.write_bytes(data + b"x")
            before = hashlib.sha256(data).hexdigest().encode()
            after = hashlib.sha256(data + b"x").hexdigest().encode()
            for file in (self.root / (asset.name + ".sha256sum"), self.root / "SHA256SUMS"):
                file.write_bytes(file.read_bytes().replace(before, after))
            self.assertTrue(collect(self.root, BETA))
            with self.assertRaisesRegex(ValueError, "只读验收"):
                cli.receive(BETA, env, self.root)
        active = dict(self.config, stable=[], beta=[self.pub], publishers=["b" * 64])
        with patch.object(cli, "read_trust", return_value=active), self.assertRaisesRegex(ValueError, "缺少签名"):
            cli.receive(BETA, env, self.root)

    def test_full_matrices_and_signatures(self):
        for target, count in ((STABLE, 16), (BETA, 4), (NIGHTLY, 6)):
            with self.subTest(channel=target.channel):
                root = self.root / target.channel
                root.mkdir()
                fixture(target, root)
                key, public = key_pair()
                trust = dict(self.config, **{target.channel: [public]})
                body = cli.generate(target, root, NOW)
                raw, signature = manifest.sign(target, body, key, trust, NOW)
                self.assertEqual(len(collect(root, target)), count)
                self.assertEqual(manifest.verify(target, raw, signature, trust, NOW), collect(root, target))
                self.assertEqual(len(signature), 88)
                self.assertEqual(raw, json.dumps(json.loads(raw), sort_keys=True, separators=(",", ":")).encode())
                self.assertNotIn(key, raw)
                self.assertEqual(json.loads(raw)["keyId"], hashlib.sha256(bytes.fromhex(public)).hexdigest())
                self.assertEqual(json.loads(raw)["channel"], target.channel)
                self.assertEqual(target.filename, f"update-{target.version}.json")

    def test_rotation_revocation_tampering_expiry_and_sequence(self):
        fixture(STABLE, self.root)
        body = cli.generate(STABLE, self.root, NOW)
        raw, signature = manifest.sign(STABLE, body, self.key, self.config, NOW)
        _, rotated = key_pair()
        self.config["stable"].append(rotated)
        self.assertTrue(manifest.verify(STABLE, raw, signature, self.config, NOW))
        other = manifest.Target("stable", "3.1.15", "v3.1.15", SHA, STABLE.sequence)
        for target, data, sig, now, minimum in [
            (STABLE, raw + b"\n", signature, NOW, 0),
            (STABLE, raw, signature + b"\n", NOW, 0),
            (STABLE, raw, base64.b64encode(bytes(64)), NOW, 0),
            (STABLE, raw.replace(b'"size":2', b'"size":3'), signature, NOW, 0),
            (STABLE, raw, signature, NOW + 90 * 86400, 0),
            (STABLE, raw, signature, NOW - 1, 0),
            (STABLE, raw, signature, NOW, STABLE.sequence + 1),
            (other, raw, signature, NOW, 0),
            (BETA, raw, signature, NOW, 0),
        ]:
            with self.assertRaises(ValueError):
                manifest.verify(target, data, sig, self.config, now, minimum)
        self.config["revoked"] = [json.loads(raw)["keyId"]]
        with self.assertRaises(ValueError):
            manifest.verify(STABLE, raw, signature, self.config, NOW)
        with self.assertRaises(ValueError):
            manifest.sign(STABLE, body, self.key, self.config, NOW)
        self.config["nightly"] = [rotated]
        with self.assertRaises(ValueError):
            manifest.trust_keys(self.config)

    def test_strict_input_and_channel(self):
        fixture(STABLE, self.root)
        unsigned = cli.generate(STABLE, self.root, NOW)
        for change in ({"command": "not allowed"}, {"schemaVersion": True}, {"sequence": 10001.0},
                       {"expiresAt": NOW + 99999999}, {"tag": "nightly"}, {"commit": "b" * 40}):
            body = dict(json.loads(unsigned), **change)
            with self.subTest(change=change), self.assertRaises(ValueError):
                manifest.sign(STABLE, manifest.canonical(body), self.key, self.config, NOW)
        for prop, val in (("distribution", "dmg-invalid"), ("size", True), ("size", 0),
                          ("size", 2**30 + 1), ("url", "http://untrusted"), ("sha256", "X" * 64)):
            body = json.loads(unsigned)
            body["assets"][0][prop] = val
            with self.assertRaises(ValueError):
                manifest.sign(STABLE, manifest.canonical(body), self.key, self.config, NOW)
        with self.assertRaises(ValueError):
            manifest.unpack(b'{"x":1,"x":2}')
        with self.assertRaises(ValueError):
            manifest.sign(STABLE, unsigned, self.key, dict(self.config, stable=[]), NOW)
        with self.assertRaises(ValueError):
            manifest.sign(STABLE, unsigned, b"not base64", self.config, NOW)
        with self.assertRaises(ValueError):
            manifest.Target("stable", BETA.version, BETA.tag, SHA, 1)
        with self.assertRaises(ValueError):
            manifest.Target("nightly", NIGHTLY.version, "nightly", "b" * 40, 10001)
        with self.assertRaises(ValueError):
            manifest.Target("nightly", NIGHTLY.version, "nightly", SHA, 10002)
        with self.assertRaises(ValueError):
            manifest.Target("nightly", NIGHTLY.version, STABLE.tag, SHA, 10001)

    def test_reject_wrong_architecture_inventory_and_links(self):
        fixture(BETA, self.root)
        for name, meta in manifest.inventory(BETA.channel, BETA.version).items():
            path = self.root / name
            cpu = meta["architecture"]
            other = "arm64" if cpu == "x86_64" else "x86_64"
            if meta["distribution"] == "portable":
                for override in (
                    {"easykiconverter.exe": b"MZ"}, {"distribution.json": b"{}"},
                    {"EasyKiConverter.files": b""}, {"plugins/new": b""}, {"../outside": b""},
                    {"plugins/Subfolder.dll": b"unexpected"},
                ):
                    path.write_bytes(windows_package(BETA, cpu, "portable", override))
                    with self.assertRaises(ValueError):
                        inspect(path, BETA, meta)
                path.write_bytes(windows_package(BETA, other, "portable"))
            else:
                path.write_bytes(path.read_bytes()[:18] + (b">\x00" if other == "x86_64" else b"\xb7\x00"))
            with self.assertRaises(ValueError):
                inspect(path, BETA, meta)

    def test_mismatched_filenames_omissions_and_hashes(self):
        fixture(STABLE, self.root)
        for path in list(self.root.iterdir()):
            data = path.read_bytes()
            path.unlink()
            with self.subTest(missing=path.name), self.assertRaises(ValueError):
                collect(self.root, STABLE)
            path.write_bytes(data)
        extra = self.root / "EasyKiConverter-unexpected.exe"
        extra.write_bytes(b"MZ")
        with self.assertRaises(ValueError):
            collect(self.root, STABLE)
        extra.unlink()
        package = next(self.root.glob("*.rpm"))
        package.write_bytes(package.read_bytes() + b"tampered")
        with self.assertRaises(ValueError):
            collect(self.root, STABLE)

    def test_cli_sign_stage_validate_and_no_secret_leak(self):
        root = self.root / "release_assets"
        root.mkdir()
        fixture(STABLE, root)
        trust = self.root / "trust.json"
        trust.write_bytes(manifest.canonical(dict(self.config, publishers=["b" * 64])))
        output = self.root / "output"
        env = {"UPDATE_VERSION": STABLE.version, "UPDATE_CHANNEL": STABLE.channel,
               "UPDATE_COMMIT": SHA, "UPDATE_TAG": STABLE.tag, "GITHUB_RUN_ID": "100",
               "GITHUB_RUN_ATTEMPT": "1", "GITHUB_OUTPUT": str(output)}

        def workflow(mode):
            # 禁止接触工作区生产密钥；只在本次测试进程内替换临时信任文件。
            with patch.object(cli, "TRUST", trust), patch.object(sys, "argv", ["sign_update_manifest.py", mode]), \
                    patch.dict(os.environ, env, clear=True), patch.object(cli, "Path", return_value=root):
                cli.main()

        workflow("generate")
        fields = dict(line.split("=", 1) for line in output.read_text().splitlines())
        env.update(UPDATE_UNSIGNED=fields["unsigned"], UPDATE_SEQUENCE=fields["sequence"])
        with self.assertRaises(ValueError):
            workflow("sign")
        env["UPDATE_SIGNING_KEY"] = self.key.decode()
        workflow("sign")
        env.pop("UPDATE_SIGNING_KEY")
        fields = dict(line.split("=", 1) for line in output.read_text().splitlines())
        self.assertNotIn(self.key, output.read_bytes())
        env.update(UPDATE_PAYLOAD=fields["payload"], UPDATE_SIGNATURE=fields["signature"])
        workflow("validate")
        package = next(root.glob("*.rpm"))
        original = package.read_bytes()
        package.write_bytes(original + b"unexpected")
        with self.assertRaises(ValueError):
            workflow("stage")
        self.assertFalse((root / STABLE.filename).exists())
        package.write_bytes(original)
        workflow("stage")
        self.assertEqual((root / STABLE.filename).read_bytes(), base64.b64decode(fields["payload"]))
        self.assertEqual((root / (STABLE.filename + ".sig")).read_text(), fields["signature"])

    def test_nightly_sequence_and_paired_inventory(self):
        env = {"UPDATE_VERSION": NIGHTLY.version, "UPDATE_CHANNEL": NIGHTLY.channel, "UPDATE_COMMIT": SHA,
               "UPDATE_TAG": "nightly", "GITHUB_RUN_ID": "100", "GITHUB_RUN_NUMBER": "1",
               "GITHUB_RUN_ATTEMPT": "2"}
        self.assertEqual(cli.from_env(env), NIGHTLY)
        for change in ({"GITHUB_RUN_NUMBER": "2"}, {"GITHUB_RUN_ATTEMPT": "0"}, {"UPDATE_SEQUENCE": "20001"}):
            with self.assertRaises(ValueError):
                cli.from_env(dict(env, **change))
        build = nr.Build("v3.1.16", SHA, NIGHTLY.version, 100, 1)
        files = dict.fromkeys(build.packages() + [build.info, build.sums], "sha256:" + SHA + "b" * 24)
        state = dict(current=None, retired=None, pending=nr.snapshot(build, files))
        release = dict(name=nr.TITLE, tag_name="nightly", author={"login": nr.BOT}, prerelease=True, draft=True)
        for name, expected in ((None, True), (NIGHTLY.filename, False), (NIGHTLY.filename + ".sig", True)):
            if name:
                files[name] = "sha256:" + "0" * 64
            release["body"] = nr.MARK + json.dumps(state) + " -->"
            if expected:
                self.assertEqual(nr.read_state(release)[1], state)
            else:
                with self.assertRaises(ValueError):
                    nr.read_state(release)

    def test_secret_not_in_output_when_trust_missing(self):
        # 正式配置不包含临时测试公钥，子进程必须失败关闭且不能回显私钥。
        fixture(STABLE, self.root)
        unsigned = cli.generate(STABLE, self.root, int(cli.time.time()))
        env = dict(os.environ, UPDATE_VERSION=STABLE.version, UPDATE_CHANNEL=STABLE.channel,
                   UPDATE_COMMIT=SHA, UPDATE_TAG=STABLE.tag, GITHUB_RUN_ID="100",
                   GITHUB_RUN_ATTEMPT="1", GITHUB_OUTPUT=str(self.root / "out"),
                   UPDATE_SIGNING_KEY=self.key.decode(), UPDATE_UNSIGNED=base64.b64encode(unsigned).decode())
        result = subprocess.run([sys.executable, str(ROOT / "tools/python/sign_update_manifest.py"), "sign"],
                                cwd=self.root, env=env, capture_output=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn(self.key, result.stdout + result.stderr)
        self.assertFalse((self.root / "out").exists())


class ReleaseChainTests(unittest.TestCase):
    """执行真实发布脚本，仅替换测试信任文件、外部 Git 和 GitHub。"""

    def relay(self, target, signed, api=None, run=100, number=1):
        with tempfile.TemporaryDirectory() as directory:
            workspace = Path(directory)  # 每个模拟运行独立保存制品和作业输出。
            root = workspace / ("packages" if api else "release_assets")
            root.mkdir()
            fixture(target, root)
            key, public = key_pair()  # 随机凭据永不写入制品目录。
            trust = workspace / "trust.json"
            config = {k: [] for k in ("stable", "beta", "nightly", "publishers", "revoked")}
            if signed:
                config[target.channel] = [public]
                config["publishers"] = ["b" * 64]
            trust.write_bytes(manifest.canonical(config))
            output = workspace / "output"  # 模拟跨作业传递的单行值。
            env = dict(UPDATE_VERSION=target.version, UPDATE_CHANNEL=target.channel, UPDATE_COMMIT=target.commit,
                       UPDATE_TAG=target.tag, GITHUB_RUN_ID=str(run), GITHUB_RUN_NUMBER=str(number),
                       GITHUB_RUN_ATTEMPT="1", GITHUB_OUTPUT=str(output), RUNNER_TEMP=directory)

            def fields():
                return dict(row.split("=", 1) for row in output.read_text().splitlines())

            def invoke(mode):
                with patch.object(sys, "argv", ["sign_update_manifest.py", mode]), \
                        patch.object(cli, "Path", return_value=root):
                    cli.main()

            with patch.object(cli, "TRUST", trust), patch.dict(os.environ, env, clear=True):
                invoke("policy")
                self.assertEqual(fields()["signing"], "signed" if signed else "manual")
                if api:
                    os.environ.update(NIGHTLY_VERSION=target.version, SOURCE_SHA=target.commit,
                                      GITHUB_REPOSITORY=nr.REPO, GITHUB_REF="refs/heads/master",
                                      SOURCE_BRANCH="v3.1.16", GITHUB_EVENT_NAME="schedule")
                    with patch.object(nr, "GitHub", return_value=api):
                        nr.main("plan")
                        self.assertEqual(fields()["needed"], "true")
                        nr.main("verify")
                    os.environ["EXPECTED"] = fields()["fingerprint"]
                else:
                    invoke("generate")
                os.environ.update(UPDATE_UNSIGNED=fields()["unsigned"], UPDATE_SEQUENCE=fields()["sequence"])
                if signed:
                    os.environ["UPDATE_SIGNING_KEY"] = key.decode()
                    invoke("sign")
                    os.environ.update(UPDATE_PAYLOAD=fields()["payload"], UPDATE_SIGNATURE=fields()["signature"])
                    self.assertNotIn(key, output.read_bytes())
                if api:
                    with patch.object(nr, "GitHub", return_value=api), \
                            patch.object(nr.subprocess, "check_output", return_value="3.1.16\n"):
                        nr.main("publish")
                    assets = {item["name"] for item in api.item["assets"]}  # 实际模拟上传文件。
                    self.assertEqual(len(assets), 10 if signed else 8)
                    self.assertEqual(api.ref, target.commit)
                    self.assertFalse(api.item["draft"])
                    self.assertEqual(api.item["make_latest"], "false")
                    self.assertEqual(set(nr.read_state(api.item)[1]["current"]["files"]), assets)
                else:
                    invoke("stage")
                    invoke("validate")
                    published = dict(policy.local_assets(root))  # 审批后的发布任务重新查询草稿摘要。
                    assets = set(published)
                    self.assertEqual(len(assets), (33 if target == STABLE else 9) + 2 * signed)
                    os.environ.update(GITHUB_SHA=target.commit, GITHUB_REF="refs/tags/" + target.tag,
                                      RELEASE_TAG=target.tag, EXPECTED_SHA=target.commit,
                                      EXPECTED_ASSETS=policy.asset_fingerprint(published.items()))
                    project = policy.parse(target.version)
                    draft = dict(tag_name=target.tag, draft=True, assets=[
                        dict(name=k, digest=v) for k, v in published.items()
                    ])
                    replies = [target.commit, target.commit, "origin/" + project.branch, json.dumps([[draft]])]
                    with patch.object(policy, "current", return_value=project), \
                            patch.object(policy, "command", side_effect=replies):
                        policy.main("publish")
                    self.assertEqual(fields()["latest"], "true" if target == STABLE else "false")
                    self.assertEqual(fields()["prerelease"], "false" if target == STABLE else "true")
                expected = {target.filename, target.filename + ".sig"} if signed else set()
                self.assertEqual({name for name in assets if name.startswith("update-")}, expected)

    def test_stable_and_beta_release(self):
        for target in (STABLE, BETA):
            for signed in (False, True):
                with self.subTest(channel=target.channel, signed=signed):
                    self.relay(target, signed)

    def test_nightly_retires_previous_signed_metadata(self):
        api = FakeGitHub(SHA)  # 首次发布启用签名，下一代改为普通包。
        self.relay(NIGHTLY, True, api)
        api.head = "b" * 40
        next_target = manifest.Target("nightly", "3.1.16-dev.20261225.201+git.bbbbbbbbbbbb",
                                      "nightly", api.head, 10101)
        self.relay(next_target, False, api, run=101, number=2)
        self.assertNotIn(NIGHTLY.filename, api.item["body"])


class SigningWorkflowTests(unittest.TestCase):
    def test_jobs_and_gates(self):
        workflows = ROOT / ".github/workflows"
        release = (workflows / "release.yml").read_text(encoding="utf-8")
        nightly = (workflows / "nightly-packages.yml").read_text(encoding="utf-8")
        preflight = (workflows / "release-preflight.yml").read_text(encoding="utf-8")
        self.assertNotIn("secrets.", preflight)
        self.assertNotIn("signing_ref:", preflight)
        self.assertIn("sign_update_manifest.py inspect", preflight)
        for content, marker in ((release, "stage-release"), (nightly, "publish")):
            signer, gated = content.split("\n  sign-update:\n")[1].split(f"\n  {marker}:\n")
            self.assertIn("sign_update_manifest.py policy", content)
            self.assertIn("outputs.signing == 'signed'", signer)
            self.assertIn("outputs.signing == 'manual' && needs.sign-update.result == 'skipped'", gated)
            self.assertIn("outputs.signing == 'signed' && needs.sign-update.result == 'success'", gated)
            self.assertIn("UPDATE_UNSIGNED:", gated)
            self.assertRegex(content, "signing_ref: .*outputs.signing == 'signed' && .* \\|\\| ''")
            self.assertNotIn(": write", signer)
            self.assertNotIn("download-artifact", signer)
            self.assertIn("persist-credentials: false", signer)
            self.assertEqual(content.count("secrets.UPDATE_SIGNING_KEY"), 1)
            self.assertIn("secrets.UPDATE_SIGNING_KEY", signer)
            self.assertIn("sign_update_manifest.py sign", signer)
            self.assertIn("needs.sign-update.outputs.signature", gated)
            self.assertIn("needs.sign-update.outputs.payload", gated)
        self.assertIn("environment: update-nightly", nightly)
        self.assertIn("ref: " + "$" + "{{ inputs.tooling_sha }}", nightly)
        self.assertIn("update-beta", release)
        self.assertIn("update-stable", release)
        self.assertLess(release.index("sign_update_manifest.py stage"), release.index("release_policy.py fingerprint"))
        self.assertLess(release.index("sign_update_manifest.py validate"), release.index("gh release edit", release.index("\n  publish:\n")))
        self.assertIn("name: release-approval", release)
        self.assertIn("EXPECTED_ASSETS:", release)

    def test_windows_signature_order_and_boundary(self):
        workflow = (ROOT / ".github/workflows/pack-windows.yml").read_text(encoding="utf-8")
        builder, signer = workflow.split("\n  sign-windows:\n")
        self.assertNotIn("WINDOWS_SIGNING_", builder)
        self.assertIn("!inputs.preflight", signer)
        self.assertIn("github.ref_type == 'tag'", signer)
        self.assertIn("github.ref == 'refs/heads/master'", signer)
        self.assertNotIn("pull_request", signer)
        self.assertNotIn(": write", signer)
        self.assertEqual(signer.count("secrets.WINDOWS_SIGNING_PFX"), 2)
        self.assertLess(signer.index("--check --check-pe"), signer.index("sign_windows.ps1 -Stage payload"))
        self.assertLess(signer.index("sign_windows.ps1 -Stage payload"), signer.index("Compress-Archive"))
        self.assertLess(signer.index("/DTargetArch="), signer.index("sign_windows.ps1 -Stage installer"))
        self.assertLess(signer.index("sign_windows.ps1 -Stage installer"), signer.index("Get-FileHash"))
        self.assertNotIn("--version", signer)
