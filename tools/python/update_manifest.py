"""更新清单 v1。校验独立于 GitHub 摘要，私钥只在隔离的签名作业中出现。"""

from __future__ import annotations

import base64
import hashlib
import json
import re
import time
from dataclasses import dataclass
from pathlib import Path

if __package__:
    from .versioning import ROOT, parse
else:
    from versioning import ROOT, parse


LIFETIME = {"stable": 90, "beta": 30, "nightly": 7}  # 允许的最长有效天数。
TRUST = ROOT / "config/update-trust.json"  # 与客户端编译使用同一受审配置。
HEX = re.compile("[0-9a-f]{64}")  # 统一为原始公钥或摘要的小写十六进制。
MAX_FILE = 1024**3  # 与客户端下载上限一致。
MAX_MANIFEST = 64 * 1024  # 同时限制工作流跨作业传输的输出。
MAX_SEQUENCE = 2**53 - 1  # 兼容 JSON 读取端整数精度。


def require(ok, message):
    """遇到不完整或冲突的可信输入时拒绝签名及发布。"""
    if not ok:
        raise ValueError(message)


def canonical(value):
    """唯一的签名字节流，不含 BOM、空格或末尾换行。"""
    return json.dumps(value, sort_keys=True, separators=(",", ":"), allow_nan=False).encode("ascii")


def decode(raw, size):
    """只接收指定长度的规范 Base64，错误信息不得泄漏私钥。"""
    try:
        value = base64.b64decode(raw, validate=True)  # 先检查字母表，再检查填充位。
    except (ValueError, TypeError):
        raise ValueError("Base64 格式无效") from None
    require(len(value) == size and base64.b64encode(value) == raw, "Base64 长度或编码无效")
    return value


def unpack(raw):
    """拒绝重复字段、宽松编码和无效数字。"""
    require(0 < len(raw) <= MAX_MANIFEST, "清单字节数超限")
    value = json.loads(raw.decode("ascii"))  # 签名仅覆盖完整的规范 JSON。
    require(type(value) is dict and raw == canonical(value), "清单编码不规范")
    return value


def trust_keys(config):
    """支持同一通道多个轮换密钥。撤销列表优先于所有受信公钥。"""
    require(type(config) is dict and set(config) == set(LIFETIME) | {"revoked", "publishers"}, "信任配置不完整")
    keys = {}  # 每个通道各自的活动公钥。
    seen = set()  # 即使密钥已撤销，也不应跨通道重复登记。
    for values in config.values():
        require(type(values) is list and len(values) <= 256
                and all(type(v) is str and HEX.fullmatch(v) and int(v, 16) for v in values)
                and len(values) == len(set(values)), "信任配置格式错误")
    for channel in LIFETIME:
        keys[channel] = {}
        for value in config[channel]:
            require(value not in seen, "禁止跨通道复用公钥")
            seen.add(value)
            key = bytes.fromhex(value)  # Ed25519 原始 32 字节公钥。
            identifier = hashlib.sha256(key).hexdigest()  # 撤销列表使用公钥指纹。
            if identifier not in config["revoked"]:
                keys[channel][identifier] = key
    return keys


def signing_policy(config, channel):
    """未登记的通道允许普通发布，不能把配置损坏或全部撤销解释为未启用。"""
    require(channel in LIFETIME, "未知发布通道")
    keys = trust_keys(config)  # 全部公钥按照与客户端一致的规则完成格式及隔离校验。
    publishers = set(config["publishers"]) - set(config["revoked"])  # 发布者由已启用通道共享。
    if not config[channel]:
        require(not config["publishers"] or any(keys.values()), "只有发布者，没有任何可用通道密钥")
        return "manual"
    require(keys[channel] and publishers, "已配置通道缺少可用公钥或 Windows 发布者")
    return "signed"


def inventory(channel, version):
    """精确枚举所有分发形式；文件名中的平台架构别名不进入清单字段。"""
    require(channel in LIFETIME, "未知发布通道")
    files = {}  # 完整文件名到平台、架构和分发类型的映射。
    for cpu, linux, deb in (("x86_64", "x86_64", "amd64"), ("arm64", "aarch64", "arm64")):
        entries = [  # 所有通道均包含两种便携包。
            ("windows", "portable", f"{cpu}-portable.zip"),
            ("linux", "appimage", f"{linux}.AppImage"),
        ]
        if channel != "beta":
            entries.append(("macos", "dmg", f"{cpu}.dmg"))
        if channel == "stable":
            entries.extend([
                ("windows", "installer", f"{cpu}-installer.exe"),
                ("windows", "msix", f"{cpu}.msix"),
                ("linux", "deb", f"{deb}.deb"),
                ("linux", "rpm", f"{linux}.rpm"),
                ("linux", "arch", f"{linux}.pkg.tar.zst"),
            ])
        for platform, distribution, suffix in entries:
            files[f"EasyKiConverter-{version}-{platform}-{suffix}"] = {
                "platform": platform, "architecture": cpu, "distribution": distribution,
            }
    return files


