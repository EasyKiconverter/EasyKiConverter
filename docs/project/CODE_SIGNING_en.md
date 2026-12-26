# Code signing policy

[中文](CODE_SIGNING.md) · [Update Center](UPDATE_CHECKING.en.md) · [Privacy policy](../user/PRIVACY_POLICY_en.md)

## Current status

EasyKiConverter is a GPL-3.0 open source project. Production signing is disabled and SignPath Foundation approval is pending. Check each release for its actual signing status. Without trusted signatures, users can manually save eligible packages and check the publisher independently. The updater will not execute them.

## Release paths

| Channel | Provider when enabled | Approval and restrictions |
| --- | --- | --- |
| Stable | SignPath and a dedicated Ed25519 key | Stable tags. Approve application and worker signatures separately from the final installer |
| Beta | SignPath and a dedicated Ed25519 key | RC tags. Only project-owned executables are submitted |
| Nightly | Manual distribution | Unattended builds use neither Foundation signing nor automatic installation |

`config/windows-signing.json` selects the provider. Signing requires both channel keys and a trusted Windows publisher in `config/update-trust.json`. Selecting a provider alone cannot enable automatic updates. Revoking all registered keys, missing publishers, signing errors or approval timeouts block signed publication. Retain trust checks when troubleshooting.

## Application and responsibilities

1. Check dependency licenses, build provenance, release history and privacy disclosures against the [SignPath terms](https://signpath.org/terms). Confirm all team members use MFA on GitHub and SignPath.
2. Confirm and publish the names or team links for committers, reviewers and signing approvers. External contributions require team review and each signing request requires manual approval. Membership and authorization remain unconfirmed.
3. Submit the repository, build workflows, existing releases and policy via the [Foundation application](https://signpath.org/apply). Add the required attribution and verified roles after approval. Do not claim sponsorship in advance.
4. Configure build provenance following the [GitHub integration guide](https://docs.signpath.io/trusted-build-systems/github). Both artifact configurations receive ZIPs from GitHub Actions. Configure `easyki-payload` for only `easykiconverter.exe`, `easyki-update-worker.exe` and `easyki-log-worker.exe`. Restrict `easyki-installer` to the current release installer. Enforce product name EasyKiConverter and matching product versions. Exclude third-party DLLs from signing.

## Environments and keys

In Settings → Environments restrict deployment tags and configure reviewers for each enabled channel. Protect the branches and workflows that produce tags. Keep secrets out of chat, command arguments, source, artifacts and logs.

| Environment | Configuration |
| --- | --- |
| `windows-sign-stable`, `windows-sign-beta` | Secret `SIGNPATH_API_TOKEN` with submitter permissions only. Set variables `SIGNPATH_ORGANIZATION_ID`, `SIGNPATH_PROJECT_SLUG` and `SIGNPATH_POLICY_SLUG` from the approved project |
| `update-stable`, `update-beta` | Separate `UPDATE_SIGNING_KEY` secrets containing standard Base64 of a 32-byte Ed25519 seed |
| `release-approval` | Required reviewers. Without them publication stops at the draft |

Use `WINDOWS_SIGNING_PFX` and `WINDOWS_SIGNING_PASSWORD` only after a reviewed switch to `pfx`. Manual Nightly distribution requires no signing credentials. Keep test keys out of production trust.

### Manage update keys from a controlled terminal

Run from the repository root with the project test dependency cryptography installed. Prepare an encrypted directory outside the project accessible only to the key custodian. Use separate files and strong passphrases for each channel.

```powershell
$python = ".venv\Scripts\python.exe"
$key = "D:\PrivateKeys\easyki-stable.pem"
& $python tools/python/manage_update_keys.py generate stable $key
& $python tools/python/manage_update_keys.py public stable $key
```

The tool exclusively creates an encrypted PKCS#8 file and prints its public key and fingerprint. Store the backup and passphrase separately. Check that the backup opens on an independent device. Verify the leaf signing certificate SHA-256 independently. In a reviewed change register `publicKey` under the appropriate channel and the certificate fingerprint under `publishers`, each as 64 lowercase hexadecimal characters. Synchronize the Nightly pins. Do not trigger tag publication until credentials are ready.

```powershell
& $python tools/python/manage_update_keys.py check stable $key
```

Only authorized maintainers should run `upload stable` with the same file path. This requests the exact environment name and uses gh standard input to replace the environment secret in `EasyKiconverter/EasyKiConverter`. Verify the account and environment protections first. The tool does not create environments or approval rules.

Ship clients trusting old and new keys and publishers before changing signers. For revocation add the public key's `keyId` or certificate SHA-256 to `revoked` and redistribute the client. Existing clients cannot establish trust using network-provided keys. Initial enrollment or emergency rotation may require a manual installation.

## Acceptance

Require exactly the expected files in the signed output. Verify product metadata, system signature, timestamp and publisher fingerprint before rebuilding the portable inventory or packaging the installer. Generate update manifests from final package digests. Validate real signatures, downloads, UAC denial, upgrades, rollback and healthy restarts before production rollout. Offline simulations and workflow linting cannot establish end-to-end readiness.
