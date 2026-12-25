"""固定 nightly 标签的发布事务。写入端只运行部署时锁定的代码。"""

import base64
import json
import os
import re
import subprocess
import sys
import time
from dataclasses import asdict, dataclass
from pathlib import Path
from urllib.parse import quote

if __package__:
    from .release_policy import asset_fingerprint, local_assets, outputs, parse
    from . import sign_update_manifest as manifest
    from .update_manifest import Target
else:
    from release_policy import asset_fingerprint, local_assets, outputs, parse
    import sign_update_manifest as manifest
    from update_manifest import Target

REPO = "EasyKiconverter/EasyKiConverter"  # 唯一允许写入的仓库。
URL = "https://github.com/" + REPO  # 用户下载页面根地址。
TITLE = "EasyKiConverter Nightly Build"  # 固定预发布标题。
BOT = "github-actions[bot]"  # 仅接管工作流创建的专用预发布。
MARK = "<!-- easyki-nightly-v2 "  # 事务恢复记录的格式标识。
MATRIX = (  # 平台名称、架构、正式渠道同款文件后缀。
    ("Windows", "x86_64", "windows-x86_64-portable.zip"),
    ("Windows", "arm64", "windows-arm64-portable.zip"),
    ("Linux", "amd64", "linux-x86_64.AppImage"),
    ("Linux", "arm64", "linux-aarch64.AppImage"),
    ("macOS", "arm64", "macos-arm64.dmg"),
    ("macOS", "x86_64", "macos-x86_64.dmg"),
)


def require(condition, message):
    """条件不满足时停止事务，保留可供诊断的原因。"""
    if not condition:
        raise ValueError(message)


@dataclass(frozen=True)
class Build:
    """由只读任务传入的构建身份。"""

    branch: str  # 维护分支。
    sha: str  # 完整源码提交。
    version: str  # 含日期、序号及源码前缀的展示版本。
    run: int  # GitHub 运行编号。
    attempt: int  # 生成制品的尝试次数。

    def __post_init__(self):
        """限制可写入下载链接和 Git 引用的字段。"""
        require(re.fullmatch(r"v\d+\.\d+(?:\.\d+)?", self.branch), "非法分支")
        require(re.fullmatch("[a-f0-9]{40}", self.sha), "非法源码 SHA")
        version = parse(self.version)  # 已通过项目统一语法校验的版本。
        require(version.kind == "dev" and version.display == self.version
                and self.version.endswith("+git." + self.sha[:12])
                and version.serial % 100 == self.attempt
                and 0 < self.attempt < 100 and self.run > 0, "构建身份不一致")

    def packages(self):
        """按下载表格顺序生成六个名称。"""
        return [f"EasyKiConverter-{self.version}-{suffix}" for _, _, suffix in MATRIX]

    @property
    def sums(self):
        """不同批次的校验文件可同时存在。"""
        return f"SHA256SUMS-{self.version}"

    @property
    def info(self):
        """可下载的机器可读来源记录。"""
        return f"build-{self.version}.json"


def prepare(build, root):
    """逐个复算六包摘要，拒绝未预期文件、间接路径和截断包。"""
    names = build.packages()  # 完整的必需平台清单。
    expected = set(names + [name + ".sha256sum" for name in names])  # 打包器原始输出。
    paths = list(root.iterdir())  # 下载目录中的全部条目。
    require(all(p.is_file() and not p.is_symlink() for p in paths), "制品必须是普通文件")
    require({p.name for p in paths} - {build.info, build.sums} == expected, "制品清单不符")
    hashes = dict(local_assets(root))  # 独立读取文件，不能直接信任旁路摘要。
    lines = []  # 兼容 sha256sum -c 的统一校验表。
    for name in names:  # 当前架构文件名。
        require((root / name).stat().st_size >= 1024 * 1024, "制品异常小")
        digest = hashes[name].split(":")[1]  # 实测 SHA256。
        sidecar = (root / (name + ".sha256sum")).read_text(encoding="ascii").strip()  # 单包校验。
        require(sidecar in (digest + "  " + name, digest + " *" + name), "校验失败 " + name)
        lines.append(digest + "  " + name)
    (root / build.sums).write_text("\n".join(lines) + "\n", encoding="ascii")
    (root / build.info).write_text(json.dumps(asdict(build), indent=2) + "\n", encoding="ascii")
    return {name: digest for name, digest in local_assets(root) if not name.endswith(".sha256sum")}


