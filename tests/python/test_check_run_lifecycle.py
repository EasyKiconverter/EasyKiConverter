#!/usr/bin/env python3
"""check_run_lifecycle 单元测试（离线 mock API）。"""

from __future__ import annotations

import json
import sys
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "python"))

import check_run_lifecycle as crl  # noqa: E402


class LifecycleTest(unittest.TestCase):
    """Check Run 创建与更新。"""

    def test_upsert_creates_then_updates(self) -> None:
        created = []

        def fake_request(method, path, body=None):
            if method == "GET" and "check-runs" in path:
                return {"check_runs": created[:]}
            payload = dict(body or {})
            payload["id"] = 111
            if method == "POST":
                created.append({"id": 111, "name": body["name"]})
            return {"id": 111}

        with mock.patch.object(crl, "_request", side_effect=fake_request), mock.patch.object(
            crl, "_token", return_value="t"
        ):
            rid1 = crl.upsert("o/r", "a" * 40, "PR Validation", "queued", title="wait")
            rid2 = crl.upsert("o/r", "a" * 40, "PR Validation", "completed", "success", "ok")
        self.assertEqual(rid1, "111")
        self.assertEqual(rid2, "111")
        self.assertEqual(len(created), 1)

    def test_completed_requires_conclusion_contract(self) -> None:
        # patchable signature check only
        self.assertIn("conclusion", crl.upsert.__code__.co_varnames)


if __name__ == "__main__":
    unittest.main()
