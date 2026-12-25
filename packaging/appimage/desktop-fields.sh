#!/usr/bin/env bash
# desktop-fields.sh <AppDir> <version>
#
# Says in the .desktop file of an AppImage which application, version and
# architecture it is, for the tools that integrate AppImages into the menu
# (issue #152). Only the AppImage carries this, not the other packages.
set -euo pipefail
file="$1/usr/share/applications/net.shakaran.whatly.desktop"
sed -i -e '/^X-AppImage-/d' \
  -e "/^\[Desktop Entry\]\$/a X-AppImage-Name=Whatly\nX-AppImage-Version=$2\nX-AppImage-Arch=$(uname -m)" \
  "$file"
[ "$(sed '/^\[Desktop Action/,$d' "$file" | grep -c '^X-AppImage-')" = 3 ]
