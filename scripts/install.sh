#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

show_help() {
    cat <<EOF
Usage: $(basename "$0") [OPTIONS]

Builds and installs ded (binary, fonts, shaders, and desktop entry).

Options:
  --user           Install for the current user in ~/.local (default)
  --system         Install system-wide in /usr/local (requires root/sudo)
  --prefix <dir>   Install into a custom prefix directory
  -h, --help       Show this help message
EOF
}

MODE="user"
PREFIX="${HOME}/.local"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --user)
            MODE="user"
            PREFIX="${HOME}/.local"
            shift
            ;;
        --system)
            MODE="system"
            PREFIX="/usr/local"
            shift
            ;;
        --prefix)
            [[ $# -ge 2 ]] || { echo "ERROR: --prefix requires a path" >&2; exit 1; }
            MODE="custom"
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

for cmd in make cc pkg-config install; do
    if ! command -v "$cmd" >/dev/null 2>&1; then
        echo "ERROR: Required tool '$cmd' not found in PATH." >&2
        exit 1
    fi
done

"${SCRIPT_DIR}/build.sh" --prefix "${PREFIX}"

if [[ "${MODE}" == "system" && "${EUID}" -ne 0 ]]; then
    if command -v sudo >/dev/null 2>&1; then
        echo "System installation requires root privileges. Invoking sudo..."
        sudo make -C "${ROOT_DIR}" PREFIX="${PREFIX}" install
    else
        echo "ERROR: Root privileges required to install into '${PREFIX}'. Re-run as root." >&2
        exit 1
    fi
else
    make -C "${ROOT_DIR}" PREFIX="${PREFIX}" install
fi

echo ""
echo "Installed ded to: ${PREFIX}/bin/ded"
echo "Assets installed: ${PREFIX}/share/ded/"

if [[ ":${PATH}:" != *":${PREFIX}/bin:"* ]]; then
    echo ""
    echo "NOTE: '${PREFIX}/bin' is not currently in your PATH."
    echo "Add this line to your ~/.bashrc or ~/.zshrc:"
    echo "  export PATH=\"${PREFIX}/bin:\$PATH\""
fi
