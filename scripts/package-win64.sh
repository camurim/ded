#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

show_help() {
    cat <<EOF
Usage: $(basename "$0") [OPTIONS]

Cross-compiles ded for Windows (x86_64) using MinGW-w64, creates a portable .zip bundle
containing ded.exe (with embedded icon), required DLLs, fonts/, and shaders/, and
builds an NSIS Windows installer (.exe) when makensis is available.

Options:
  --version <ver>     Package version (default: 0.1.0)
  --out <dir>         Output directory (default: dist)
  --native            Build using host MinGW-w64 toolchain (requires sdl2, glew, freetype2 for mingw64)
  --podman            Build inside a Fedora MinGW-w64 Podman container
  --docker            Build inside a Fedora MinGW-w64 Docker container
  --image <image>     Container base image (default: fedora:41)
  --no-installer      Skip building the NSIS setup .exe installer
  --installer-only    Build only the NSIS setup .exe from an existing dist/ded_<ver>_win64.zip
  -h, --help          Show this help message
EOF
}

VERSION="0.1.0"
OUT_DIR="${ROOT_DIR}/dist"
MODE="auto"
IMAGE="fedora:41"
BUILD_INSTALLER="true"
INSTALLER_ONLY="false"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --version)
            [[ $# -ge 2 ]] || { echo "ERROR: --version requires a value" >&2; exit 1; }
            VERSION="$2"
            shift 2
            ;;
        --out)
            [[ $# -ge 2 ]] || { echo "ERROR: --out requires a directory" >&2; exit 1; }
            OUT_DIR="$2"
            shift 2
            ;;
        --native)
            MODE="native"
            shift
            ;;
        --podman)
            MODE="podman"
            shift
            ;;
        --docker)
            MODE="docker"
            shift
            ;;
        --image)
            [[ $# -ge 2 ]] || { echo "ERROR: --image requires an image name" >&2; exit 1; }
            IMAGE="$2"
            shift 2
            ;;
        --no-installer)
            BUILD_INSTALLER="false"
            shift
            ;;
        --installer-only)
            INSTALLER_ONLY="true"
            shift
            ;;
        -h|--help)
            show_help
            exit 0
            ;;
        *)
            echo "ERROR: Unknown option '$1'" >&2
            show_help >&2
            exit 1
            ;;
    esac
done

mkdir -p "${OUT_DIR}"
OUT_DIR="$(cd "${OUT_DIR}" && pwd)"

build_nsis_installer() {
    local bundle_dir="$1"
    local setup_exe="${OUT_DIR}/ded_${VERSION}_win64_setup.exe"

    if ! command -v makensis >/dev/null 2>&1; then
        echo "NOTE: makensis not found in PATH; skipping Windows installer (.exe)."
        return 0
    fi

    echo "Building NSIS installer: ${setup_exe}"
    makensis -V2 \
        -DAPP_VERSION="${VERSION}" \
        -DBUNDLE_DIR="${bundle_dir}" \
        -DICON_FILE="${ROOT_DIR}/assets/icons/ded.ico" \
        -DLICENSE_FILE="${ROOT_DIR}/LICENSE" \
        -DOUT_FILE="${setup_exe}" \
        "${ROOT_DIR}/assets/ded.nsi"
    echo "Created Windows x64 installer: ${setup_exe}"
}

build_nsis_from_zip() {
    local zip_file="${OUT_DIR}/ded_${VERSION}_win64.zip"
    if [[ ! -f "${zip_file}" ]]; then
        echo "ERROR: Portable bundle '${zip_file}' not found." >&2
        exit 1
    fi
    local tmp_dir
    tmp_dir="$(mktemp -d)"
    trap 'rm -rf "${tmp_dir}"' RETURN
    python3 -c "
import sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as zf:
    zf.extractall(sys.argv[2])
" "${zip_file}" "${tmp_dir}"
    build_nsis_installer "${tmp_dir}/ded-${VERSION}-win64"
}

if [[ "${INSTALLER_ONLY}" == "true" ]]; then
    if ! command -v makensis >/dev/null 2>&1; then
        echo "ERROR: 'makensis' not found in PATH." >&2
        exit 1
    fi
    build_nsis_from_zip
    exit 0
fi

find_mingw_pkg_config() {
    if command -v x86_64-w64-mingw32-pkg-config >/dev/null 2>&1; then
        echo "x86_64-w64-mingw32-pkg-config"
    elif command -v mingw64-pkg-config >/dev/null 2>&1; then
        echo "mingw64-pkg-config"
    else
        echo ""
    fi
}

if [[ "${MODE}" == "auto" ]]; then
    PKGCFG="$(find_mingw_pkg_config)"
    if command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 && \
       [[ -n "${PKGCFG}" ]] && \
       "${PKGCFG}" --exists sdl2 glew freetype2 2>/dev/null; then
        MODE="native"
    elif command -v podman >/dev/null 2>&1; then
        MODE="podman"
    elif command -v docker >/dev/null 2>&1; then
        MODE="docker"
    else
        MODE="native"
    fi
fi

if [[ "${MODE}" == "docker" || "${MODE}" == "podman" ]]; then
    if ! command -v "${MODE}" >/dev/null 2>&1; then
        echo "ERROR: '${MODE}' not found in PATH." >&2
        exit 1
    fi

    echo "Cross-compiling Windows x64 bundle inside ${MODE} container (${IMAGE})..."
    "${MODE}" run --rm \
        --network=host \
        -v "${ROOT_DIR}:/src:ro" \
        -v "${OUT_DIR}:/out" \
        "${IMAGE}" \
        bash -euo pipefail -c "
            dnf install -y -q --setopt=install_weak_deps=False \
                mingw64-gcc mingw64-binutils mingw64-pkg-config \
                mingw64-SDL2 mingw64-glew mingw64-freetype zip >/dev/null
            cp -a /src /tmp/ded-win-build
            cd /tmp/ded-win-build
            ./scripts/package-win64.sh --native --no-installer --version '${VERSION}' --out /out
        "
    if [[ "${BUILD_INSTALLER}" == "true" ]]; then
        build_nsis_from_zip
    fi
    exit 0
