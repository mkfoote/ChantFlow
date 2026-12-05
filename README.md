# ChantFlow

ChantFlow is a cross-platform word processor foundation with one portable C document and pagination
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

Add images with the Image button, paste them from the clipboard, or drag supported image files
onto the page. Select an image to move it, resize it by a corner, or open Image Options. The aspect
ratio stays locked by default. Hold Shift while dragging a corner to temporarily flip that setting.
Images can stay on a page, move with a nearby paragraph, sit inline at a text position, or take up
their own space in the text flow. Around and Above & Below wrap modes change pagination on drop.
Use Option-click to select an image behind text. Image Options also provides crop, masks, rotation,
flip, color adjustments, opacity, borders, shadows, stacking order, descriptions, replacement, and
original-file export. Image data is retained for the current editing session.

Use GABC to open a dedicated chant editor with a live score preview. A chant can be opened from or
saved to a `.gabc` file, then inserted into the word-processing document as a PNG. The image keeps a
versioned copy of its GABC source in document metadata, so selecting it exposes Edit GABC and allows
the score to be revised without starting over. Rendering is local and uses the Exsurge approach from
the Source & Summit legacy editor with the syntax implemented by the included Gregorio project.

Use the standard File menu commands (New, Open, Save, and Save As) to work with `.cfd`
documents on macOS, Windows, and Linux. The versioned format is portable between platforms and
preserves page setup, rich text, tables, image options, GABC metadata, and embedded image bytes.
Writes are atomic, both frontends warn before replacing a document with unsaved changes, and the
Qt frontend also confirms before a window with unsaved changes closes.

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

If Qt 6.4 or newer is installed, CMake also creates the `ChantFlow` target. Disable it explicitly with
`-DCWORD_BUILD_QT=OFF` when only the engine is needed.

## Build a release

Run the host-aware release script from macOS, Linux, or Windows Git Bash:

```sh
./build-release.sh
```

On macOS it uses Xcode 26 or later to compile the app icon, builds the native Swift app, assembles
and ad-hoc signs `releases/ChantFlow.app`, and creates a versioned zip. On Windows and Linux it
builds the Qt frontend and creates a versioned archive under `releases/`. Windows requires
`windeployqt` from the matching Qt installation. On Linux, install `linuxdeployqt` to bundle the Qt
runtime. Without it, the archive expects Qt 6.4 or newer on the destination system. Set `BUILD_DIR`
or `RELEASE_DIR` to override the default working and output directories.

## Run the macOS app

```sh
swift run ChantFlow
```

The Swift package compiles the same C sources as a native Swift target dependency; there is no
duplicated Swift document model.

## Run the Windows/Linux app

Install Qt 6 development packages, then build with CMake. For example:

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt/6.x/gcc_64
cmake --build build
./build/apps/qt/ChantFlow
```

On Windows, use the Qt installation's matching MSVC or MinGW kit and run `windeployqt` on the built
executable before distributing it.

## Current boundary

The project is an extensible editor core, not yet a production replacement for Word or Pages.
The next engineering layers should be cross-paragraph editing and selection, undo/redo
transactions, external format import/export, headers and
footers, printing/PDF export, accessibility, and recovery/autosave. The C ABI is intentionally
opaque so those capabilities can be added without coupling them to a specific frontend toolkit.
