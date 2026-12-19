#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

show_help() {
    cat <<EOF
Usage: $(basename "$0") [OPTIONS]

Compiles the ded editor binary.

Options:
  --prefix <dir>   Compile with DED_DATA_DIR set to <dir>/share/ded (default: /usr/local)
  -h, --help       Show this help message
EOF
}

PREFIX="/usr/local"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --prefix)
            [[ $# -ge 2 ]] || { echo "ERROR: --prefix requires a path" >&2; exit 1; }
            PREFIX="$2"
            shift 2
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

for cmd in make cc pkg-config; do
    if ! command -v "$cmd" >/dev/null 2>&1; then
        echo "ERROR: Required tool '$cmd' not found in PATH." >&2
        exit 1
    fi
done

for pkg in sdl2 glew freetype2; do
    if ! pkg-config --exists "$pkg"; then
        echo "ERROR: Missing development library '$pkg' (checked via pkg-config)." >&2
        exit 1
    fi
done

make -C "${ROOT_DIR}" PREFIX="${PREFIX}" build
echo "Build completed: ${ROOT_DIR}/ded"
