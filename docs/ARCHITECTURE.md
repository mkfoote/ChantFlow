# Architecture

## Ownership boundary

`CWDocument` is the mutable source of truth. It owns blocks (paragraphs, images, and tables), rich
text runs, page setup, and UTF-8 editing operations. Frontends never calculate page breaks or retain
pointers into the mutable model.

`cw_document_layout` creates an immutable `CWLayout` snapshot. A snapshot owns its pages and flat
draw items, including copied strings and styles, and remains valid until `cw_layout_destroy`. This
makes rendering deterministic and gives future background pagination a clean handoff boundary.

```text
User action
    │
    ▼
Frontend command ──► CWDocument mutation
                         │
                         ▼
                   C pagination pass
                         │
                         ▼
                  CWLayout snapshot
                   ┌─────┴─────┐
                   ▼           ▼
              Swift canvas   Qt painter
```

## Layout units

All public geometry is in typographic points (72 points per inch). Page sizes and margins therefore
have identical physical meaning on each platform. Letter and A4 presets are provided by the core.
The renderer maps points to its device coordinate system.

Text flows as styled UTF-8 runs. The engine avoids splitting inside UTF-8 continuation bytes,
wraps runs across lines, applies paragraph alignment after each line is assembled, and carries the
flow to a new page at the bottom margin. Images are proportionally constrained to the printable
page. Table column weights are resolved against printable width; rows remain intact where possible,
and configured header rows repeat after a page break.

## Planned production layers

The current fallback width estimator keeps the engine dependency-free and deterministic. A
production typography layer should add a C callback interface for shaped glyph runs and platform
font metrics, backed by Core Text on macOS and DirectWrite/FreeType-HarfBuzz on Windows/Linux. The
C engine will still own line breaking and pagination; the adapters will supply exact advances,
clusters, glyph IDs, and fallback-font decisions.

Editing should evolve around transaction objects so a single user gesture is one undoable unit.
Selection endpoints should use `(block, UTF-8 byte offset, affinity)` and layout snapshots should
publish hit-test clusters. Persistence should use a versioned package containing a compact document
manifest plus embedded resources rather than storing absolute image paths.
