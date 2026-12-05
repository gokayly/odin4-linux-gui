#!/usr/bin/env bash
set -euo pipefail

ARCH="${1:-x86_64}"
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

case "${ARCH}" in
    x86_64)
        BUILD_DIR="${2:-${ROOT_DIR}/build/release}"
        APPDIR="${ROOT_DIR}/build/AppDir-x86_64"
        RUNTIME="${ROOT_DIR}/tools/runtime-x86_64"
        ;;
    i686|i386)
        ARCH="i686"
        BUILD_DIR="${2:-${ROOT_DIR}/build/release-i686}"
        APPDIR="${ROOT_DIR}/build/AppDir-i686"
        RUNTIME="${ROOT_DIR}/tools/runtime-i686"
        ;;
    *)
        echo "Unsupported arch: ${ARCH}" >&2
        exit 1
        ;;
esac

DIST_DIR="${ROOT_DIR}/dist"

if [ ! -x "${BUILD_DIR}/odin4-studio" ] || [ ! -x "${BUILD_DIR}/odin4" ]; then
    echo "Missing build outputs in ${BUILD_DIR}" >&2
    exit 1
fi

if [ ! -f "${RUNTIME}" ]; then
    echo "Missing runtime: ${RUNTIME}" >&2
    exit 1
fi

VERSION="$(grep -E '#define ODIN4_VERSION' "${ROOT_DIR}/vendor/odin4/src/odin4.cpp" | sed -E 's/.*"([^"]+)".*/\1/' | head -n 1)"
SHORT_VER="${VERSION%%-*}"
OUT_APPIMAGE="${DIST_DIR}/Odin4-${SHORT_VER}-${ARCH}.AppImage"

rm -rf "${APPDIR}"
mkdir -p \
    "${APPDIR}/usr/bin" \
    "${APPDIR}/usr/lib" \
    "${APPDIR}/usr/share/applications" \
    "${APPDIR}/usr/share/icons/hicolor/256x256/apps" \
    "${APPDIR}/usr/share/metainfo" \
    "${APPDIR}/usr/share/udev" \
    "${APPDIR}/usr/share/licenses/odin4" \
    "${DIST_DIR}"

cp "${BUILD_DIR}/odin4-studio" "${APPDIR}/usr/bin/odin4-studio"
cp "${BUILD_DIR}/odin4" "${APPDIR}/usr/bin/odin4"
strip --strip-unneeded "${APPDIR}/usr/bin/odin4-studio" "${APPDIR}/usr/bin/odin4" || true
chmod 0755 "${APPDIR}/usr/bin/odin4-studio" "${APPDIR}/usr/bin/odin4"

LIBUSB_SO="$(ldd "${BUILD_DIR}/odin4-studio" 2>/dev/null | awk '/libusb-1\.0\.so/ {print $3}' | head -n 1 || true)"
if [ -n "${LIBUSB_SO}" ] && [ -f "${LIBUSB_SO}" ]; then
    cp -L "${LIBUSB_SO}" "${APPDIR}/usr/lib/libusb-1.0.so.0"
    strip --strip-unneeded "${APPDIR}/usr/lib/libusb-1.0.so.0" || true
fi

cp "${ROOT_DIR}/packaging/AppRun" "${APPDIR}/AppRun"
chmod 0755 "${APPDIR}/AppRun"

cp "${ROOT_DIR}/packaging/odin4-studio.desktop" "${APPDIR}/odin4-studio.desktop"
cp "${ROOT_DIR}/packaging/odin4-studio.desktop" "${APPDIR}/usr/share/applications/odin4-studio.desktop"
cp "${ROOT_DIR}/packaging/io.github.odin4studio.appdata.xml" "${APPDIR}/usr/share/metainfo/io.github.odin4studio.appdata.xml"
cp "${ROOT_DIR}/vendor/odin4/udev/60-odin4.rules" "${APPDIR}/usr/share/udev/60-odin4.rules"
cp "${ROOT_DIR}/vendor/odin4/LICENSE" "${APPDIR}/usr/share/licenses/odin4/LICENSE"
cp "${ROOT_DIR}/vendor/odin4/NOTICE" "${APPDIR}/usr/share/licenses/odin4/NOTICE"

cp "${ROOT_DIR}/assets/odin4-logo.png" "${APPDIR}/usr/share/icons/hicolor/256x256/apps/odin4.png"
cp "${ROOT_DIR}/assets/odin4-logo.png" "${APPDIR}/odin4.png"
ln -sfn "odin4.png" "${APPDIR}/.DirIcon"

SQUASH_TMP="${ROOT_DIR}/build/odin4-${ARCH}.squashfs"
rm -f "${SQUASH_TMP}" "${OUT_APPIMAGE}"
mksquashfs "${APPDIR}" "${SQUASH_TMP}" -root-owned -noappend -comp zstd -Xcompression-level 15 -b 256K >/dev/null
cat "${RUNTIME}" "${SQUASH_TMP}" > "${OUT_APPIMAGE}"
chmod 0755 "${OUT_APPIMAGE}"
rm -f "${SQUASH_TMP}"

ls -lh "${OUT_APPIMAGE}"
