#!/usr/bin/env bash

# Build the desktop application for the current host and collect its runtime
# files in releases/. Windows support is intended for Git Bash (or a similar
# Bash environment supplied with the Qt toolchain).

set -Eeuo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT_DIR/build-release}"
RELEASE_DIR="${RELEASE_DIR:-$ROOT_DIR/releases}"
STAGE_DIR=""

die() {
    printf 'error: %s\n' "$*" >&2
    exit 1
}

note() {
    printf '==> %s\n' "$*"
}

require() {
    command -v "$1" >/dev/null 2>&1 || die "required tool '$1' was not found in PATH"
}

cleanup() {
    if [[ -n "$STAGE_DIR" && -d "$STAGE_DIR" ]]; then
        rm -rf -- "$STAGE_DIR"
    fi
}
trap cleanup EXIT

project_version() {
    sed -nE 's/^project\(ChantFlow VERSION ([^ ]+).*/\1/p' "$ROOT_DIR/CMakeLists.txt" | head -n 1
}

host_arch() {
    case "$(uname -m)" in
        x86_64|amd64) printf 'x86_64\n' ;;
        arm64|aarch64) printf 'arm64\n' ;;
        *) uname -m ;;
    esac
}

make_stage() {
    mkdir -p "$BUILD_DIR" "$RELEASE_DIR"
    STAGE_DIR="$(mktemp -d "$BUILD_DIR/stage.XXXXXX")"
}

archive_with_cmake() {
    local format="$1"
    local source_dir="$2"
    local destination="$3"
    local temporary="$destination.tmp"
    local parent name

    parent="$(dirname "$source_dir")"
    name="$(basename "$source_dir")"
    rm -f -- "$temporary"

    if [[ "$format" == "zip" ]]; then
        (cd "$parent" && cmake -E tar cf "$temporary" --format=zip "$name")
    else
        (cd "$parent" && cmake -E tar czf "$temporary" "$name")
    fi
    mv -f -- "$temporary" "$destination"
}

