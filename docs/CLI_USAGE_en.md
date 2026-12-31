# CLI Mode Usage

EasyKiConverter supports command-line mode, allowing conversion operations without opening the GUI.

## Subcommands

```bash
# Convert BOM file
easykiconverter convert bom -i <bom_file> -o <output_dir> [options]

# Convert single component
easykiconverter convert component -c <lcsc_id> -o <output_dir> [options]

# Batch conversion
easykiconverter convert batch -i <component_list_file> -o <output_dir> [options]

# Local libraries, repeat -i for multiple inputs
easykiconverter convert library -i <file_or_pretty_dir> -o <output_dir> --target-format <id> [options]
```

## Local library conversion

Use `convert library` for standalone symbols, footprints or explicitly linked devices. GUI and CLI share the conversion plan. Check the [input and target matrix](developer/LIBRARY_CONVERSION_en.md) before mixing libraries. In the GUI, select the input files or footprint directory, review diagnostics and select entries. Enable models only when needed. Matching symbol and footprint names alone do not create a device.

```bash
easykiconverter convert library -i Device.kicad_sym -i Parts.pretty -o ./out --target-format kicad --3d-model --3d-model-format both --dry-run --json
easykiconverter convert library -i Device.kicad_sym -i Parts.pretty -o ./out --target-format kicad --3d-model --3d-model-format both --json --json-report ./result.json
```

The first command parses inputs without writing output. Check `known_paths`, `diagnostics` and `renames`. A plan cannot guarantee later filesystem or writer success. The second command reads the files again and requests local WRL and STEP files. Missing resources are not downloaded. Local model support is defined by `targets[].library.model_mode`, independently of online export.

- `input_file_count` counts input paths and `expanded_file_count` counts files after expanding directories. `imported_count` counts selected tasks. `component_count` counts linked devices and `model_count` counts selected placements, including repeated placements.
- Use `entries[].task_id` and `entries[].products` to distinguish generated and reused paths and inspect diagnostics. `entry_success_count`, `entry_failed_count`, `entry_skipped_count` and `entry_unfinished_count` count entries. A partially failed entry counts as failed. Legacy `success_count` and `failed_count` count stage results. Library paths can be shared.
- With `--json`, partial success returns 3 and total export failure returns 4. One `--timeout` budget covers import and all stages. Cancellation (130) and timeout (124) stop subsequent work. An in-flight blocking call or commit may finish before return. Inspect committed paths before retrying.

## Common Arguments

| Argument | Short | Description | Default |
|----------|-------|-------------|---------|
| `--input` | `-i` | Input file path | - |
| `--output` | `-o` | Output directory path | - |
| `--lib-name` | | Export library name | EasyKiConverter |
| `--component` | `-c` | LCSC component ID | - |
| `--target-format` | | Target format (kicad/altium/xpedition/allegro/pads/eagle/pcad/cadstar/orcad/librepcb/horizon) | kicad |
| `--symbol` | | Export symbol library | true |
| `--footprint` | | Export footprint library | true |
| `--no-symbol` | | Disable symbol library export | false |
| `--no-footprint` | | Disable footprint library export | false |
| `--json-report` | | Write per-component output status outside the export directory; respects `--no-overwrite` | - |
| `--timeout` | | Total export time limit in seconds; 0 disables the total limit | 0 |
| `--3d-model` | | Export 3D models (default WRL format) | false |
| `--3d-model-format` | | 3D model format (wrl/step/both) | wrl |
| `--datasheet` | | Export datasheets | false |
| `--preview` | | Export preview images | false |
| `--3d-path-mode` | | 3D model path mode (relative/absolute) | relative |
| `--symbol-description` | | Symbol library description text | - |
| `--footprint-description` | | Footprint library description text | - |
| `--weak-network` | | Weak network mode (double timeout, more retries, lower concurrency) | false |
| `--update-mode` | | Update mode (only export missing or changed files) | false |
| `--no-overwrite` | | Do not overwrite existing files | false |
| `--cache-dir` | | Set disk cache directory | Cache directory from config |
| `--cache-size-mb` | | Set disk cache size limit (MB) | Cache size limit from config |
| `--progress` | | Show progress bar | false |
| `--quiet` | `-q` | Quiet mode | false |
| `--debug` | `-d` | Debug mode (generate detailed reports) | false |
| `--completion` | | Generate shell completion script | - |

