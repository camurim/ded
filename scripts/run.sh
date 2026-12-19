#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

if [[ "${1:-}" == "--script-help" ]]; then
    cat <<EOF
Usage: $(basename "$0") [ded arguments...]

Builds (if needed) and runs ded locally, forwarding all arguments to ded.
Pass --help to see ded's own CLI options.
EOF
    exit 0
fi

if [[ ! -x "${ROOT_DIR}/ded" ]]; then
    "${SCRIPT_DIR}/build.sh"
fi

exec "${ROOT_DIR}/ded" "$@"
