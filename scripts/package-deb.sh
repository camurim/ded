#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"

show_help() {
    cat <<EOF
Usage: $(basename "$0") [OPTIONS]

Builds a Debian/Ubuntu .deb package for ded.

Options:
  --version <ver>    Package version (default: 0.1.0)
  --out <dir>        Output directory for the .deb file (default: dist)
  --docker           Build inside a Debian/Ubuntu Docker container (recommended on non-Debian hosts)
  --podman           Build inside a Debian/Ubuntu Podman container
  --image <image>    Container base image (default: debian:bookworm)
  --native           Force native build on the current host
  -h, --help         Show this help message

Examples:
  $(basename "$0") --docker                     # Build Debian 12 / Ubuntu compatible .deb via Docker
  $(basename "$0") --podman --image ubuntu:24.04
  $(basename "$0") --native                     # Run directly on a Debian/Ubuntu machine
EOF
}

VERSION="0.1.0"
OUT_DIR="${ROOT_DIR}/dist"
MODE="auto"
IMAGE="debian:bookworm"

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
        --docker)
            MODE="docker"
            shift
            ;;
        --podman)
            MODE="podman"
            shift
            ;;
        --image)
            [[ $# -ge 2 ]] || { echo "ERROR: --image requires an image name" >&2; exit 1; }
            IMAGE="$2"
            shift 2
            ;;
        --native)
            MODE="native"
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

# Auto-select container mode on non-Debian hosts to guarantee Debian/Ubuntu glibc & libGLEW ABI compatibility
if [[ "${MODE}" == "auto" ]]; then
    if command -v dpkg-deb >/dev/null 2>&1; then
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

    echo "Building .deb inside ${MODE} container (${IMAGE})..."
    "${MODE}" run --rm \
        --network=host \
        -v "${ROOT_DIR}:/src:ro" \
        -v "${OUT_DIR}:/out" \
        "${IMAGE}" \
        bash -euo pipefail -c "
            export DEBIAN_FRONTEND=noninteractive
            apt-get update -qq
            apt-get install -y -qq --no-install-recommends \
                build-essential pkg-config dpkg-dev \
                libsdl2-dev libglew-dev libfreetype-dev >/dev/null
            cp -a /src /tmp/ded-build
            cd /tmp/ded-build
            rm -f ded
            ./scripts/package-deb.sh --native --version '${VERSION}' --out /out
        "
    exit 0
fi

# ============================================================================
# Native build
# ============================================================================
for cmd in make cc pkg-config install tar gzip; do
    if ! command -v "$cmd" >/dev/null 2>&1; then
        echo "ERROR: Required tool '$cmd' not found in PATH." >&2
        exit 1
    fi
done

if command -v dpkg-architecture >/dev/null 2>&1; then
    ARCH="$(dpkg-architecture -qDEB_HOST_ARCH)"
else
    case "$(uname -m)" in
        x86_64)  ARCH="amd64" ;;
        aarch64) ARCH="arm64" ;;
        armv7l)  ARCH="armhf" ;;
        i686)    ARCH="i386"  ;;
        *)       ARCH="$(uname -m)" ;;
    esac
fi

STAGE_DIR="$(mktemp -d)"
trap 'rm -rf "${STAGE_DIR}"' EXIT

PKG_ROOT="${STAGE_DIR}/pkg"
mkdir -p "${PKG_ROOT}/DEBIAN"

# Compile and stage under /usr
make -C "${ROOT_DIR}" clean >/dev/null
make -C "${ROOT_DIR}" PREFIX="/usr" build
make -C "${ROOT_DIR}" PREFIX="/usr" DESTDIR="${PKG_ROOT}" install

# Strip debug symbols if strip is available
if command -v strip >/dev/null 2>&1; then
    strip --strip-unneeded "${PKG_ROOT}/usr/bin/ded" || true
fi

INSTALLED_SIZE="$(du -sk "${PKG_ROOT}/usr" | awk '{print $1}')"

# Determine runtime library dependencies automatically if dpkg-shlibdeps is available
DEPENDS="libc6, libsdl2-2.0-0, libglew2.2 | libglew2.1, libfreetype6, libgl1"
if command -v dpkg-shlibdeps >/dev/null 2>&1; then
    mkdir -p "${STAGE_DIR}/debian"
    cat > "${STAGE_DIR}/debian/control" <<EOF
Source: ded
Maintainer: Carlos Amorim <carlos@carlosamorim.dev>

Package: ded
Architecture: ${ARCH}
Description: Dramatic Editor
EOF
    if (cd "${STAGE_DIR}" && dpkg-shlibdeps -O "${PKG_ROOT}/usr/bin/ded" > "${STAGE_DIR}/substvars" 2>/dev/null); then
        SHLIB_DEPS="$(sed -n 's/^shlibs:Depends=//p' "${STAGE_DIR}/substvars")"
        if [[ -n "${SHLIB_DEPS}" ]]; then
            DEPENDS="${SHLIB_DEPS}"
        fi
    fi
fi

cat > "${PKG_ROOT}/DEBIAN/control" <<EOF
Package: ded
Version: ${VERSION}
Section: editors
Priority: optional
Architecture: ${ARCH}
Installed-Size: ${INSTALLED_SIZE}
Depends: ${DEPENDS}
Maintainer: Carlos Amorim <carlos@carlosamorim.dev>
Homepage: https://github.com/camurim/ded
Description: Dramatic Editor - cinematic OpenGL text editor
 A fast C11/SDL2/OpenGL text editor featuring smooth camera tracking,
 multi-language syntax highlighting, UTF-8 support, modular visual effects
 (CRT glow, glitch, WPM pulse, decrypt), and a real-code Hacker Typer mode.
EOF

cat > "${PKG_ROOT}/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -f -t /usr/share/icons/hicolor >/dev/null 2>&1 || true
fi
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database /usr/share/applications >/dev/null 2>&1 || true
fi
EOF
chmod 755 "${PKG_ROOT}/DEBIAN/postinst"

cat > "${PKG_ROOT}/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -f -t /usr/share/icons/hicolor >/dev/null 2>&1 || true
fi
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database /usr/share/applications >/dev/null 2>&1 || true
fi
EOF
chmod 755 "${PKG_ROOT}/DEBIAN/postrm"

DEB_FILE="${OUT_DIR}/ded_${VERSION}_${ARCH}.deb"
rm -f "${DEB_FILE}"

if command -v dpkg-deb >/dev/null 2>&1; then
    dpkg-deb --build --root-owner-group "${PKG_ROOT}" "${DEB_FILE}"
else
    # Portable fallback using standard ar + tar + gzip
    echo "2.0" > "${STAGE_DIR}/debian-binary"
    tar --owner=0 --group=0 -czf "${STAGE_DIR}/control.tar.gz" -C "${PKG_ROOT}/DEBIAN" .
    tar --owner=0 --group=0 -czf "${STAGE_DIR}/data.tar.gz" -C "${PKG_ROOT}" --exclude=./DEBIAN .
    ar rcs "${DEB_FILE}" \
        "${STAGE_DIR}/debian-binary" \
        "${STAGE_DIR}/control.tar.gz" \
        "${STAGE_DIR}/data.tar.gz"
    echo "NOTE: Built natively without dpkg-deb. For Debian/Ubuntu ABI compatibility, prefer --docker or --podman."
fi

echo "Created package: ${DEB_FILE}"
