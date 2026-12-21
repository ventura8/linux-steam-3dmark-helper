#!/usr/bin/env bash
# Build .deb and .rpm packages into dist/ (used by CI and the release workflow).
# Installs the helper to /usr/share/linux-steam-3dmark-helper with /usr/bin/3dmark-helper
# as a symlink (the script finds lib/ and compat/ through readlink -f).
# The .rpm needs rpmbuild (Debian/Ubuntu: apt install rpm); it is skipped when missing
# unless REQUIRE_RPM=1.
set -euo pipefail
cd "$(dirname "$0")/.."
version=$(tr -d '[:space:]' <VERSION)
pkg=linux-steam-3dmark-helper
summary="Run Steam 3DMark, 3DMark 11 and PCMark 10 under Proton on Linux"
url=https://github.com/ventura8/linux-steam-3dmark-helper
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-$(git log -1 --format=%ct)}
mkdir -p dist
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# file tree shared by both packages
root="$work/root"
share="$root/usr/share/$pkg"
mkdir -p "$share" "$root/usr/bin" "$root/usr/share/doc/$pkg"
git ls-files -z -- 3dmark-helper.sh lib compat VERSION | tar --null -T - -cf - | tar -xf - -C "$share"
# only the built DLLs/.so are needed, plus the third-party (LGPL) notices, sources and patch
find "$share/compat" -type f ! -name '*.dll' ! -name '*.so' ! -path '*/wine*/*' -delete
find "$share" -type d -empty -delete
ln -s "../share/$pkg/3dmark-helper.sh" "$root/usr/bin/3dmark-helper"
cp README.md ARCHITECTURE.md CHANGELOG.md LICENSE "$root/usr/share/doc/$pkg/"
mkdir -p "$share/docs" "$root/usr/share/doc/$pkg/docs"
cp docs/telemetry.md "$share/docs/"
cp docs/telemetry.md "$root/usr/share/doc/$pkg/docs/"
find "$root" -type d -exec chmod 755 {} +
find "$root" -type f -exec chmod 644 {} +
chmod 755 "$share/3dmark-helper.sh" "$share/lib/"*.sh "$share/lib/"*.py
find "$root" -exec touch -h -d "@$SOURCE_DATE_EPOCH" {} +

# --- .deb ---
deb="$work/deb"
cp -a "$root" "$deb"
mkdir -p "$deb/DEBIAN"
size=$(du -sk --exclude=DEBIAN "$deb" | cut -f1)
cat >"$deb/DEBIAN/control" <<EOF
Package: $pkg
Version: $version
Architecture: all
Maintainer: ventura8 <ventura8@users.noreply.github.com>
Installed-Size: $size
Depends: bash, python3
Recommends: python3-pil, protontricks, tesseract-ocr, wl-clipboard | xclip | xsel, xdg-utils
Section: games
Priority: optional
Homepage: $url
Description: $summary
 Sets up Steam's 3DMark, 3DMark 11 and PCMark 10 under Proton: dependencies, Proton
 version pin, CD key, Media Foundation/Chromium fixes and desktop shortcuts.
EOF
dpkg-deb --root-owner-group -Zxz --build "$deb" "dist/${pkg}_${version}_all.deb" >/dev/null
echo "dist/${pkg}_${version}_all.deb"

# --- .rpm ---
if ! command -v rpmbuild >/dev/null; then
  [[ ${REQUIRE_RPM:-0} == 1 ]] && {
    echo "rpmbuild not found" >&2
    exit 1
  }
  echo "rpmbuild not found: .rpm skipped" >&2
  exit 0
fi
top="$work/rpm"
mkdir -p "$top"/{BUILD,RPMS,SPECS,SOURCES,SRPMS}
cat >"$top/SPECS/$pkg.spec" <<EOF
Name: $pkg
Version: $version
Release: 1
Summary: $summary
License: MIT
URL: $url
BuildArch: noarch
Requires: bash, python3
Recommends: python3-pillow, tesseract
AutoReqProv: no

%description
Sets up Steam's 3DMark, 3DMark 11 and PCMark 10 under Proton: dependencies, Proton
version pin, CD key, Media Foundation/Chromium fixes and desktop shortcuts.

%install
cp -a $root/. %{buildroot}/

%files
/usr/share/doc/$pkg
/usr/share/$pkg
/usr/bin/3dmark-helper
EOF
rpmbuild --quiet --define "_topdir $top" --define "_buildhost reproducible" --define "use_source_date_epoch_as_buildtime 1" \
  --define "clamp_mtime_to_source_date_epoch 1" --define "__os_install_post %{nil}" \
  -bb "$top/SPECS/$pkg.spec"
cp "$top/RPMS/noarch/"*.rpm dist/
ls dist/*.rpm
