"""使用与 Qt 相同的版本优先级向量。"""

import json
import unittest
from pathlib import Path

from tools.python.versioning import parse


class Versions(unittest.TestCase):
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