fi

# ============================================================================
# Native MinGW-w64 cross-compilation
# ============================================================================
CC="x86_64-w64-mingw32-gcc"
WINDRES="x86_64-w64-mingw32-windres"
OBJDUMP="x86_64-w64-mingw32-objdump"
STRIP="x86_64-w64-mingw32-strip"
PKGCFG="$(find_mingw_pkg_config)"

for cmd in "${CC}" "${WINDRES}" "${OBJDUMP}"; do
    if ! command -v "$cmd" >/dev/null 2>&1; then
        echo "ERROR: Required MinGW tool '$cmd' not found in PATH." >&2
        exit 1
    fi
done

if [[ -z "${PKGCFG}" ]] || ! "${PKGCFG}" --exists sdl2 glew freetype2 2>/dev/null; then
    echo "ERROR: MinGW-w64 libraries (sdl2, glew, freetype2) not found via pkg-config." >&2
    echo "Install them for MinGW-w64 or run with --podman / --docker." >&2
    exit 1
fi

STAGE_DIR="$(mktemp -d)"
trap 'rm -rf "${STAGE_DIR}"' EXIT

BUNDLE_DIR="${STAGE_DIR}/ded-${VERSION}-win64"
mkdir -p "${BUNDLE_DIR}/fonts" "${BUNDLE_DIR}/shaders" "${BUNDLE_DIR}/dicts"

cd "${ROOT_DIR}"

# Compile Windows resource file (embeds assets/icons/ded.ico into ded.exe)
"${WINDRES}" assets/ded.rc -O coff -o "${STAGE_DIR}/ded.res"

SRC=(
    src/main.c
    src/la.c
    src/editor.c
    src/file_browser.c
    src/free_glyph.c
    src/simple_renderer.c
    src/common.c
    src/lexer.c
    src/language.c
    src/effects.c
    src/hacker_typer.c
    src/audio.c
    src/spell.c
    src/markdown.c
    src/config.c
)

# shellcheck disable=SC2046
"${CC}" -Wall -Wextra -std=c11 -O2 -DGLEW_DYNAMIC \
    $("${PKGCFG}" --cflags sdl2 glew freetype2) \
    -o "${BUNDLE_DIR}/ded.exe" \
    "${SRC[@]}" "${STAGE_DIR}/ded.res" \
    $("${PKGCFG}" --libs sdl2 glew freetype2) \
    -lopengl32 -lm -mwindows

if command -v "${STRIP}" >/dev/null 2>&1; then
    "${STRIP}" --strip-unneeded "${BUNDLE_DIR}/ded.exe" || true
fi

# Copy fonts, shaders, and dictionaries next to ded.exe
cp fonts/*.ttf "${BUNDLE_DIR}/fonts/"
cp shaders/*.vert shaders/*.frag "${BUNDLE_DIR}/shaders/"
cp dicts/*.txt "${BUNDLE_DIR}/dicts/"

# Recursively collect required MinGW runtime DLLs next to ded.exe
DLL_SEARCH_DIRS=()
for d in \
    "/usr/x86_64-w64-mingw32/sys-root/mingw/bin" \
    "/usr/x86_64-w64-mingw32/bin" \
    "/usr/lib/gcc/x86_64-w64-mingw32"/*; do
    if [[ -d "$d" ]]; then
        DLL_SEARCH_DIRS+=("$d")
    fi
done

copy_dll_deps() {
    local bin="$1"
    local dll
    while IFS= read -r dll; do
        [[ -n "${dll}" ]] || continue
        [[ -f "${BUNDLE_DIR}/${dll}" ]] && continue
        for dir in "${DLL_SEARCH_DIRS[@]}"; do
            if [[ -f "${dir}/${dll}" ]]; then
                cp "${dir}/${dll}" "${BUNDLE_DIR}/${dll}"
                copy_dll_deps "${BUNDLE_DIR}/${dll}"
                break
            fi
        done
    done < <("${OBJDUMP}" -p "${bin}" 2>/dev/null | awk '/DLL Name:/ {print $3}')
}

copy_dll_deps "${BUNDLE_DIR}/ded.exe"

ZIP_FILE="${OUT_DIR}/ded_${VERSION}_win64.zip"
rm -f "${ZIP_FILE}"

if command -v zip >/dev/null 2>&1; then
    (cd "${STAGE_DIR}" && zip -qr "${ZIP_FILE}" "ded-${VERSION}-win64")
elif command -v python3 >/dev/null 2>&1; then
    python3 -c "
import os, sys, zipfile
root, out = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as zf:
    for dirpath, _, filenames in os.walk(root):
        for fn in sorted(filenames):
            full = os.path.join(dirpath, fn)
            rel = os.path.relpath(full, os.path.dirname(root))
            zf.write(full, rel)
" "${BUNDLE_DIR}" "${ZIP_FILE}"
else
    echo "ERROR: Neither 'zip' nor 'python3' found to create archive." >&2
    exit 1
fi

echo "Created Windows x64 portable bundle: ${ZIP_FILE}"

if [[ "${BUILD_INSTALLER}" == "true" ]]; then
    build_nsis_installer "${BUNDLE_DIR}"
fi
