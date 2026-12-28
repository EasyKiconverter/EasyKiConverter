# KiCad Symbol Library Input

[中文版](KICAD_SYMBOL_IMPORT.md)

The current feature supports **KiCad symbol library (`.kicad_sym`) → shared IR → any supported output**. This is registered-importer input, not an “any input format” promise; the only registered importer with a parse callback today is `kicad-symbol-lib`. Coverage is symbol-library input only; footprint library (`.kicad_mod`) input is not implemented.

## Input boundary

```mermaid
flowchart LR
    File[".kicad_sym library"] --> Detector[FormatDetector / ImporterRegistry]
    Detector --> Parser[KicadSymbolParser]
    Parser --> Model[KicadSymbolModel]
    Model --> Converter[KicadSymbolConverter]
    Converter --> IR[Shared IR SymbolComponentIR]
    IR --> Exporter["Any supported Exporter<br/>(kicad/altium/xpedition/…)"]
    Parser --> Diagnostics[ParseDiagnostics]
    Model --> Diagnostics
    Converter --> Diagnostics
    IR --> Diagnostics
```

The parse chain only maps source syntax into IR. The export path writes prebuilt IRs through `SymbolExportStage` and does not re-parse the source file. Coordinates stay in KiCad space (Y-up, mm); IR sets `preserveLogicalOrigin` so exporters do not re-center geometry.

## Supported scope

### Symbols and library structure

- `kicad_symbol_lib` root, `version`, `generator`, and top-level `symbol` definitions.
- Symbol names, `in_bom` / `on_board`, `pin_names hide` / `pin_numbers hide`.
- Properties (`property`): `Reference` maps to the designator prefix; `Footprint` maps to the footprint name (library prefix stripped) and source metadata; `Datasheet`, `LCSC Part`, and `Description` / `ki_description` map to IR description or source metadata. Other properties keep name, value, visibility, position, font size, and rotation.
- Duplicate symbol names: the first definition is kept; later ones are reported and skipped.

### Pins

- Pin name, number, position, length, angle, electrical type, graphic style, and hidden flags.
- Angles follow the KiCad convention (pointing into the body) and map to the IR outward `PinDirection`.
- Known electrical-type and style tokens map to IR; unmatched tokens degrade with a warning.

### Graphics

- Rectangle, polyline, circle, arc, and text primitives.
- Stroke width, stroke style, and fill flags map from source fields; unknown tokens degrade with a warning.

### Multipart symbols and units

- Child `unit_1`…`unit_N` sections define parts; `unit_0` is the common unit for all parts.
- Part count is the upper bound of unit indexes (at least 1); common-unit content is written into part 1.
- Alternate body styles (`body_style` ≠ 1, e.g. De Morgan) are not imported; the unit is skipped with a warning.

### Derived-symbol (`extends`) strategy

The current policy is a **simplified expansion**, not a full KiCad `extends` semantic restore:

1. Look up the parent symbol in the same library; if missing, import as a standalone symbol and warn.
2. If found: write parent properties and graphics first, then overlay child properties and graphics; part count is the maximum of both.
3. If the parent is itself derived, the chain is not walked further and a warning is written.
4. Every expansion emits a warning that derived semantics are simplified and should be reviewed in the target EDA.

## Diagnostics (no swallowed failures)

- Empty files, a missing `kicad_symbol_lib` root, unbalanced parentheses, symbols without names, and duplicate symbol names produce **Error** diagnostics.
- Invalid numbers (`version`, coordinates, lengths, …) are never coerced to zero; already-parsed content is kept and a field-level diagnostic is written.
- Unknown library-level nodes, unknown graphics, and unknown electrical-type/style/fill tokens produce **Warning** diagnostics that state the skip or degrade reason.
- Diagnostics carry file path, entity name, and line number; CLI and GUI show them as-is.
- Field-level diagnostics inside a symbol are recorded with per-symbol attribution (symbol name → that symbol's errors/warnings), assigned deterministically during parsing rather than guessed from line numbers.
- One failed file does not block the rest of the batch; if every file fails, the CLI returns `import_failed`.
- **Partial recovery contract**: when a single file carries Error diagnostics, the symbols parsed from it are still kept in the result for export (including symbols affected by the errors); every diagnostic is reported with the result (CLI JSON `diagnostics`, GUI diagnostics panel). Callers should review the diagnostics before exporting — "exportable" does not mean "error-free". In the GUI, symbols with Error diagnostics are unselected by default and the user can explicitly select them before exporting; the CLI `convert library` behavior is unchanged (it still exports every imported symbol and expects a diagnostics review before export).

## CLI usage

```text
easykiconverter convert library -i device.kicad_sym -o ./output --target-format altium
easykiconverter convert library -i a.kicad_sym -i b.kicad_sym -o ./output --target-format kicad
```

- `-i` / `--input` may be repeated to pass several library files; input is symbol libraries only.
- `--target-format` selects the output (`kicad`/`altium`/`xpedition`/`allegro`/`pads`/`eagle`/`pcad`/`cadstar`/`orcad`/`librepcb`/`horizon`).
- This subcommand exports the symbol library (`exportSymbol`); it does not export footprints, 3D models, or preview images.
- Diagnostics and progress go to standard output; the JSON result includes `imported_count`, `diagnostics`, `status`, and related fields.

## GUI usage

1. In the main-window **Symbol Library Import** card, choose the input format (KiCad symbol library only today).
2. Start the import and select one or more `.kicad_sym` files.
3. The result list shows per-file success/failure, symbol counts, and diagnostics.
4. Symbols with Error diagnostics are unselected by default (see their attributed diagnostics for the reason); symbols without errors are selected by default. Explicitly select any symbols you want, then use the existing export flow to pick a target format and export.
5. The selected input format is persisted by stable ID and restored on the next launch.

## Explicit limitations

- Symbol-library input only; footprint library (`.kicad_mod`) input is not implemented.
- Derived symbols use simplified expansion and do not fully restore KiCad `extends` / override semantics.
- Alternate body styles (De Morgan and similar) are not imported.
- `xpedition-hkp`, `xpedition-symbol`, `cadstar-ascii`, and `pcad-s-expression` have registered detectors but **no parse callback yet**; import reports “parsing not supported yet”.
- Automated tests cover parsing, IR mapping, round-trip, and diagnostics; they do **not** prove behavior inside a commercial/native KiCad application.
- 100% lossless conversion is not promised. Content the target cannot express is reported by export diagnostics.

## Verification sources and tests

| Evidence | Description |
| --- | --- |
| `tests/unit/test_kicad_symbol_parser.cpp` | Golden-library parsing, multipart, derived expansion, invalid input, and round-trip |
| `tests/unit/test_library_import_service.cpp` | `LibraryImportService` single/batch import and failure diagnostics |
| `tests/unit/test_cli_converters.cpp` | End-to-end `convert library` and JSON result |
| `tests/unit/test_import_source_model.cpp` | GUI input-target selection model |
| `tests/unit/test_library_import_viewmodel.cpp` | Import view model and symbol selection |
| `tests/ui/tst_LibraryImportCard.qml` | Import-card UI regression |
| `tests/golden/kicad/*.kicad_sym` | Local golden samples; no network access |

Tests do not use the network and do not require a local KiCad installation. The capability ledger entry is `kicad-symbol-lib` in [`eda-capabilities.json`](ai-development/eda-capabilities.json).
