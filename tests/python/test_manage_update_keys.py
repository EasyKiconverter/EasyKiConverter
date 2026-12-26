"""隔离验证密钥备份、注册、轮换及传递边界，不访问 GitHub。"""

import base64
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from tools.python import manage_update_keys as keys


class UpdateKeysTest(unittest.TestCase):
    def test_backup_and_rotation(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "stable.pem"
            password = b"unit-test-passphrase"
            key = keys.generate(path, password)
            self.assertIn(b"ENCRYPTED PRIVATE KEY", path.read_bytes())
            with self.assertRaises(FileExistsError):
                keys.generate(path, password)
            with self.assertRaises(ValueError):
                keys.load(path, b"wrong")
            with self.assertRaises(ValueError):
                keys.generate(keys.ROOT / "reject.pem", password)
            other = keys.generate(Path(tmp) / "other.pem", password)
            config = {name: [] for name in ("stable", "beta", "nightly", "revoked", "publishers")}
            config["stable"] = [keys.describe(item)["publicKey"] for item in (key, other)]
            keys.validate(key, "stable", config)
            with self.assertRaises(ValueError):
                keys.validate(key, "beta", config)
            config["revoked"].append(keys.describe(key)["keyId"])
            with self.assertRaises(ValueError):
                keys.validate(key, "stable", config)
            keys.validate(other, "stable", config)

    def test_secret_only_on_stdin_after_confirmation(self):
        key = keys.Ed25519PrivateKey.generate()
        config = {name: [] for name in ("stable", "beta", "nightly", "revoked", "publishers")}
        config["beta"].append(keys.describe(key)["publicKey"])
        with patch.object(keys.subprocess, "run") as run, patch("builtins.input", side_effect=["no", "update-beta"]):
            with self.assertRaises(ValueError):
                keys.upload(key, "beta", config)
            run.assert_not_called()
            keys.upload(key, "beta", config)
            args, kwargs = run.call_args
            self.assertEqual(args[0][-2:], ["--env", "update-beta"])
            seed = base64.b64decode(kwargs["input"], validate=True)
            self.assertNotIn(kwargs["input"].decode(), str(args))
            self.assertEqual(keys.describe(keys.Ed25519PrivateKey.from_private_bytes(seed)), keys.describe(key))
