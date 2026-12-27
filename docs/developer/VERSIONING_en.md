# Versioning and releases

[中文](VERSIONING.md)

Starting with 3.2, X.Y marks a feature release and X.Y.Z a maintenance release. RC freezes ordinary features. Nightly is for testing. The application checks only for stable updates by default.

## Versions and lifecycle

The 3.1.x series uses full version branch names, including `v3.1.16`. Leave existing tags and releases intact. We adopt the Linux merge window and candidate phase without a fixed cadence or LTS commitment. Features, architectural work and new formats enter during the window. A maintainer freeze or rc1 closes it to ordinary features. Only blockers, regressions, security and necessary compatibility fixes enter RC. After release, accept only bug, security, stability and necessary compatibility fixes. New features move to the next series.

```mermaid
flowchart LR
    A["3.1.16"] --> B["3.2-dev.20261212"]
    B --> C["3.2-rc1"]
    C --> D["3.2-rc10"]
    D --> E["3.2"]
    E --> F["3.2.1"]
    E --> G["3.3-dev.20270101"]
    F -.->|cherry-pick -x| G
```

Numeric order `3.1.16 < 3.2-dev.20261212 < 3.2-rc1 < 3.2-rc2 < 3.2-rc10 < 3.2 < 3.2.1 < 3.2.10 < 3.3 < 4.0`.

v3.2, 3.2 and 3.2.0 compare equal. Publish only v3.2. Use UTC dates and increasing numeric daily builds. Ignore +git metadata in comparisons. Components are bounded by 65535 and serials by 1 through 2147483647. Leading zeros and invalid dates fail. Legacy beta.1 and rc.1 are read-only. Ignore and reminder settings match equivalent versions. Checks retain GitHub Releases, caching and rate limits. See [Update Center](../project/UPDATE_CHECKING.en.md) for installation requirements and manual fallback.

## Branches and forward ports

master holds official releases. Check the maintainer plan, target VERSION.txt and freeze announcements. v3.2 carries development then maintenance, v3.3 the next window. Use one topic branch per issue and return the PR to its base. Examples include feat/format-v3.3, refactor/core-v3.3, fix/cache-v3.2 and docs/help-v3.3. Fix the oldest affected line first. Use git log --cherry or patch IDs to detect existing fixes. Forward-port with cherry-pick -x, resolve conflicts, retest and link the original PR. Obtain authorization for remote actions and feature merges to master. Disambiguate refs/heads/v3.2 and refs/tags/v3.2.

## Commands and builds

CMake configuration requires Python 3.8 or later. CI uses 3.12. The root VERSION.txt file is authoritative. The QML module has its own API version.

```bash
python tools/python/manage_version.py --check
python tools/python/manage_version.py --show 3.2-rc10 --json
python tools/python/manage_version.py --compare 3.2-rc2 3.2-rc10
python tools/python/manage_version.py --next feature
python tools/python/manage_version.py --next patch
python tools/python/manage_version.py --next rc
python tools/python/manage_version.py --nightly 20261212 --build 2 --sha abc1234
python tools/python/manage_version.py 3.2 --dry-run --json
```

Remove --dry-run on the topic branch to synchronize VERSION.txt, vcpkg.json, MkDocs and Doxygen. Stable versions also update AppxManifest and AppStream while keeping history. Changes are planned before replacement and rolled back on exceptions. After power loss check git diff and --check. CI supplies VERSION_FROM_CI. CLI, logs and title bar share the generated header.

## Release history range

Use a complete Git history and consider only lower canonical versions reachable from the target commit. Feature releases select the highest stable version. Maintenance releases prefer a stable version in their own series. Candidates prefer the preceding RC in the same series and fall back to stable for the first RC. With no suitable tag, include all reachable history. Use full refs for annotated and lightweight tags, ignoring creation time.

For example, `v3.2-rc10` can follow `v3.2-rc2`, while `v3.2` skips both RCs and starts after `v3.1.16`. GitHub changes and contributors share a range excluding merges. Inspect an existing tag with `TAG_NAME=v3.2 python3 tools/python/release_policy.py range`. During preparation, `--generate-release-notes` ends at HEAD without requiring an early tag.

## Version files and Linux artifacts

Synchronization preserves original LF and CRLF endings, permissions and historical entries. New AppStream lines follow the release list. Feature and maintenance releases update tags only in project screenshot elements and check local images, the latest release and the MSIX identity version. Dev and RC builds retain stable screenshots. Distribution preparation also compares image contents with the source archive.

When using `--package-version`, pass a separate directory with `-b`. The default `build/` directory is reserved for regular builds. Regular configuration clears the cached package version and resets the accompanying `/usr` install prefix.

The first `bash tools/linux/build-packages.sh all` uses a dedicated build directory. To check an existing AppDir, substitute the intended version below. The verifier checks the full version, commit, ELF architecture, configuration and binary digest in `easykiconverter-build.json`, plus local worktree contents for local builds. The program must print its exact version including any RC number and build metadata and exit successfully within 10 seconds. On missing or mismatched records, inspect and move the old AppDir aside before rebuilding. Never attest an unknown binary. CI records provenance before upload and verifies it after restoring execute permissions on download. This reuse guard does not replace signing.

```bash
python3 tools/python/manage_version.py --check --json
python3 tools/python/manage_version.py 3.2 --dry-run --json
python3 tools/python/verify_appdir.py verify build/EasyKiConverter.AppDir 3.1.16 "$(uname -m)"
python3 -m unittest discover -s tests/python -p 'test_version*.py'
```