The JSON report records per-component output status, errors, and cache/reuse flags. `path` is `null` when the export stage does not provide a final path. A missing model UUID is reported as `reason: "no_model_uuid"`. The report is written atomically.

## Default Export Options

CLI mode exports the following by default:
- Symbol library (Symbol)
- Footprint library (Footprint)

**Note**:
- 3D models, preview images, and datasheets are not exported by default
- Use `--3d-model` when needed; KiCad defaults to WRL, while Altium automatically converges to STEP and embeds it in PcbLib
- Altium overwrites libraries by default. Use `--no-overwrite` to append new components to existing SchLib and PcbLib files. Existing same-name components are retained. Altium does not support `--update-mode`.
- Xpedition exports symbol and footprint ZIP packages and can emit standalone WRL/STEP model files through the independent stage; native Xpedition 3D associations are not written
- PADS currently exports ASCII Schematic Decal symbols, Part Type device associations, and PCB Decal footprints; `--3d-model` emits WRL/STEP files through the independent model stage, while update, append, and retry modes are rejected
- Eagle exports XML `.lbr` libraries containing symbols, packages, DeviceSets, and pin-to-pad connections; `--3d-model` emits WRL/STEP files through the independent model stage but does not fabricate managed `package3d` associations, while update, append, and retry modes are rejected
- P-CAD export includes a separate ASCII schematic library (`_PCAD_SCH.lia`), PCB Library (`.lia`), and independent WRL/STEP model stage. Complex schematic primitives, update, append, and retry modes are rejected with diagnostics
- CADSTAR currently exports a UTF-8 ASCII `.lib` containing Component, Package, Pad, and Part associations in complete mode; 3D models are emitted by the independent stage without unverified CADSTAR private model links, and update, append, and retry modes are rejected
- Use `--datasheet` when datasheets are needed
- Normal mode does not generate detailed reports; only in debug mode (`--debug`)

## Cache Configuration

CLI mode reuses the same component disk cache as GUI. You can override the cache directory and size limit for the current run:

```bash
easykiconverter convert component -c C12345 -o ./output \
  --cache-dir /tmp/easykiconverter-cache \
  --cache-size-mb 2048
```

Notes:
- `--cache-dir` specifies the cache root directory for this run; it must be empty or contain an EasyKiConverter ownership marker. Roots, the user home directory, and symbolic-link directories are rejected.
- Valid range for `--cache-size-mb` is `1` to `1048576`
- In the GUI, the path is validated and verified entries are migrated only after editing is complete; conflicts or migration failures preserve the source and keep the previous configuration.
- 3D model cache is stored in the `model3d` subdirectory of the cache directory, excluded from LRU eviction by default to avoid frequent re-downloading of large files
- Clear-cache only moves verified entries to the system trash; unknown content and entries that fail trash operations are preserved, with no permanent-delete fallback.

## Shell Completion

EasyKiConverter supports shell completion for bash, zsh, and fish.

### Bash Completion

```bash
# Temporary (current session)
eval "$(easykiconverter --completion bash)"

# Permanent
easykiconverter --completion bash >> ~/.bash_completion
echo 'source ~/.bash_completion' >> ~/.bashrc
```

### Zsh Completion

```bash
# Temporary (current session)
eval "$(easykiconverter --completion zsh)"

# Permanent
mkdir -p ~/.zsh
easykiconverter --completion zsh > ~/.zsh/_easykiconverter
echo 'fpath=(~/.zsh $fpath)' >> ~/.zshrc
echo 'autoload -Uz compinit && compinit' >> ~/.zshrc
```

### Fish Completion

```bash
# Permanent
easykiconverter --completion fish > ~/.config/fish/completions/easykiconverter.fish
```

### Completion Features

- Argument option completion: auto-completes `--help`, `--input`, `--output`, etc.
- Subcommand completion: auto-completes `convert`, `bom`, `component`, `batch`, etc.
- File completion: after entering `-i`, auto-completes `.xlsx`, `.csv`, etc.
- Directory completion: after entering `-o`, auto-completes directory paths
- **Dynamic LCSC ID completion**: after entering `-c`, auto-completes cached component IDs

## Usage Examples

