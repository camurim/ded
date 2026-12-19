#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

show_help() {
    cat <<EOF
Usage: $(basename "$0") [OPTIONS]

Uninstalls ded (binary, fonts, shaders, and desktop entry).

Options:
  --user           Uninstall from ~/.local (default)
  --system         Uninstall from /usr/local (requires root/sudo)
  --prefix <dir>   Uninstall from a custom prefix directory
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

if [[ "${MODE}" == "system" && "${EUID}" -ne 0 ]]; then
    if command -v sudo >/dev/null 2>&1; then
        echo "System uninstallation requires root privileges. Invoking sudo..."
        sudo make -C "${ROOT_DIR}" PREFIX="${PREFIX}" uninstall
    else
        echo "ERROR: Root privileges required to uninstall from '${PREFIX}'. Re-run as root." >&2
        exit 1
    fi
else
    make -C "${ROOT_DIR}" PREFIX="${PREFIX}" uninstall
fi

echo "Uninstalled ded from: ${PREFIX}"
