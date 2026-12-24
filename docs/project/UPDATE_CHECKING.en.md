# Update Checking

## Current behavior

Two seconds after startup, the application checks for the latest GitHub stable Release only when startup checks are enabled. Startup checks are disabled by default and, when enabled, honor the 24-hour interval. The “Check for updates” action in the version dialog always performs a manual check and bypasses the interval. All requests use the project `NetworkClient` and `RequestProfiles::updateCheck()`.

```mermaid
stateDiagram-v2
    [*] --> NotChecked
    NotChecked --> Checking: Startup or manual check
    Checking --> UpdateAvailable: Stable Release is newer
    Checking --> UpToDate: Version is not newer
    Checking --> Failed: Network, rate limit, or validation failure
    Checking --> NotChecked: Request cancelled
    Failed --> Checking: Retry
    UpdateAvailable --> Ignored: Ignore or remind later
    Ignored --> UpdateAvailable: A newer version is found
```

## Local configuration and cache

Update checking reuses `ConfigService` and does not introduce a separate settings store. The persisted fields are:

- `updateAutoCheck`: whether startup checks are enabled; disabled by default.
- `updateCheckIntervalHours`: automatic check interval, 24 hours by default and limited to 1–168 hours.
- `updateLastCheckTime`: the most recent request start time.
- `updateLastSuccessfulCheckTime`: the most recent successfully validated Release time.
- `updateCachedRelease`: the most recent valid Release JSON.
- `updateIgnoredVersion`: the version explicitly ignored by the user.
- `updateRemindedVersion`: the version postponed by the user.

When the network fails, a valid local Release cache is applied first and the state is then reported as failed. This keeps cached update information available while the version dialog still reports the failed check. The failed state provides an "Open Release" action: it opens the cached Release page when available, otherwise it opens the official `releases/latest` page. Cache and ignore records are cleared when a newer version is found.

“Remind later” hides the current version and remains effective after restart. “Ignore this version” expresses a stronger preference and suppresses the current version until a newer version appears.

## Version and Release rules

Version comparison follows the basic SemVer rules and accepts `v3.1.13`, `3.1.13-beta.1`, `3.1.13-rc.1`, and versions with build metadata. Major, minor, and patch components are compared in order. A prerelease is lower than the stable version with the same base version; prerelease identifiers follow numeric and lexical ordering. Build metadata does not affect precedence. Invalid versions fail safely and never report a false update.

Only published stable Releases are accepted by default. Drafts, prereleases, and responses missing `tag_name`, `name`, a valid HTTPS `html_url`, or `assets` enter the failed state. The version dialog keeps a link to the Release page. When a matching package is available, the banner offers Download Update in the system browser.

When the GitHub API returns 403 or 429, both commands use the public releases page and avoid the limited API for 60 seconds. The latest check requires exactly one stable release explicitly marked Latest. History excludes prereleases and unrecognized headers. The fallback never extracts package URLs or digests from HTML. Version selection opens the release page. Unrecognized responses still report a failure.

Windows packaging generates `distribution.json` with the application, version, channel, architecture and distribution type. Stable installer and portable builds require one official asset matching the binary architecture and distribution. Missing or mismatched identities, invalid links, MSIX and Nightly builds fall back to the Release page. This file only selects a link and cannot authorize installation or prove authenticity.

Select **Recent stable versions** to load up to five distinct stable versions from the latest 30 releases. Drafts, prereleases, Nightly and unofficial pages are excluded. Selecting a version does not start a download. Use the download or release page button to upgrade, reinstall or downgrade manually. Back up user data first because older versions may not read newer settings. Selecting a version alone does not install it or change settings.

## User interface

The update Banner shows checking, update available, and failed states. When an update is available, users can open the Release page, postpone the notification, or ignore the version. Failed checks provide a retry action. The version dialog opened from the title-bar version contains the current version, check status, startup auto-check switch, and manual check button.

## Limitations

Select a version to see the release date, filename and size when available. Back up settings before downgrading. **Download older version** and **Download for reinstall** only save the package. Installation requires a separate confirmation. If only the release page is available, check the explanation below the button. For development builds without a distribution marker or when GitHub limits API requests, select the package on the release page.

The version list supports in-app downloads for stable Windows builds when distribution, architecture, filename, official URL, size (up to 1 GiB) and GitHub SHA-256 metadata match. Cancel and restart a download at any time. Closing the dialog leaves the transfer running. After verification, select **Open folder** to view the file in a separate subfolder of Downloads. Missing metadata falls back to manual browser downloads.

SHA-256 checks the file against the release record. It does not independently verify the publisher. Check the publisher in the Windows prompt and cancel if unsure. Partial downloads cannot be resumed.

## Switching versions with the Windows installer

After download verification, select **Install and restart**, check the target version, save your work and back up settings. **Confirm exit and install** checks for active preload, export and component validation tasks. Retry when these finish. Portable packages and browser downloads still require manual installation.

The helper waits for the app to exit, verifies the package digest again and requests Windows approval to run Inno Setup in the original directory. It restarts the app only after setup succeeds and the installed executable matches the target version. It does not reboot Windows. If approval is cancelled, installation fails or the version differs, check the installed files and downloaded package. Reinstall manually if necessary. There is no automatic rollback or settings recovery. Older versions without the updater may require a manual upgrade.
