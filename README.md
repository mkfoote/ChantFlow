# CWord Processor

CWord is a cross-platform word processor foundation with one portable C document and pagination
engine, a native SwiftUI/AppKit frontend for macOS, and a Qt 6 Widgets frontend for Windows and
Linux.

This first milestone is a buildable vertical slice. It already models and lays out rich UTF-8 text
runs, font families and sizes, bold/italic/underline, foreground/background colors, images, tables,
page sizes, margins, paragraph spacing, alignment, table header repetition, and multi-page flow.
Both desktop frontends render immutable page snapshots from the C engine. On macOS, click a
paragraph or table cell to place the caret and type directly on the page. Typing, pasting, and
deleting reflow the document as you edit. Tab and Shift-Tab move between cells in a table.
Use Paragraph to add a blank paragraph at the end of the document.

The formatting bar applies font, size, bold, italic, underline, strikethrough, text color, and
highlight to selected text. With a collapsed selection, changes apply to what you type next.
Alignment applies to the active paragraph or table cell. Use Command-B, Command-I, and Command-U
for the corresponding character styles.

## Repository layout

```text
core/include/cword/   Stable public C API
core/src/             Document model, editing operations, pagination, layout snapshots
apps/macos/           Native SwiftUI/AppKit desktop app
apps/qt/              Qt 6 desktop app for Windows and Linux
tests/                C engine tests
```

## Build and test the core

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

If Qt 6.4 or newer is installed, CMake also creates the `CWordQt` target. Disable it explicitly with
`-DCWORD_BUILD_QT=OFF` when only the engine is needed.

## Run the macOS app

```sh
swift run CWordMac
```

The Swift package compiles the same C sources as a native Swift target dependency; there is no
duplicated Swift document model.

## Run the Windows/Linux app

Install Qt 6 development packages, then build with CMake. For example:

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt/6.x/gcc_64
cmake --build build
./build/apps/qt/CWordQt
```

On Windows, use the Qt installation's matching MSVC or MinGW kit and run `windeployqt` on the built
executable before distributing it.

## Current boundary

The project is an extensible editor core, not yet a production replacement for Word or Pages.
The next engineering layers should be cross-paragraph editing and selection, undo/redo
transactions, document persistence/import/export, headers and
footers, printing/PDF export, accessibility, and recovery/autosave. The C ABI is intentionally
opaque so those capabilities can be added without coupling them to a specific frontend toolkit.
