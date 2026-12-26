"""在受审提交中选择 Windows 签名服务，不能以环境变量跳过生产验证。"""

import json
import os
from pathlib import Path

if __package__:
    from .release_policy import outputs
    from .sign_update_manifest import read_trust
    from .update_manifest import LIFETIME, require, signing_policy
else:
    from release_policy import outputs
    from sign_update_manifest import read_trust
    from update_manifest import LIFETIME, require, signing_policy

CONFIG = Path(__file__).resolve().parents[2] / "config/windows-signing.json"


def load_providers():
    """拒绝同名字段覆盖已审配置。"""
    def unique(items):
        require(len(dict(items)) == len(items), "重复的签名通道")
        return dict(items)

    return json.loads(CONFIG.read_text(encoding="utf-8"), object_pairs_hook=unique)


def provider(trust, providers, channel):
    """未登记公钥时保持普通发布，启用后必须显式匹配可用签名服务。"""
    require(type(providers) is dict and set(providers) == set(LIFETIME), "签名服务通道不完整")
    require(all(value in ("manual", "pfx", "signpath") for value in providers.values()), "未知签名服务")
    require(providers["nightly"] != "signpath", "无人值守夜间发布禁止使用基金会签名")
    if signing_policy(trust, channel) == "manual":
        return "manual"
    selected = providers[channel]
    require(selected != "manual", "已启用更新的通道必须选择签名服务")
    return selected


if __name__ == "__main__":
    chosen = provider(read_trust(), load_providers(), os.environ["UPDATE_CHANNEL"])
    require(chosen in ("signpath", "pfx"), "普通发布不能进入签名任务")
    outputs(provider=chosen)
