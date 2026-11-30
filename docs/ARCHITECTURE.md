# Architecture

## Ownership boundary

`CWDocument` is the mutable source of truth. It owns blocks (paragraphs, images, and tables), rich
text runs, page setup, and UTF-8 editing operations. Frontends never calculate page breaks or retain
pointers into the mutable model.

`cw_document_layout` creates an immutable `CWLayout` snapshot. A snapshot owns its pages and flat
draw items, including copied strings and styles, and remains valid until `cw_layout_destroy`. This
makes rendering deterministic and gives future background pagination a clean handoff boundary.

`cw_document_serialize` and `cw_document_deserialize` define the persistence boundary. The
versioned `.cfd` stream uses explicit little-endian fixed-width fields for portability across
platforms with different enum sizes, struct padding, and `size_t` widths.
Imported image bytes are owned by the document and embedded in the stream; immutable layout items
copy those bytes so each frontend can render a loaded image without relying on its original path.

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

The C engine can ask the frontend to measure UTF-8 spans in points. macOS measures with Core Text
and renders with the same resolved fonts. The dependency-free fallback remains available for other
callers. The engine owns line and page breaks. Shaping across style fragments, bidirectional layout,
and exact line heights will require more typography data.

Editing should evolve around transaction objects so a single user gesture is one undoable unit.
Selection endpoints should use `(block, UTF-8 byte offset, affinity)` and layout snapshots should
publish hit-test clusters. Persistence should use a versioned package containing a compact document
manifest plus embedded resources rather than storing absolute image paths.

Generated images may carry opaque UTF-8 metadata in the document model and layout snapshots. The
macOS GABC editor stores a versioned JSON envelope there to retain the chant source alongside its
PNG; the core does not interpret it. This keeps generated-source ownership in the frontend without
making the shared pagination engine format-specific.