@dataclass(frozen=True)
class Target:
    """构建作业传递的来源身份。重新读取时不能由待验证清单自证。"""

    channel: str
    version: str
    tag: str
    commit: str
    sequence: int

    def __post_init__(self):
        version = parse(self.version)  # 使用项目版本定义，不从文件名猜测渠道。
        require(type(self.sequence) is int and 0 < self.sequence <= MAX_SEQUENCE, "序列越界")
        require(re.fullmatch("[a-f0-9]{40}", self.commit), "提交格式不正确")
        require(version.display == self.version and self.channel in LIFETIME, "非法发行身份")
        if self.channel == "nightly":
            require(version.kind == "dev" and self.tag == "nightly"
                    and re.search(r"-dev\.[0-9]{8}\.[1-9][0-9]*\+git\." + self.commit[:12] + r"\Z", self.version)
                    and version.serial // 100 > 0 and version.serial % 100 == self.sequence % 100
                    and 0 < version.serial % 100, "Nightly 版本、序号和提交不一致")
        else:
            require(version.tag is not None and self.tag in ("v" + self.version, "V" + self.version)
                    and (self.channel == "beta") == (version.kind == "rc"), "标签或通道不一致")

    @property
    def filename(self):
        """名称包含完整版本，允许 Nightly 事务同时保存两代元数据。"""
        return f"update-{self.version}.json"

    def body(self, assets, issued):
        """分离未签名字段，签名作业只可补充公钥标识。"""
        return {
            "schemaVersion": 1, "applicationId": "EasyKiConverter",
            "channel": self.channel, "version": self.version, "tag": self.tag,
            "commit": self.commit, "sequence": self.sequence, "issuedAt": issued,
            "expiresAt": issued + LIFETIME[self.channel] * 86400, "assets": assets,
        }

    def check(self, body, now, minimum=0):
        """独立核验来源、时间窗口、发布序列和完整资产集合。"""
        issued = body.get("issuedAt")  # 使用 UTC Unix 秒，拒绝浮点和布尔值。
        require(type(issued) is int and 0 < issued <= now < issued + LIFETIME[self.channel] * 86400,
                "清单尚未生效或已过期")
        require(self.sequence >= minimum, "签名清单序列回退")
        assets = body.get("assets")  # 必须包括整个矩阵，每项只允许出现一次。
        expected = inventory(self.channel, self.version)  # 按文件名固定顺序。
        require(type(assets) is list and len(assets) == len(expected), "制品数量不符")
        for item, name in zip(assets, sorted(expected)):
            require(type(item) is dict and set(item) == {"name", "size", "sha256", *expected[name]}
                    and item["name"] == name and all(item[k] == v for k, v in expected[name].items()),
                    "制品名称、架构或分发类型不匹配")
            require(type(item["size"]) is int and 0 < item["size"] <= MAX_FILE
                    and type(item["sha256"]) is str and HEX.fullmatch(item["sha256"]), "制品大小或摘要无效")
        require(canonical(body) == canonical(self.body(assets, issued)), "清单字段与构建身份不符")


def sign(target, unsigned, encoded_seed, trust, now=None):
    """仅接受规范结构。使用维护中的 cryptography 库，不实现自有密码算法。"""
    from cryptography.hazmat.primitives import serialization
    from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

    body = unpack(unsigned)  # 私钥不参与打包、压缩文件读取或任何网络调用。
    target.check(body, int(time.time()) if now is None else now)
    key = Ed25519PrivateKey.from_private_bytes(decode(encoded_seed, 32))  # 不记录输入原文。
    public = key.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    identifier = hashlib.sha256(public).hexdigest()  # 要求本次签名公钥已独立登记。
    require(identifier in trust_keys(trust)[target.channel], "未配置当前通道密钥或公钥已撤销")
    payload = canonical(dict(body, keyId=identifier))  # 签名同时绑定密钥标识。
    return payload, base64.b64encode(key.sign(payload))


def verify(target, raw, signature, trust, now=None, minimum=0):
    """验证签名和全部字段，返回可与重新计算的制品清单进行比较的数组。"""
    from cryptography.exceptions import InvalidSignature
    from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey

    body = unpack(raw)  # 限长后再解析。
    identifier = body.pop("keyId", None)  # 不允许从清单本身读取公钥。
    key = trust_keys(trust)[target.channel].get(identifier) if type(identifier) is str else None
    require(key is not None, "未识别或已撤销的签名公钥")
    try:
        Ed25519PublicKey.from_public_bytes(key).verify(decode(signature, 64), raw)
    except InvalidSignature:
        raise ValueError("清单签名无效") from None
    target.check(body, int(time.time()) if now is None else now, minimum)
    return body["assets"]