```bash
# Default export (symbol + footprint library)
easykiconverter convert bom -i my_project.xlsx -o ./kicad_libs

# Export KiCad symbol, footprint, and 3D models (default WRL format)
easykiconverter convert bom -i my_project.xlsx -o ./output --3d-model

# Export Altium SchLib/PcbLib (3D models are embedded as STEP)
easykiconverter convert bom -i my_project.xlsx -o ./output --target-format altium --3d-model

# Export everything including preview images
easykiconverter convert bom -i my_project.xlsx -o ./output --3d-model --preview

# Debug mode (generate detailed report)
easykiconverter convert bom -i my_project.xlsx -o ./output --debug

# With progress bar
easykiconverter convert bom -i bom.xlsx -o ./output --progress

# Custom cache directory with 2GB disk cache limit
easykiconverter convert component -c C12345 -o ./output --cache-dir /tmp/ekc-cache --cache-size-mb 2048

# Convert single component
easykiconverter convert component -c C12345 -o ./output

# Batch conversion
easykiconverter convert batch -i components.txt -o ./output

# Library conversion: KiCad .kicad_sym -> Altium SchLib
easykiconverter convert library -i device.kicad_sym -o ./output --target-format altium

# Multiple input symbol libraries
easykiconverter convert library -i a.kicad_sym -i b.kicad_sym -o ./output --target-format kicad

# Export STEP format 3D models
easykiconverter convert bom -i my_project.xlsx -o ./output --3d-model --3d-model-format step

# Export datasheets
easykiconverter convert bom -i my_project.xlsx -o ./output --datasheet

# Use absolute paths for 3D model references
easykiconverter convert bom -i my_project.xlsx -o ./output --3d-model --3d-path-mode absolute

# Do not overwrite existing files
easykiconverter convert bom -i my_project.xlsx -o ./output --no-overwrite

# Only export missing or changed files (update mode)
easykiconverter convert bom -i my_project.xlsx -o ./output --update-mode

# Weak network mode (double timeout, more retries, lower concurrency)
easykiconverter convert bom -i my_project.xlsx -o ./output --weak-network

# Specify library description text
easykiconverter convert bom -i my_project.xlsx -o ./output --symbol-description "My Symbol Lib" --footprint-description "My Footprint Lib"

# Specify library name
easykiconverter convert bom -i my_project.xlsx -o ./output --lib-name my_lib
```

## Architecture

The CLI module uses a loosely coupled design with the following components:

- `CommandLineParser` - Command-line argument parser
- `CliContext` - CLI context holding shared state
- `CliPrinter` - CLI output utility
- `FileReader` - File reading utility
- `BaseConverter` - Base converter class
- `BomConverter` - BOM file converter
- `ComponentConverter` - Single component converter
- `BatchConverter` - Batch converter
- `CliConverter` - Main coordinator
- `CompletionGenerator` - Shell completion script generator

## Machine calls and local preflight

Use `easykiconverter capabilities --json` to inspect stable target IDs, output types, model formats, and write modes. An `experimental` target has an exporter entry point; it does not imply validation in the target EDA application.

```bash
easykiconverter capabilities --json
easykiconverter convert bom -i bom.xlsx -o ./output --dry-run --json
easykiconverter convert bom -i bom.xlsx -o ./output --3d-model --json > result.json
```

Preflight reads local inputs and checks known output paths without downloading or creating output directories, caches, or configuration. Checks requiring upstream data are marked `not_checked`. For actual exports, JSON mode writes one object to stdout and sends logs and progress to stderr. The object includes `schema_version`, overall status, counts, and per-component output statuses, paths, diagnostics, `reason_code`, and `retryable`. For directory-based footprints, the path identifies the library directory, not necessarily an individual footprint file.

For actual exports, `--log-level` filters project and Qt logs, and `--log-file` also writes logs to the specified file.
In JSON mode, human-readable status and progress use the same appenders without level filtering; `--quiet` suppresses them.
`--sync-logging` uses synchronous console and explicit file output; the default error log keeps a bounded asynchronous queue, including when an explicit file shares its path. If an explicit log file cannot be opened, JSON returns
`reason_code: log_file_error` with exit code 4; human-readable CLI reports the error on stderr and exits 1. A log flush
or close failure returns `log_write_error` and exit code 4 in JSON mode, preserving the original result in `export_result`;
cancellation and timeout still return 130 and 124. Capability queries reject logging options.
on Unix, a named pipe cannot be used as a log file.
`--dry-run` does not create log files even when logging options are supplied.

