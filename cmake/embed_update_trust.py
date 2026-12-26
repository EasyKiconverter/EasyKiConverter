"""构建时验证公开信任配置并固化为只读常量，不接受运行时覆盖。"""

import hashlib
import json
import re
import sys
from pathlib import Path


def unique(pairs):
    """拒绝重复字段，避免工具链与客户端看到不同配置。"""
    if len(dict(pairs)) != len(pairs):
        raise ValueError("重复字段")
    return dict(pairs)


def generate(source, destination):
    """校验通道隔离、撤销列表和发布证书摘要。"""
    config = json.loads(source.read_text(encoding="utf8"), object_pairs_hook=unique)
    channels = ("stable", "beta", "nightly")
    if set(config) != {*channels, "revoked", "publishers"}:
        raise ValueError("更新信任字段不完整")
    for values in config.values():
        if not isinstance(values, list) or len(values) > 256 or len(values) != len(set(values)):
            raise ValueError("信任列表格式错误")
        if any(not re.fullmatch("[0-9a-f]{64}", value) or not int(value, 16) for value in values):
            raise ValueError("无效的信任标记")
    seen = set()
    lines = ["// 构建时从已审查配置生成，仅包含公钥及证书摘要。", "constexpr Pin keys[] = {"]
    for channel in channels:
        for key in config[channel]:
            if key in seen:
                raise ValueError("不同通道不能共用更新密钥")
            seen.add(key)
            kid = hashlib.sha256(bytes.fromhex(key)).hexdigest()
            if kid not in config["revoked"]:
                lines.append(f'    {{"{channel}", "{kid}", "{key}"}},')
    lines.extend(['    {"", "", ""}};', "constexpr const char* publishers[] = {"])
    lines.extend(f'    "{item}",' for item in config["publishers"] if item not in config["revoked"])
    lines.append('    ""};')
    # 仅全新未配置的通道允许手动保存。撤销清单非空时保守禁止降级。
    lines.append("constexpr const char* manualChannels[] = {")
    lines.extend(f'    "{name}",' for name in channels if not config[name] and not config["revoked"])
    lines.append('    ""};')
    content = ("\n".join(lines) + "\n").encode()
    if not destination.exists() or destination.read_bytes() != content:
        destination.write_bytes(content)


if __name__ == "__main__":
    generate(Path(sys.argv[1]), Path(sys.argv[2]))