## Platform mapping

A dash prohibits upgradeable packages. Windows resource numbers append zero to CMake components, while product strings preserve the display version. MSIX reserves the last field for the Store. Both macOS bundle fields use three numbers. DEB, RPM and Arch keep the stable text and increment package revisions separately.

| VERSION.txt | Tag | Branch | CMake | MSIX | macOS | DEB / RPM / Arch |
| --- | --- | --- | --- | --- | --- | --- |
| 3.1.16 | v3.1.16 | v3.1.16 | 3.1.16 | 3.1.16.0 | 3.1.16 | 3.1.16 |
| 3.2-dev.20261212 | — | v3.2 | 3.2.0 | — | — | — |
| 3.2-rc1 | v3.2-rc1 | v3.2 | 3.2.0 | — | — | — |
| 3.2 | v3.2 | v3.2 | 3.2.0 | 3.2.0.0 | 3.2.0 | 3.2 |
| 3.2.1 | v3.2.1 | v3.2 | 3.2.1 | 3.2.1.0 | 3.2.1 | 3.2.1 |

Package suffix ordering differs and MSIX has no same-series slot before 3.2.0.0. RC provides Linux AppImage and Windows portable ZIP. Nightly also provides macOS ARM64 and Intel DMGs with a separate bundle name and identifier; the app bundles are ad-hoc signed and ship without notarization. The Nightly GUI and CLI use a separate Qt application name to isolate their default configuration, application data and component cache directories. Native installers and store packages are restricted to stable releases. Filenames include the full version and commit.

### Rolling Nightly

Deploy the master entry with a reviewed full workflow SHA. Only `nightly-version.yml` selects the source branch (`refs/heads/v3.1.16`). The UTC date, run number × 100 + attempt (1–99) and short SHA form `3.1.16-dev.20261216.101+git.abcdef123456`. This sorts between 3.1.15 and 3.1.16. Keep VERSION.txt unchanged. A full rerun restores the SHA for 30 days. Partial retries reuse the successful version job and its seven-day artifacts.

Only the dedicated `nightly` tag may move. One pre-release serves all six packages. Nightly never enters Latest, version history, native packages or stores. The total downloads badge includes pre-release assets while they exist. See [build and recovery](BUILD_en.md#nightly).

## Release checklist and recovery

1. Confirm authorization, freeze status and target SHA. Check issue #210, other P0/P1 risks, changelog, update prompts, version consistency, all platform CI, real upgrade tests and a Required reviewer on release-approval.
2. RC comes from its series branch. Stable tags may come from that branch or master. Inspect remote tags, drafts, releases and pending runs. With approval create an annotated tag on the final commit. A normal credential push triggers the workflow. Do not dispatch again. If GITHUB_TOKEN suppresses the event, obtain separate authorization, confirm default branch registration, then dispatch at the tag ref with identical tag_name and full target_sha. Verify head_sha.
3. Review the draft, notes, architectures, per-file checksums and SHA256SUMS. Approval rechecks commit and asset digests. RC is a Pre-release and never Latest. Older maintenance lines cannot displace newer stable releases.
4. Retain logs and drafts on failure. Compare peeled commits for existing tags. Never move, overwrite or recreate tags. Stop if published. Wait for active or pending runs. A new pending run may replace another. Once idle, prefer an authorized rerun of failed jobs. Use one retry route at a time. Stop on digest or target mismatches.

### Preflight and draft-only releases

For a version branch PR to master in this repository, verify the merge commit's builds, tests and 16 Linux, Windows and macOS packages. Preflight has read-only permissions. It creates no tags or releases. Publish only artifacts rebuilt from the release tag.

To stage a draft only, include `[draft-only]` on the first line of the authorized annotated tag message. A tag push then skips publication after uploading the validated draft. Missing required reviewers or unreadable protection rules also leave a draft. For a later publication, obtain separate authorization, configure required reviewers and dispatch from the same tag ref with the full SHA. Review the rebuilt draft and digests again.

## Stable distribution and verification

After publication, generate a new directory using the verified full SHA and GitHub tag archive. Verify the actual AUR remote and maintainer identity. Review changes, run makepkg --printsrcinfo, makepkg --verifysource and a clean build. Start pkgrel at 1 and increment --pkgrel for packaging revisions. Always verify SHA256. Pushing requires separate authorization.

```bash
python tools/python/manage_version.py --distribution build/distribution --archive "$ARCHIVE" --sha "$SHA" --json
```

The archive must include the Git commit marker, VERSION.txt and AppStream. Apply the URL, tag and commit from flathub-source.json to the application source in the separate Flathub manifest. Preserve dependency pins, run flatpak-builder and lint, verify identity and obtain authorization before opening a PR. The local.yml manifest keeps its directory source. Linux simulations do not certify Windows, macOS, stores or remote approval.

[Linux](https://docs.kernel.org/process/2.Process.html) · [MSIX](https://learn.microsoft.com/en-us/windows/apps/publish/publish-your-app/app-package-requirements) · [Apple](https://developer.apple.com/documentation/bundleresources/information-property-list/cfbundleversion) · [Debian](https://www.debian.org/doc/debian-policy/ch-controlfields.html) · [RPM](https://rpm.org/docs/latest/man/rpm-version.7) · [Arch](https://man.archlinux.org/man/vercmp.8) · [GitHub](https://docs.github.com/en/actions/concepts/security/github_token)
