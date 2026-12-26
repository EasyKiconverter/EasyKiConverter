# Update Center and version switching

[简体中文](UPDATE_CHECKING.md) · [Architecture and state machine](../developer/ARCHITECTURE_en.md) · [Version rules](../developer/VERSIONING_en.md)

## Using Update Center

Open Update Center from the title bar or update notification. It loads recent versions in the app. For a verified release, choose **Download update** and then **Install and restart**. The app asks for confirmation before handing off installation.

This branch has no production trust anchors yet. On a channel with no configured keys or revocations, a matching official package with a unique URL, size and SHA-256 can be saved inside the app by explicit request. This checks file integrity only. Verify the publisher separately. Automatic downloads and installation remain disabled for these packages. Invalid or partial signed metadata cannot use this fallback. If no package matches your distribution or architecture, or the API is unavailable, use the [official releases page](https://github.com/EasyKiconverter/EasyKiConverter/releases). Development builds without a distribution marker cannot select a package automatically.

1. Open Update Center and check the current version, distribution and architecture. Choose a channel and check for updates. Manual checks bypass the startup interval. Under GitHub rate limiting, Stable can try the public release page with a cooldown of about a minute. Web results support manual selection only.
2. Select a recent version and inspect the notes, file name and size. The list shows up to five matching releases within the GitHub results. Changing channels leaves the installed app intact.
3. Download the upgrade, reinstall package or older release. You can close the dialog to continue in the background, pause, resume or cancel. After interruption refresh the same target. Resuming requires a matching transfer record and server validator. Changes may restart the download.
4. After verification, open the folder, defer installation, install and restart, or schedule installation after tasks finish or on exit. Save your work, close other instances and check the confirmation and system prompts. You can cancel before handoff commits. Restart applies to the application.
5. After relaunch, check the running version and outcome. Back up settings and work files separately before downgrading. Older versions may be unable to read newer data or use Update Center. Reinstallation, downgrade and channel switching require explicit selection and confirmation. System updaters may reject downgrades.

### Settings and channels

| Option | Behavior |
| --- | --- |
| Stable | Default channel for final release tags |
| Beta | Current publishing uses RC tags with fewer package types |
| Nightly | Rolling `nightly` tag with a consistent, completed build record in the release body. Typically only the current build is selectable |
| Check at startup | Off by default. The default interval is 24 hours. Ignoring a version affects notifications |
| Automatically download | Off by default. Only newer trusted candidates from the same channel qualify |
| Install on exit | Off by default. Requires a verified eligible target, available platform strategy and safe shutdown. OS authorization may still be required |

`ConfigService` persists preferences. Cached checks reduce requests and per-channel sequence records limit automatic downgrades. Cached data, web pages and download folders cannot grant installation trust. Stable and Beta track the highest verified semantic version and the highest sequence for that version. A later maintenance release cannot suppress a newer mainline version. Nightly uses its own monotonically increasing sequence.

```mermaid
flowchart TD
    A[Select release] --> B{Trusted manifest and matching package?}
    B -->|No| K{Manual download allowed and explicitly requested?}
    K -->|No| C[Release page or system updater]
    K -->|Yes| D
    B -->|Yes| D{Valid partial file and validator?}
    D -->|Yes| E[Request byte range]
    D -->|No| F[Start fresh]
    E -->|Changed representation| F
    E --> G[Stream to private staging]
    F --> G
    G -->|Pause| D
    G --> H{Length and SHA-256 match?}
    H -->|No| I[Discard invalid bytes]
    H -->|Yes| L{Trusted manifest?}
    L -->|Yes| J[Ready for install checks]
    L -->|No| M[Save only and verify publisher manually]
```

## Platform strategies and worker

These are implementation paths pending production signing and real platform acceptance. Listing a package in the manifest does not guarantee in-app installation.

| Distribution | Requirements and limits |
| --- | --- |
| Windows installer | A publisher-verified worker waits for app exit and invokes Inno Setup in the original directory. UAC may prompt. Repair can require manual installation |
| Windows portable | Validate ZIP contents and extraction paths, stage a writable copy and swap directories. Attempt to restore the old copy on health failure |
| Windows MSIX | Use system-managed updates |
| Linux AppImage | Identify the running image and check writability and filesystem exchange support. Attempt to swap back on health failure |
| Linux DEB / RPM | Check the package database and use `/usr/bin/pkcon` with PackageKit authorization subject to system policy |
| Linux Arch or unknown | Use distribution tools or the official release page |
| macOS | Optional Sparkle 2.11+ supplied through `EASYKI_SPARKLE_FRAMEWORK` after review. Requires a signed appcast, Developer ID, signed app and notarization. Sparkle checks the target independently, may download again and handles relaunch. Qt never directly replaces the app from a DMG. Install manually without this setup |

### Successful Windows handoff

`easyki-update-worker.exe` runs separately. The app checks tasks, starts a verified worker copy and backs up settings once the worker is ready. Private handles carry the handshake. Normal shutdown follows acknowledgement. The worker checks directory use, digests, version and publisher and restarts a fixed executable. On handshake timeout keep the original process running and review the log before retrying.

```mermaid
sequenceDiagram
    participant UI as EasyKiConverter
    participant W as easyki-update-worker
    participant OS as Windows
    participant N as Target app
    UI->>UI: Check tasks
    UI->>W: Start verified copy with private handles
    W->>W: Validate request and package
    W-->>UI: Ready
    UI->>UI: Recheck tasks and back up settings
    UI->>W: Commit
    W-->>UI: Acknowledge
    UI->>UI: Close normally
    W->>OS: Wait for parent exit and check conflicts
    W->>OS: Install or swap portable directory
    W->>N: Start fixed executable
    N-->>W: Report target health
    W->>W: Record outcome
```

## Recovery and logs

```mermaid
flowchart TD
    A[Failure or interruption] --> B{Files changed?}
    B -->|No| C[Keep original and retry after diagnosis]
    B -->|Possibly| D{Reversible swap available?}
    D -->|Yes| E[Attempt rollback]
    E -->|Confirmed| F[Verify original version and settings]
    E -->|Failed| G[Inspect log and repair manually]
    D -->|No or unknown| G
    G --> H[Check installed version before retry]
```

1. Retry later for rate limiting or network failures. Download again after a digest mismatch. Stop and check the source for signature, publisher or target mismatches. Wait for exports or validation to finish. Review system policy after authorization denial.
2. Open the upgrade log from Update Center. Windows uses `%LOCALAPPDATA%\EasyKiConverter\Updates\<installation-id>\update.log`. Linux uses `QStandardPaths::GenericDataLocation/easykiconverter-update-<id>/update.log`. On macOS check Console for application and Sparkle messages. Report original and target versions, architecture, phase and error code. Redact personal paths, temporary links and credentials.
3. If recovery is incomplete, keep transaction records, check whether the original app starts and reinstall a known working version from an official source if needed. Preparation saves `config.json` and `components.json` under `QStandardPaths::AppConfigLocation/update-backups/<transaction-id>/`. Back up current data first and restore selected compatible settings manually. System installers cannot guarantee automatic rollback. Snapshots cover only part of your data. The worker and snapshot share a transaction UUID. The final `transaction.json` records source and target versions and both file hashes. Cleanup retains the current terminal snapshot and two other recent terminal snapshots. Pending, unresolved, unmarked, modified or extra files are left for manual inspection. Notifications remember the last 32 transaction and result pairs. Linux waits for the worker’s final record after acknowledging startup.
4. If the entire Windows portable directory is missing, the normal upgrade entry point is unavailable. The worker requires a live parent application and a private handoff. It cannot recover the installation by being launched directly. Keep the sibling `<folder>.easyki-<transaction-id>.old` and `.new` directories, `portable.swap`, `transaction.txt` and the log. Do not merge directories or run executables from unverified backups. Extract a verified official portable build into a separate empty directory and recover only your own data after checking compatibility.

## Manifest and signature

`tools/python/update_manifest.py` defines `update-<full-version>.json` and its detached `.json.sig`. Sign the original canonical JSON bytes with sorted keys and no extra whitespace, up to 64 KiB. Encode the 64-byte Ed25519 signature with standard Base64 without a newline.

| Field | Validation |
| --- | --- |
| `schemaVersion` / `applicationId` | Integer 1 and `EasyKiConverter` |
| `channel` / `version` / `tag` / `commit` | `stable`, `beta` or `nightly`, unprefixed version, matching v or V tag or `nightly`, 40 lowercase hexadecimal commit characters |
| `issuedAt` / `expiresAt` | Unix seconds. Stable, Beta and Nightly expire after 90, 30 and 7 days respectively |
| `sequence` / `keyId` | Positive sequence generally computed as run ID times 100 plus attempt. Lowercase hexadecimal SHA-256 fingerprint of the raw public key |
| `assets` | Sorted by `name`. Each item also contains `platform`, `architecture`, `distribution`, `size` (1 byte through 1 GiB) and `sha256`. Unknown fields, duplicates and omissions are rejected |

`inventory()` enumerates both x86_64 and arm64. All channels include Windows portable and Linux AppImage. Stable and Nightly add macOS DMG. Stable adds Windows installer, MSIX and Linux DEB, RPM and Arch. Totals are 16, 4 and 6 for Stable, Beta and Nightly. Manifests cannot supply arbitrary URLs or commands.

## GitHub Actions publishing

```mermaid
flowchart TD
    A[Release or Nightly caller] --> B[Resolve tag and commit]
    B --> C[Build Windows packages and sign if enabled]
    B --> D[Package Linux and macOS]
    C --> E[Check artifact matrix]
    D --> E
    E --> F[Generate canonical manifest]
    F -->|Manual| K[Verify inventory and publish packages only]
    F -->|Signed| G[Sign in protected channel environment]
    G --> H[Verify signature and staged assets]
    H --> I[Publish packages and manifest pair]
    G -->|Missing credentials| J[Block publication]
```

1. Register distinct 32-byte Ed25519 public keys for each channel in reviewed `config/update-trust.json` as 64 lowercase hexadecimal characters. Register Windows signing certificate SHA-256 fingerprints in `publishers`. Trust is embedded at build time. Ship clients trusting both keys before rotating signatures. Add revoked public key fingerprints to `revoked` and redistribute the client. Older clients may need manual repair.
2. Follow the [Code signing policy](CODE_SIGNING_en.md) to configure protected environments and per-channel Ed25519 keys. Stable and Beta select SignPath when enabled. Nightly defaults to manual distribution. Only the optional PFX provider uses PFX credentials.
3. Before packaging, select the policy independently for Stable, Beta and Nightly from the reviewed trust file. A channel without registered keys uses ordinary publication (`manual`). Verify inventory and checksums, keep approvals and publish without update metadata. Do not request signing credentials. A registered channel requires active keys and a Windows publisher (`signed`). Missing credentials, revoked-only keys, malformed configuration and verification failures block signed publication. Never retry a failed signing job in manual mode.
4. Pin both the reusable workflow and `tooling_sha` in `nightly-release.yml` to the same reviewed full commit. Keep that commit reachable in repository history. Commit tooling changes first and update both references in a follow-up commit. Run `python tools/python/check_nightly_pin.py` locally. The Workflow Lint job checks both hashes and compares pinned file contents using full history.
5. On macOS configure `SUFeedURL` for the official `releases/latest/download/appcast.xml` and set `SUPublicEDKey`. Require signed feeds, bundle identity checks and verification before extraction. Disable independent framework checks and automatic installation. Publishers must also generate the signed feed and match the target URL and size to the manifest. The common manifest alone cannot provide this.

## Acceptance

Prepare the environment at repository root following the [testing guide](../developer/TESTING_GUIDE_en.md). On Windows use `.venv\Scripts\python.exe` and set `$env:QT_QPA_PLATFORM='offscreen'` in PowerShell before running ctest separately.

```sh
.venv/bin/python -m unittest discover -s tests/python -p 'test_*.py'
.venv/bin/python tools/python/build_project.py --test
QT_QPA_PLATFORM=offscreen ctest --test-dir build -R 'update|manifest|install|qml' --output-on-failure --no-tests=error
```

Automated checks should cover mock networking, altered or expired signatures, channel isolation, resume, busy tasks, cancellation, restart results and recovery. Review actual CTest entries and skips. Use isolated test keys and temporary directories.

For manual acceptance use trusted packages in restorable environments on each architecture. Exercise upgrade, reinstall, downgrade, channel switching, denied authorization, busy files, interruption and failed health checks. Record original and target versions, installation path, signing status, running version after restart, retained settings and logs. Mock workers, static review and successful builds cannot establish real installation success.
