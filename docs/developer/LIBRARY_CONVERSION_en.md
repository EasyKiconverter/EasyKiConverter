# Local library conversion matrix

## Inputs and associations

| Input | Scope | Callback ID | Parser boundary |
|---|---|---|---|
| KiCad .kicad_sym | Limited | `kicad-symbol-lib` | Simplified inheritance, no alternate bodies |
| KiCad .kicad_mod / .pretty | Limited | `kicad-footprint` | Footprint files or directory with readable local models |
| Altium SchLib | Limited | `altium-schlib` | Symbols and default body style. No PcbLib import callback |
| Xpedition HKP / Symbol | Limited | `xpedition-hkp / xpedition-symbol` | PDB links within the input batch |
| CADSTAR ASCII | Limited | `cadstar-ascii` | Part records link symbols to packages |
| P-CAD ASCII PCB | Limited | `pcad-ascii-pcb` | Pattern extraction only, no board export |

The GUI passes selected entries and the CLI passes imported files to `LibraryConversionPlan`. Symbol and footprint names are allocated separately. A `ComponentIR` requires explicit source links. Matching names alone are insufficient. Devices may share definitions. Combined targets reject mixed batches with unlinked entries. Export those separately. Check diagnostics for incomplete pad definitions when opening an isolated HKP file.

## Targets and write modes

| Target | Availability | Device | Multipart | Local models | Write modes |
|---|---|---|---|---|---|
| kicad | public | separate | limited | external_files | overwrite, append, update |
| altium | public | separate | limited | embedded_step | overwrite, append |
| xpedition | experimental | separate | limited | unsupported | overwrite |
| allegro | experimental | limited | limited | embedded_step | overwrite |
| pads | experimental | separate | limited | unsupported | overwrite |
| eagle | experimental | limited | limited | unsupported | overwrite |
| pcad | experimental | separate | limited | unsupported | overwrite |
| cadstar | experimental | limited | unsupported | unsupported | overwrite |
| orcad | experimental | unsupported | unsupported | unsupported | overwrite |
| librepcb | public | limited | unsupported | embedded_step | overwrite |
| horizon | public | limited | limited | embedded_step | overwrite |

Query `targets[].library` with `easykiconverter capabilities --json`. All targets accept standalone symbols. OrCAD omits footprints. `separate` writes distinct libraries. `limited` covers only representable links or units. Only KiCad and Altium advertise retries. Append reuses matching KiCad footprints and retains user files and models. A write failure rolls back the current transaction. Other committed libraries remain on disk.

## Geometry and electrical limits

- SchLib connection points follow from the body end, direction and length. The importer retains common pins and unit ownership and reads text, parameters, basic shapes and curves. Check diagnostics for default body selection and review legacy text encoding. Altium export defaults to Passive. Use `--preserve-altium-pin-types` to retain electrical types. KiCad output keeps hidden power inputs visible with a warning to avoid implicit global connections.
- KiCad drills retain long and short axes, local direction, offset and plating separately. KiCad and Altium support explicit slot axes. CADSTAR accepts them only on oblong pads. Offsets require KiCad. Custom pads are limited to supported single polygons. Unsafe shape or layer combinations block conversion.
- Local KiCad round trips preserve literal pad numbers, closed shape fill and stroke width, and separate footprint and pad mask and paste margins. Footprints with explicit margins use the KiCad 9 file version to distinguish zero from inheritance. Other targets reject these margin fields and explicit closed copper styles before writing.
- Enable models in the GUI and select available formats. KiCad writes separate WRL and STEP files. Embedded targets use STEP. Disabling models creates no new references. Check missing model diagnostics. A footprint may contain multiple placements.
- Altium library export embeds STEP only when enabled. Local KiCad placements keep the footprint origin, independent offsets and rotation. Non-unit scaling blocks embedding. PcbLib records were read back on Linux. Placement in Altium Designer still needs verification.

## Verification scope

Automated tests cover four pin directions, unit ownership, pad readback, associations, model transforms and rollback. The CADSTAR sample exports to KiCad, Altium and CADSTAR. Slots or oblong pads exceed current Eagle or LibrePCB limits on the original sample. Shared links were tested separately with ordinary pads. KiCad CLI 9.0.8 on Linux verified symbol upgrade and SVG output. A legacy SchLib conversion retained 69 symbols and 347 default-mode pins by count. LibrePCB CLI 2.1.1 passed save, check and strict checks on 12 test libraries. It opened the shared CADSTAR variant. Its check still returned 1 for pad clearance, legend clearance and hints. Netlists, fabrication, desktop applications, Horizon tools and commercial EDA remain unverified.