def notes(build, previous, created):
    """从可信构建字段生成中英文说明，不把提交正文注入 Markdown。"""
    def link(name):
        """将资产名中的加号编码为 URL 路径字符。"""
        return f"{URL}/releases/download/nightly/{quote(name)}"

    rows = [  # 每个架构单独提供直链。
        f"| {system} | {arch} | [{name.split('.')[-1].upper()}]({link(name)}) |"
        for (system, arch, _), name in zip(MATRIX, build.packages())
    ]
    changes = "首次发布 / First build"  # 首次没有比较基线。
    if previous:
        changes = ("同一提交重新构建 / Rebuild" if previous == build.sha else
                   f"[上次构建以来的变更 / Changes since {previous[:12]}]({URL}/compare/{previous}...{build.sha})")
    return f"""**夜间测试版 / Experimental Nightly** · `{build.version}`

{build.branch} · [{build.sha}]({URL}/commit/{build.sha}) · {created} · [Actions #{build.run}]({URL}/actions/runs/{build.run}/attempts/{build.attempt})

| 平台 / OS | 架构 / CPU | 下载 / Download |
| --- | --- | --- |
""" + "\n".join(rows) + f"""

[SHA256SUMS]({link(build.sums)}) · [构建信息 / Build info]({link(build.info)}) · {changes}

测试版可能不稳定，请备份工程。macOS 仅临时签名，未经 Apple 公证。
Experimental builds may be unstable. Back up your work. macOS uses ad hoc signing without Apple notarization.

[稳定版 / Stable]({URL}/releases/latest) · [问题反馈 / Report an issue]({URL}/issues/new)
"""


class GitHub:
    """通过 gh 使用作业令牌，写请求结果未知时留给下次运行核对。"""

    def api(self, path, data=None, method="GET", file=None):
        """只重试读取，禁止无条件重试写入。"""
        url = f"repos/{REPO}/{path}"  # REST 仓库范围。
        args = ["gh", "api", "--method", method, url]  # 固定参数，避免 Shell 插值。
        if file:
            args[-1] = f"https://uploads.github.com/{url}?name={quote(file.name)}"
            args.extend(["--input", str(file), "-H", "Content-Type: application/octet-stream"])
        elif data is not None:
            args.extend(["--input", "-"])
        for delay in (0, 2, 5):  # 限制临时网络错误重试次数。
            time.sleep(delay)
            result = subprocess.run(args, input=json.dumps(data), text=True, capture_output=True, timeout=300)  # 请求结果。
            if result.returncode == 0:
                return json.loads(result.stdout or "null")
            if method != "GET":
                break
        raise RuntimeError(path + ": " + result.stderr[:300])

    def tag(self):
        """精确查找轻量标签，拒绝覆盖带注释或签名的标签。"""
        refs = self.api("git/matching-refs/tags/nightly")  # 可能含同前缀引用。
        for ref in refs:  # 候选标签。
            if ref["ref"] == "refs/tags/nightly":
                require(ref["object"]["type"] == "commit", "未知标签类型")
                return ref["object"]["sha"]
        return None

    def move(self, old, new):
        """用服务端比较旧值的租约移动唯一授权标签。"""
        auth = base64.b64encode(("x-access-token:" + os.environ["GH_TOKEN"]).encode()).decode()  # 仅传给子进程。
        env = dict(os.environ, GIT_CONFIG_COUNT="1", GIT_CONFIG_KEY_0="http.https://github.com/.extraheader",
                   GIT_CONFIG_VALUE_0="AUTHORIZATION: basic " + auth)  # 不落盘的 Git 认证。
        subprocess.run(["git", "push", "--force-with-lease=refs/tags/nightly:" + (old or ""),
                        URL + ".git", new + ":refs/tags/nightly"], env=env, check=True, timeout=90)

    def release(self):
        """同时检查草稿和公开记录，避免重复创建。"""
        found = []  # 所有同名记录。
        for page in range(1, 101):  # 逐页查询，超过边界时失败关闭。
            items = self.api(f"releases?per_page=100&page={page}")  # 当前分页。
            found.extend(item for item in items if item["tag_name"] == "nightly")
            if len(items) < 100:
                require(len(found) <= 1, "存在重复 nightly")
                return found[0] if found else None
        raise ValueError("发布列表超出分页上限")


