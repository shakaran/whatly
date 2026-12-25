#!/usr/bin/env bash
# bundle-nss.sh <AppDir>
#
# linuxdeploy bundles the *linked* NSS libraries (libnss3, libnssutil3, ...) but
# not the ones NSS dlopen()s at runtime (softokn/freebl/nssckbi). Ship the
# matching set from this system, so the app loads its own libsoftokn3 instead of
# the host's, which may need a newer libnssutil3 or not be found: Chromium aborts
# on start-up then (issues #11, #12). Run it before linuxdeploy, so that it
# patches their RPATH and pulls in their own dependencies.
set -euo pipefail
mkdir -p "$1/usr/lib"
for lib in libsoftokn3.so libfreebl3.so libnssckbi.so libnssdbm3.so; do
  f=$(find /usr/lib/x86_64-linux-gnu -maxdepth 2 -name "$lib" -print -quit)
  [ -n "$f" ] || { echo "::error::NSS module $lib not found on this system"; exit 1; }
  cp -v "$f" "$1/usr/lib/"
done
