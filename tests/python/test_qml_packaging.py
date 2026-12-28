"""防止 UI 测试能加载组件，而主程序遗漏对应的 QML 资源。"""

import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


class QmlPackagingTest(unittest.TestCase):
    def application_files(self, manifest):
        """只提取应用源码，排除测试用例和注释。"""
        content = (ROOT / manifest).read_text(encoding="utf-8")
        content = re.sub(r"#[^\n]*", "", content)
        block = re.search(r"set\s*\(\s*QML_FILES\b([^)]*)\)", content)
        self.assertIsNotNone(block, manifest)
        files = set(re.findall(r"src/ui/qml/[\w./-]+\.qml\b", block.group(1)))
        self.assertTrue(files, manifest)
        return files

    def test_ui_components_are_packaged_in_application(self):
        tested = self.application_files("tests/ui/CMakeLists.txt")
        packaged = self.application_files("CMakeLists.txt")
        self.assertFalse(tested - packaged, f"主程序缺少 QML 资源：{sorted(tested - packaged)}")