def snapshot(build, files):
    """绑定构建、完整清单和服务端摘要。"""
    return {"build": asdict(build), "files": files}


def read_state(release):
    """只接受本工作流有权管理的预发布记录。"""
    require(release["name"] == TITLE and release["tag_name"] == "nightly"
            and release["author"]["login"] == BOT and release["prerelease"]
            and not release.get("immutable"), "拒绝接管未知或不可变 Release")
    text, marker, raw = release["body"].replace("\r\n", "\n").rpartition(MARK)  # 分离用户说明和恢复记录。
    require(marker and raw.endswith(" -->"), "缺少发布恢复记录")
    state = json.loads(raw[:-4])  # 当前批次、待切换批次与可回收批次。
    require(set(state) == {"current", "pending", "retired"} and (state["current"] or state["pending"]),
            "发布状态不完整")
    seen = set()  # 不允许清理记录与当前资产重名。
    for item in state.values():  # 逐批限制资产路径，禁止选择任意文件。
        if item:
            build = Build(**item["build"])  # 恢复时重新校验身份。
            # 保留旧八件套的恢复能力；签名清单与签名必须成对出现且属于同一代。
            base = set(build.packages() + [build.info, build.sums])
            name = f"update-{build.version}.json"
            require(set(item["files"]) in (base, base | {name, name + ".sig"}), "记录清单无效")
            require(seen.isdisjoint(item["files"]), "发布批次重名")
            seen.update(item["files"])
            asset_fingerprint(item["files"].items())
    require(bool(state["current"]) != release["draft"], "草稿状态不一致")
    if state["current"]:
        current = state["current"]  # 有待恢复批次时也验证原页面，禁止盲目清理。
        require("previous" in current and "created" in current, "当前发布记录缺失字段")
        require(text == notes(Build(**current["build"]), current["previous"], current["created"]),
                "下载表不完整")
    return text, state


def inventory(release, state, repair=False):
    """禁止删除未知资产或其他上传者的文件。"""
    allowed = {name for group in state.values() if group for name in group["files"]}  # 可管理的文件。
    assets = {a["name"]: a for a in release["assets"]}  # 远程资产索引。
    require(len(assets) == len(release["assets"]) and assets.keys() <= allowed, "存在未知资产")
    require(all(a["uploader"]["login"] == BOT for a in assets.values()), "未知上传者")
    for name, digest in (state["current"] or {}).get("files", {}).items():  # 保护线上版本。
        require(repair or assets.get(name, {}).get("digest") == digest, "现有夜间版资产损坏")
    return assets


def verify_public(api, release, state, repair=False):
    """从固定入口重建下载表，确认当前页面、版本、全部摘要和 Latest。"""
    public = api.api("releases/tags/nightly")  # 用户可见的预发布记录。
    _, actual = read_state(public)  # 服务端正文及恢复记录。
    current = state["current"]  # 切换完成后的目标版本。
    build = Build(**current["build"])  # 与待清理批次区分。
    require(public["id"] == release["id"] and actual == state, "页面切换未确认")
    require(api.tag() == build.sha, "公开标签与页面不匹配")
    require(api.api("releases/latest")["id"] != release["id"], "Latest 异常")
    inventory(public, state, repair)


def eligible(api, build, force, *, planning=False):
    """校验分支 HEAD、运行顺序和已有完整制品，重复运行默认跳过。"""
    head = api.api("git/ref/heads/" + build.branch)["object"]["sha"]  # 当前维护线提交。
    require(head == build.sha, "版本分支已前移，请发起新运行")
    release = api.release()  # 已发布页面或首次草稿。
    tag = api.tag()  # nightly 轻量标签的实际提交。
    if not release:
        # 只读令牌可能看不到草稿。串行发布必须再次检查，拒绝真正的孤立标签。
        require(planning or tag is None, "存在孤立标签，请核实所有权后人工恢复")
        return True
    _, state = read_state(release)  # 已登记批次。
    inventory(release, state, force and not state["retired"])
    records = [s["build"] for s in (state["current"], state["pending"]) if s]  # 有效标签目标。
    if release["draft"] and state["retired"]:
        records.append(state["retired"]["build"])
    require((release["draft"] and tag is None) or tag in [b["sha"] for b in records], "标签与发布记录不一致")
    require(all(b["run"] <= build.run for b in records), "不允许旧运行覆盖新版本")
    if state["pending"] or state["retired"]:
        return True
    verify_public(api, release, state, force)
    current = state["current"]["build"]  # 已验证的线上版本。
    return current["sha"] != build.sha or (force and current["run"] != build.run)


