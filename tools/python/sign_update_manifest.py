"""按作业边界生成、签署、复核并暂存清单。密钥只能从签名步骤的环境读取。"""

import argparse
import base64
import json
import os
import time
from pathlib import Path

if __package__:
    from .release_policy import outputs
    from .update_manifest import TRUST, Target, canonical, require, sign, signing_policy, unpack, verify
    from .verify_update_artifacts import collect
    from .versioning import parse
else:
    from release_policy import outputs
    from update_manifest import TRUST, Target, canonical, require, sign, signing_policy, unpack, verify
    from verify_update_artifacts import collect
    from versioning import parse


def read_trust():
    """只读当前工具提交的公钥配置，拒绝重复字段导致不同组件使用不同策略。"""
    def unique(pairs):
        require(len(dict(pairs)) == len(pairs), "信任配置字段重复")
        return dict(pairs)

    return json.loads(TRUST.read_text(encoding="utf-8"), object_pairs_hook=unique)


def from_env(env):
    """发布作业部分重跑必须引用原验收作业的序列，不得与后续尝试拼接。"""
    version = env["UPDATE_VERSION"]  # 由版本解析作业输出。
    channel = env["UPDATE_CHANNEL"]
    attempt = int(env["GITHUB_RUN_ATTEMPT"])
    run = int(env["GITHUB_RUN_ID"])
    sequence = int(env.get("UPDATE_SEQUENCE", run * 100 + attempt))
    require(run > 0 and sequence // 100 == run and 0 < sequence % 100 <= attempt < 100, "工作流运行序号不匹配")
    if channel == "nightly":
        serial = parse(version).serial
        require(serial // 100 == int(env["GITHUB_RUN_NUMBER"]) and 0 < serial % 100 <= attempt,
                "Nightly 构建运行不一致")
        # 部分重跑沿用最初版本任务输出和制品的序列。
        sequence = run * 100 + serial % 100
    return Target(channel, version, env["UPDATE_TAG"], env["UPDATE_COMMIT"], sequence)


def generate(target, root, now):
    """只读验收，不接触任何签名密钥。"""
    body = target.body(collect(root, target), now)
    target.check(body, now)
    return canonical(body)


def send(unsigned, target):
    """向签名作业传递规范字节流，禁止拼接多行命令。"""
    outputs(unsigned=base64.b64encode(unsigned).decode("ascii"), sequence=str(target.sequence))


def receive(target, env, root=None):
    """在无私钥的作业中重新验证公钥、来源和有效期，然后可选地复核并写入制品目录。"""
    trust = read_trust()  # 独立重算策略，不接受外部开关跳过签名。
    if signing_policy(trust, target.channel) == "manual":
        require(not env.get("UPDATE_PAYLOAD") and not env.get("UPDATE_SIGNATURE"), "普通发布不可携带签名元数据")
        # 未启用更新的发布仍需复核完整矩阵和上游只读作业生成的摘要，不附加更新清单。
        body = unpack(base64.b64decode(env["UPDATE_UNSIGNED"], validate=True))
        target.check(body, int(time.time()))
        if root is not None:
            require(body["assets"] == collect(root, target), "普通发布制品与只读验收记录不一致")
        return
    require(env.get("UPDATE_PAYLOAD") and env.get("UPDATE_SIGNATURE"), "已启用通道缺少签名元数据")
    payload = base64.b64decode(env["UPDATE_PAYLOAD"], validate=True)
    signature = env["UPDATE_SIGNATURE"].encode("ascii")
    assets = verify(target, payload, signature, trust)
    if root is None:
        return
    require(assets == collect(root, target), "制品和签名清单不一致")
    # 精确清单已经排除了同名文件；独占创建防止覆盖。
    for name, data in ((target.filename, payload), (target.filename + ".sig", signature)):
        with (root / name).open("xb") as stream:
            stream.write(data)


def main():
    """工作流仅在 sign 模式注入当前通道独立密钥。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("policy", "inspect", "generate", "sign", "stage", "validate"))
    args = parser.parse_args()
    env = os.environ
    if args.mode == "policy":
        policy = signing_policy(read_trust(), env["UPDATE_CHANNEL"])  # 只允许受审配置决定是否请求密钥。
        print(f"Update release policy: {policy}")
        outputs(signing=policy)
        return
    target = from_env(env)
    root = Path("release_assets")  # Nightly 交接由其原有事务调用相同函数。
    if args.mode in ("generate", "inspect"):
        signing_policy(read_trust(), target.channel)
        unsigned = generate(target, root, int(time.time()))
        if args.mode == "generate":
            send(unsigned, target)
    elif args.mode == "sign":
        seed = env.pop("UPDATE_SIGNING_KEY", "")  # 不接受命令行、工作区文件或日志作为密钥来源。
        require(seed and seed.isascii(), "未配置当前通道签名密钥")
        trust = read_trust()
        require(signing_policy(trust, target.channel) == "signed", "普通发布通道禁止请求签名")
        unsigned = base64.b64decode(env["UPDATE_UNSIGNED"], validate=True)
        payload, signature = sign(target, unsigned, seed.encode("ascii"), trust)
        verify(target, payload, signature, trust)
        outputs(payload=base64.b64encode(payload).decode("ascii"), signature=signature.decode("ascii"))
    else:
        receive(target, env, root if args.mode == "stage" else None)


if __name__ == "__main__":
    main()
