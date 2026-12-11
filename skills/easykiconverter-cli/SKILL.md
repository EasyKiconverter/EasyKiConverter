---
name: easykiconverter-cli
description: Query EasyKiConverter export capabilities, preflight a BOM, export components, and inspect machine-readable results.
---

# EasyKiConverter CLI

Use an installed `easykiconverter` executable. Query `easykiconverter capabilities --json` first and choose an available target and options supported by that target. Experimental entries do not establish target-application compatibility.

Run `easykiconverter convert bom -i BOM.xlsx -o OUTPUT --target-format kicad --dry-run --json` to validate local input and inspect planned paths without creating files or making network requests. Check the output directory and overwrite policy before executing.

Run `easykiconverter convert bom -i BOM.xlsx -o OUTPUT --target-format kicad --3d-model --json > result.json`. Standard error contains diagnostics. Inspect the exit code, overall status, and each component's output status, `reason_code`, `retryable`, and paths. A `no_model_uuid` skip is not a download failure. Add `--require 3d` only when every component must have a 3D model.

Retry only entries explicitly marked retryable. First inspect the target's write modes: some targets rebuild a whole library, so retrying individual entries can replace other results. See the installed CLI documentation for exit codes and options.

For a streamed batch, pipe one UTF-8 ID per line into `convert batch -i -`. Use `--dry-run --json` first and inspect `input_diagnostics`; `--strict-input` fails before export when an invalid entry is found. Each invocation consumes its own input stream, so provide the list again for execution.

After exporting, run `easykiconverter retry-plan --from-report result.json --json` and inspect `retry_items`, `existing_outputs`, `strategy`, and `in_place_safe`. The current planner does not declare an in-place retry safe; use a separate output directory after reviewing the plan. A report with no retryable items can still describe a failed or skipped export.

For example, with `jq` installed, save the three stages and extract component IDs with at least one retryable result:

```sh
easykiconverter capabilities --json > capabilities.json
easykiconverter convert bom -i BOM.xlsx -o OUTPUT --target-format kicad --3d-model --dry-run --json > plan.json
easykiconverter convert bom -i BOM.xlsx -o OUTPUT --target-format kicad --3d-model --json > result.json
status=$?
printf 'Export exit code: %s\n' "$status" >&2
jq -r '.components | to_entries[] | select([.value[] | objects | select(.retryable == true)] | length > 0) | .key' result.json > retry.txt
```

Inspect `status`, `result.json`, and `retry.txt` before retrying. An empty retry list does not mean every export succeeded: offline cache misses and missing models, for example, are not automatically retryable. For targets that rebuild an entire library, choose a separate output directory or explicitly plan a complete rebuild so that earlier results are not inadvertently replaced.