def publish(api, build, root, files, force=False):
    """先登记事务，再上传并回读摘要，最后切换标签和页面，验证后回收旧资产。"""
    if not eligible(api, build, force):
        return
    created = api.api(f"actions/runs/{build.run}/attempts/{build.attempt}")["run_started_at"]  # UTC 启动时间。
    target = snapshot(build, files)  # 本次已验收的批次。
    release = api.release()  # 当前发布快照。
    text = ""  # 首次草稿尚无下载链接。
    state = dict(current=None, pending=target, retired=None)  # 首次事务。
    if release:
        text, state = read_state(release)
    route = "releases"  # 首次创建草稿，后续使用同一 ID 编辑。
    if release:
        route += "/" + str(release["id"])

    def save():
        """以单次页面更新同时提交说明和恢复记录。"""
        nonlocal release, route
        payload = dict(name=TITLE, prerelease=True, make_latest="false", draft=not state["current"],
                       body=text + MARK + json.dumps(state, separators=(",", ":")) + " -->")  # 固定渠道属性。
        if not release:
            payload.update(tag_name="nightly", target_commitish=build.sha)
        release = api.api(route, payload, "PATCH" if release else "POST")
        route = "releases/" + str(release["id"])
        require(read_state(release) == (text, state), "发布状态写入失败")

    def refresh():
        """写操作后重新读取，不以客户端请求成功作为完整性证明。"""
        nonlocal release
        release = api.api(route)
        require(read_state(release) == (text, state), "发布记录被并发修改")
        return inventory(release, state, force and state["current"] != target and not state["retired"])

    def remove(group):
        """只删除登记过且已不再被下载表引用的资产。"""
        if group == state["retired"] and state["current"]:
            verify_public(api, release, state)
        assets = refresh()  # 删除前再次确认当前完整性。
        for name in group["files"]:  # 当前回收对象。
            if name in assets:
                api.api("releases/assets/" + str(assets[name]["id"]), method="DELETE")
        require(not set(group["files"]).intersection(refresh()), "回收未完成")

    # 首次先按租约建标，已有草稿仅在所有权核实后才允许修复。
    if not release:
        if api.tag() is None:
            api.move(None, state["pending"]["build"]["sha"])  # 先建标签再建草稿，防止 tag_name 被 GitHub 替换为 untagged-*
        save()
    if release["draft"] and api.tag() is None:
        api.move(None, state["pending"]["build"]["sha"])
    if release and state["retired"]:
        if release["draft"] and api.tag() != state["pending"]["build"]["sha"]:
            api.move(state["retired"]["build"]["sha"], state["pending"]["build"]["sha"])
        remove(state["retired"])
        state["retired"] = None
        save()
    previous = state["current"]  # 保留直到切换成功。
    old = previous["build"]["sha"] if previous else None  # 当前对外声明的提交。
    original_tag = api.tag()  # 首次草稿可能已在上次运行中创建。
    if release and state["pending"] and state["pending"] != target:
        # 中断后先恢复指向仍然完整的旧版本，再清除未发布的残留。
        pending = state["pending"]  # 已登记但尚未公开的批次。
        if old and api.tag() == pending["build"]["sha"] != old:
            api.move(pending["build"]["sha"], old)
        if previous:
            verify_public(api, release, state, force)
        remove(pending)
        state["pending"] = None
        if previous:
            save()
        elif original_tag != build.sha:
            # 草稿尚无下载者。先记录两个可接受的标签目标，再按租约切换。
            state.update(pending=target, retired=pending)
            save()
            api.move(original_tag, build.sha)
            state["retired"] = None
            save()
    if previous and old == build.sha and (not force or previous["build"]["run"] == build.run):
        verify_public(api, release, state)
        return
    require(not previous or set(previous["files"]).isdisjoint(files), "拒绝覆盖现有资产")
    state["pending"] = target
    save()
    assets = refresh()  # 已上传部分可复用。
    for name, digest in files.items():  # 已通过本地验证的单个资产。
        if name in assets and assets[name].get("digest") == digest:
            continue
        if name in assets:
            api.api("releases/assets/" + str(assets[name]["id"]), method="DELETE")
        result = api.api(route + "/assets", method="POST", file=root / name)  # 上传回执。
        require(result["name"] == name and result["digest"] == digest, "上传摘要不符")
    assets = refresh()
    require(all(assets[n]["digest"] == d for n, d in files.items()), "远端清单不符")
    require(api.api("git/ref/heads/" + build.branch)["object"]["sha"] == build.sha, "发布前分支已变化")
    if api.tag() != build.sha:
        require(old is not None, "草稿标签意外变化")
        api.move(old, build.sha)
    require(api.tag() == build.sha, "标签更新失败")
    target.update(previous=old, created=created)
    text = notes(build, old, created)
    state.update(current=target, retired=previous, pending=None)
    save()
    verify_public(api, release, state)
    if previous:
        remove(previous)
        state["retired"] = None
        save()
    verify_public(api, release, state)
    require(set(refresh()) == set(files) and api.tag() == build.sha, "最终验收失败")


