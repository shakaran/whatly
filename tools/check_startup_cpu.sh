#!/bin/bash
# check_startup_cpu.sh <dir>: fails if an object there runs AVX instructions when
# the program starts, which would close it at once on an older processor.
set -euo pipefail
bad=0 seen=0
while read -r o; do
  seen=$((seen + 1))
  for s in $(nm "$o" | grep -oE '_GLOBAL__sub_I[^ ]*|_Z41__static_initialization[^ ]*' || true); do
    n=$(objdump -d --no-show-raw-insn --disassemble="$s" "$o" |
      grep -cE '\sv[a-z0-9]+ .*%[xy]mm|\s(shlx|shrx|sarx|andn|rorx|bzhi|mulx) ' || true)
    [ "$n" = 0 ] || { echo "$(basename "$o"): $n in $s"; bad=1; }
  done
done < <(find "$1" -name '*.o')
[ "$seen" -gt 0 ] || { echo "no objects in $1"; exit 1; }
echo "$seen objects looked at"
exit $bad