build_macos() {
    require swift
    require ditto
    require codesign
    require xcrun
    xcrun --sdk macosx --find actool >/dev/null || die "select Xcode 26 or later to compile ChantFlow.icon"

    local version="$1"
    local arch="$2"
    local min_macos="14.0"
    local bin_dir app staged_app zip temp_zip

    note "Building ChantFlow for macOS ($arch)"
    swift build --package-path "$ROOT_DIR" -c release
    bin_dir="$(swift build --package-path "$ROOT_DIR" -c release --show-bin-path)"
    [[ -x "$bin_dir/ChantFlow" ]] || die "Swift build did not produce ChantFlow"

    make_stage
    staged_app="$STAGE_DIR/ChantFlow.app"
    mkdir -p "$staged_app/Contents/MacOS" "$staged_app/Contents/Resources"
    cp "$bin_dir/ChantFlow" "$staged_app/Contents/MacOS/ChantFlow"
    chmod 755 "$staged_app/Contents/MacOS/ChantFlow"
    cp "$ROOT_DIR"/apps/macos/Resources/* "$staged_app/Contents/Resources/"

    note "Compiling the macOS app icon"
    xcrun --sdk macosx actool \
        --compile "$staged_app/Contents/Resources" \
        --platform macosx \
        --minimum-deployment-target "$min_macos" \
        --app-icon ChantFlow \
        --output-partial-info-plist "$STAGE_DIR/AppIcon-Info.plist" \
        --output-format human-readable-text \
        "$ROOT_DIR/apps/macos/ChantFlow.icon"

    printf '%s\n' \
        '<?xml version="1.0" encoding="UTF-8"?>' \
        '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">' \
        '<plist version="1.0">' \
        '<dict>' \
        '    <key>CFBundleExecutable</key>' \
        '    <string>ChantFlow</string>' \
        '    <key>CFBundleIdentifier</key>' \
        '    <string>org.chantflow.ChantFlow</string>' \
        '    <key>CFBundleName</key>' \
        '    <string>ChantFlow</string>' \
        '    <key>CFBundlePackageType</key>' \
        '    <string>APPL</string>' \
        '    <key>CFBundleShortVersionString</key>' \
        "    <string>$version</string>" \
        '    <key>CFBundleVersion</key>' \
        '    <string>1</string>' \
        '    <key>LSMinimumSystemVersion</key>' \
        "    <string>$min_macos</string>" \
        '    <key>NSPrincipalClass</key>' \
        '    <string>NSApplication</string>' \
        '</dict>' \
        '</plist>' > "$staged_app/Contents/Info.plist"

    # Merge the icon keys using relative paths so spaces in the checkout path are safe.
    (cd "$STAGE_DIR" && /usr/libexec/PlistBuddy -c 'Merge AppIcon-Info.plist' ChantFlow.app/Contents/Info.plist)

    # Ad-hoc signing makes the locally built bundle internally consistent.
    # Distribution outside the local machine can replace this with Developer ID signing.
    codesign --force --deep --sign - "$staged_app"
    codesign --verify --deep --strict "$staged_app"

    app="$RELEASE_DIR/ChantFlow.app"
    zip="$RELEASE_DIR/ChantFlow-$version-macos-$arch.zip"
    temp_zip="$STAGE_DIR/$(basename "$zip")"
    ditto -c -k --sequesterRsrc --keepParent "$staged_app" "$temp_zip"

    # Nothing in releases is replaced until the build, assembly, and signing succeed.
    rm -rf -- "$app"
    mv -- "$staged_app" "$app"
    mv -f -- "$temp_zip" "$zip"
    note "Release app: $app"
    note "Release archive: $zip"
}

find_windeployqt() {
    local qmake qt_bin
    if command -v windeployqt >/dev/null 2>&1; then
        command -v windeployqt
        return
    fi

    for qmake in qmake6 qmake; do
        if command -v "$qmake" >/dev/null 2>&1; then
            qt_bin="$(dirname "$(command -v "$qmake")")"
            if [[ -x "$qt_bin/windeployqt.exe" ]]; then
                printf '%s\n' "$qt_bin/windeployqt.exe"
                return
            fi
        fi
    done
    return 1
}

build_qt() {
    require cmake

    local os_name="$1"
    local version="$2"
    local arch="$3"
    local build package_name package_dir executable archive deploy_tool

    build="$BUILD_DIR/$os_name-$arch"
    note "Configuring ChantFlow for $os_name ($arch)"
    cmake -S "$ROOT_DIR" -B "$build" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCWORD_BUILD_TESTS=OFF \
        -DCWORD_BUILD_QT=ON

    note "Building the Qt desktop application"
    cmake --build "$build" --config Release --target ChantFlow --parallel

    make_stage
    package_name="ChantFlow-$version-$os_name-$arch"
    package_dir="$STAGE_DIR/$package_name"
    cmake --install "$build" --config Release --prefix "$package_dir"

    if [[ "$os_name" == "windows" ]]; then
        executable="$package_dir/bin/ChantFlow.exe"
        [[ -f "$executable" ]] || die "CMake install did not produce ChantFlow.exe"
        deploy_tool="$(find_windeployqt)" || die "windeployqt was not found; add the matching Qt bin directory to PATH"
        note "Collecting the Qt runtime with windeployqt"
        "$deploy_tool" --release --no-translations "$executable"
        archive="$RELEASE_DIR/$package_name.zip"
        archive_with_cmake zip "$package_dir" "$archive"
    else
        executable="$package_dir/bin/ChantFlow"
        [[ -x "$executable" ]] || die "CMake install did not produce ChantFlow"
        if command -v linuxdeployqt >/dev/null 2>&1; then
            note "Collecting the Qt runtime with linuxdeployqt"
            linuxdeployqt "$executable" -bundle-non-qt-libs
        else
            note "linuxdeployqt was not found; the archive will use the host's Qt 6 runtime"
        fi
        archive="$RELEASE_DIR/$package_name.tar.gz"
        archive_with_cmake tar.gz "$package_dir" "$archive"
    fi

    note "Release archive: $archive"
}

VERSION="$(project_version)"
[[ -n "$VERSION" ]] || die "could not read the project version from CMakeLists.txt"
ARCH="$(host_arch)"

case "$(uname -s)" in
    Darwin) build_macos "$VERSION" "$ARCH" ;;
    Linux) build_qt linux "$VERSION" "$ARCH" ;;
    MINGW*|MSYS*|CYGWIN*) build_qt windows "$VERSION" "$ARCH" ;;
    *) die "unsupported host operating system: $(uname -s)" ;;
esac