def main(mode):
    """只允许指定仓库的默认分支调度，独立复核每次部署和来源。"""
    env = os.environ  # GitHub Actions 提供的运行上下文。
    require(env["GITHUB_REPOSITORY"].lower() == REPO.lower() and env["GITHUB_REF"] == "refs/heads/master"
            and env["GITHUB_EVENT_NAME"] in ("schedule", "workflow_dispatch"), "非授权运行")
    api = GitHub()  # 作业范围令牌。
    version = parse(env["NIGHTLY_VERSION"])  # 部分重跑沿用已成功的版本任务输出。
    build = Build(env["SOURCE_BRANCH"], env["SOURCE_SHA"], env["NIGHTLY_VERSION"],
                  int(env["GITHUB_RUN_ID"]), version.serial % 100)  # 原始制品身份。
    require(version.serial // 100 == int(env["GITHUB_RUN_NUMBER"])
            and build.attempt <= int(env["GITHUB_RUN_ATTEMPT"]), "制品序号不符")
    force = env.get("REBUILD") == "true" and env["GITHUB_EVENT_NAME"] == "workflow_dispatch"  # 手动重建。
    if mode == "plan":
        outputs(needed=str(eligible(api, build, force, planning=True)).lower())
        return
    root = Path(env["RUNNER_TEMP"]) / "packages"  # 与可信脚本分开的下载目录。
    files = prepare(build, root)  # 发布前重新计算校验和。
    fingerprint = asset_fingerprint(files.items())  # 绑定两次校验。
    target = Target("nightly", build.version, "nightly", build.sha, build.run * 100 + build.attempt)
    if mode == "verify":
        manifest.send(manifest.generate(target, root, int(time.time())), target)
        outputs(fingerprint=fingerprint)
        return
    require(mode == "publish" and fingerprint == env["EXPECTED"], "只读校验与发布输入不一致")
    # 写权限进程只读取 Git 对象中的版本文本，不执行目标分支的代码。
    source = subprocess.check_output(["git", "show", build.sha + ":VERSION.txt"], text=True).rstrip("\n")
    project = parse(source)  # 受信解析器独立复核源码声明。
    require(project.branch == build.branch and project.display == source
            and project.nightly(str(version.day), version.serial, build.sha[:12]).display == build.version,
            "发布来源与目标版本不一致")
    # 在任何远端写入之前复核签名和实测制品，签名元数据沿用原事务的租约及恢复保护。
    manifest.receive(target, env, root)
    signed = {name: digest for name, digest in local_assets(root) if not name.endswith(".sha256sum")}
    require(all(signed.get(name) == digest for name, digest in files.items()), "签名交接时制品发生变化")
    publish(api, build, root, signed, force)


if __name__ == "__main__":
    main(sys.argv[1])