Actual exports also append ERROR and FATAL to `logs/error.log` in the local application data directory, independently of `--log-level`; the file rotates by size. An unavailable default error log is reported to the console without changing the export result. When `--log-file` names the same path, one appender serves both purposes: configured messages are retained, ERROR and FATAL are always retained, and duplicate records are avoided. The combined file retains validated export and network diagnostics and omits unverified message bodies and raw progress text. A separate path uses normal logging. Check that file for sensitive information before sharing. A hard-link alias to the default file is rejected because it would point to the old file after rotation. See the [FAQ](user/FAQ_en.md) for finding and sharing logs.

Preflight checks both ancestor and descendant paths, including the default log lock file and rotated backups. For example, combining `--json-report report.json` with `--log-file report.json/run.log` fails before any directory is created. JSON mode returns `preflight_failed` and exit code 2. The check also covers automatically generated debug log paths.

To protect inputs and existing outputs, preflight rejects an explicit log path that resolves to the input, effective configuration file, or JSON report, overlaps the output, effective cache or default cache directory, or is an existing file with multiple hard links. It reads the configuration without writing it and resolves symbolic links before comparison. If the default error log overlaps a path used by the current task, it is disabled with a diagnostic instead of changing that file.

An existing configuration path must point to a regular file. Preflight rejects directories, named pipes and other special files to avoid blocking while reading them.

Use `--component` for a single component and `--input` for BOM or list mode. Mixing these input options is rejected so an input cannot be silently ignored.

Batch lists can be read as UTF-8 from standard input with `-i -`, one ID per non-empty line. `input_diagnostics` reports received, accepted, invalid, and duplicate counts, including line numbers for invalid list entries. `--strict-input` rejects invalid IDs before export. BOM counts use candidate cells; invalid values are recognized only when the first row identifies an LCSC or “立创编号” column. `counts_complete: false` means not all invalid entries can be identified.

```sh
printf 'C2994781\nwrong\nc2994781\n' | easykiconverter convert batch -i - -o ./output --dry-run --json
printf 'C2994781\n' | easykiconverter convert batch -i - -o ./output --offline --json > result.json
easykiconverter retry-plan --from-report result.json --json > retry-plan.json
```

`retry-plan` only reads the report and does not export. `retry_items` lists retryable outputs and `existing_outputs` lists successful or reused outputs; an empty retry list does not establish that the original task succeeded. The current plan does not declare in-place retries safe: inspect the plan and use a new directory. Older reports without a target return `insufficient_information`. Do not overwrite a full-rebuild library with only failed IDs.

`in_place_strategy` distinguishes a required full rebuild, incremental operation requiring review, and insufficient information. `input_components` lists only the original request and does not prove the existing library is complete; `replacement_scope: unknown` means the full impact of writing in place cannot be confirmed.

For targets that embed 3D models in footprint output, a successful model's `path` points to the committed library or directory containing it, rather than a separate STEP file.

When the source has no model UUID, the 3D output is `skipped` with reason `no_model_uuid` and is not retryable. `--require symbol,footprint,3d` makes selected outputs mandatory; a missing required model makes the task fail. `--offline` disables network requests and uses the existing cache. `--no-symbol` and `--no-footprint` disable the corresponding default outputs. `--timeout` specifies a total timeout in seconds; 0 means no limit.

A model download returning HTTP 404 uses `http_not_found` and is not retryable. HTTP 429 uses `http_rate_limited`, the network retry policy's 500, 502, 503 and 504 statuses use `http_server_error`, and a timeout uses `timeout`; these temporary errors are retryable. Component data failures use `component_data_unavailable`, with `retryable` set according to the same policy.

JSON exit codes: 0 success (including allowed skips), 2 invalid arguments or preflight failure, 3 partial failure, 4 complete failure, 124 timeout, and 130 cancellation. Human-readable commands retain their existing success/failure exit codes. For targets that only rebuild whole libraries, inspect the supported write mode and existing library before retrying; individual-item updates are not guaranteed.

Partial failure means a failure occurred while at least one output was generated or reused. Even a single component counted in `failed_count` due to a missing required output can therefore return 3.

The report path must not be a symbolic link; an existing target must be a regular file and its parent directory must exist and be writable. The filesystem can still change after preflight: if writing the report fails, JSON has `status: report_failed` and exit code 5; `export_status` preserves the export outcome, `report` contains the report error, and component results and counts remain unchanged. Cancellation and timeout still return 130 and 124 respectively.

Each output's `diagnostics` array contains non-fatal component diagnostics. The top-level `stage_diagnostics` object records diagnostics by export type. Successful exports can also have warnings.
