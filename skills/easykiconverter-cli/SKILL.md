---
name: easykiconverter-cli
description: Query EasyKiConverter export capabilities, preflight a BOM, export components, and inspect machine-readable results.
---

# EasyKiConverter CLI

Use an installed `easykiconverter` executable. Query `easykiconverter capabilities --json` first and choose an available target and options supported by that target. Experimental entries do not establish target-application compatibility.

Run `easykiconverter convert bom -i BOM.xlsx -o OUTPUT --target-format kicad --dry-run --json` to validate local input and inspect planned paths without creating files or making network requests. Check the output directory and overwrite policy before executing.

Run `easykiconverter convert bom -i BOM.xlsx -o OUTPUT --target-format kicad --3d-model --json > result.json`. Standard error contains diagnostics. Inspect the exit code, overall status, and each component's output status, `reason_code`, `retryable`, and paths. A `no_model_uuid` skip is not a download failure. Add `--require 3d` only when every component must have a 3D model.

Retry only entries explicitly marked retryable. First inspect the target's write modes: some targets rebuild a whole library, so retrying individual entries can replace other results. See the installed CLI documentation for exit codes and options.
