#!/usr/bin/env bash
# Checks that "Restart now" brings Whatly back. The new process of an AppImage
# lost its files when the old one ended and never opened (issue #98).
#
#   xvfb-run -a dbus-run-session -- tools/restart_check.sh ./Whatly.AppImage
#
# Use a throwaway HOME: it loads WhatsApp Web, restarts itself and loads it again.
set -uo pipefail
log=$(mktemp)
trap 'rm -f "$log"' EXIT

WHATLY_SELF_TEST_RESTART=1 timeout 150 "$@" --self-test >"$log" 2>&1 &
wait $!
# The old process has ended and the new one writes to the same log.
for _ in $(seq 150); do
  grep -q '^self-test restarts Whatly' "$log" || break # it did not get there
  grep -q '^self-test: ' "$log" && break
  sleep 1
done
if grep -q '^self-test restarts Whatly' "$log" &&
  grep '^self-test: ok' "$log"; then
  echo "restart: ok"
  exit 0
fi
echo "restart: FAILED"
tail -40 "$log"
find "$HOME/.local/share" -name whatly-webengine.log -exec tail -40 {} + 2>/dev/null
ps -eo pid,pcpu,etimes,args | grep -- '[-]-restart-wait' 
pkill -f -- '--self-test --restart-wait=' # it would stay for ever
exit 1
