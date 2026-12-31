"""离线管理 Ed25519 更新密钥。仅显式 upload 命令可向固定仓库的签名环境发送密钥。"""

import argparse
import base64
import getpass
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

from cryptography.hazmat.primitives import serialization as ser
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

if __package__:
    from .sign_update_manifest import read_trust
    from .update_manifest import LIFETIME, ROOT, require, trust_keys
else:
    from sign_update_manifest import read_trust
    from update_manifest import LIFETIME, ROOT, require, trust_keys

REPO = "EasyKiconverter/EasyKiConverter"


def outside(path):
    """避免在工作树、构建目录及其链接内写入密钥。"""
    resolved = path.expanduser().resolve()
    require(ROOT.resolve() not in resolved.parents and resolved != ROOT.resolve(), "密钥必须保存在项目目录外")
    return resolved


def generate(path, password):
    """独占创建加密 PKCS#8 文件，不覆盖备份。"""
    path = outside(path)
    require(len(password) >= 16, "请使用至少 16 字节的独立强口令")
    key = Ed25519PrivateKey.generate()
    data = key.private_bytes(ser.Encoding.PEM, ser.PrivateFormat.PKCS8, ser.BestAvailableEncryption(password))
    with open(path, "xb", opener=lambda name, flags: os.open(name, flags, 0o600)) as stream:
        stream.write(data)
        stream.flush()
        os.fsync(stream.fileno())
    return load(path, password)


def load(path, password):
    """验证备份可解密，拒绝未加密或不同算法的文件。"""
    with outside(path).open("rb") as stream:
        data = stream.read(16385)
    require(len(data) <= 16384 and data.startswith(b"-----BEGIN ENCRYPTED PRIVATE KEY-----"), "要求加密 PKCS#8")
    key = ser.load_pem_private_key(data, password=password)
    require(isinstance(key, Ed25519PrivateKey), "仅支持 Ed25519")
    return key


def describe(key):
    """只返回允许提交的公钥和用于撤销的指纹。"""
    public = key.public_key().public_bytes(ser.Encoding.Raw, ser.PublicFormat.Raw)
    return {"publicKey": public.hex(), "keyId": hashlib.sha256(public).hexdigest()}


def validate(key, channel, trust):
    """执行本地签名自检并验证通道归属、轮换与撤销状态。"""
    require(describe(key)["keyId"] in trust_keys(trust)[channel], "公钥未登记、已撤销或通道错误")
    challenge = os.urandom(32)
    key.public_key().verify(key.sign(challenge), challenge)


def upload(key, channel, trust):
    """从标准输入交给 GitHub CLI，避免写入参数、终端输出或明文文件。"""
    validate(key, channel, trust)
    environment = "update-" + channel
    require(input(f"将覆盖 {REPO} 的 {environment} 密钥，输入环境全名确认：") == environment, "已取消")
    seed = key.private_bytes(ser.Encoding.Raw, ser.PrivateFormat.Raw, ser.NoEncryption())
    subprocess.run(["gh", "secret", "set", "UPDATE_SIGNING_KEY", "--repo", REPO, "--env", environment],
                   input=base64.b64encode(seed), check=True)


def main():
    """密钥操作必须在交互终端中执行。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("operation", choices=("generate", "public", "check", "upload"))
    parser.add_argument("channel", choices=tuple(LIFETIME))
    parser.add_argument("file", type=Path)
    args = parser.parse_args()
    require(sys.stdin.isatty() and not os.getenv("CI"), "请在本地交互终端中执行")
    password = getpass.getpass("加密备份口令：").encode()
    if args.operation == "generate":
        require(password == getpass.getpass("再次输入口令：").encode(), "口令不一致")
        key = generate(args.file, password)
    else:
        key = load(args.file, password)
    if args.operation == "check":
        validate(key, args.channel, read_trust())
    elif args.operation == "upload":
        upload(key, args.channel, read_trust())
    print(json.dumps({"channel": args.channel, **describe(key)}))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, TypeError, subprocess.CalledProcessError) as error:
        raise SystemExit(f"密钥操作失败：{error}") from None
