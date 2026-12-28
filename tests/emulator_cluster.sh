#!/bin/bash
# Emulator E2E: the instrument cluster while the service that the real launcher started plays (emulator_cluster.py says what it checks).
# The unit runs with the launcher and can0 (g80emu can-install), its web panel too, this build and two songs (Surround/cluster/*.ac3,
# a minute or longer) are on its card, and nothing of ours plays. The emulated sound card has no S/PDIF: plughw:0,0.      G80_INSTANCE=1 tests/emulator_cluster.sh
set -u
D=$(cd "$(dirname "$0")/.." && pwd); export G80_PLATFORM="${G80_PLATFORM:-$D/../g80-platform}" G80_INSTANCE=${G80_INSTANCE:-1}
emu="$G80_PLATFORM/emulator/g80emu"; W=http://127.0.0.1:$((8079 + G80_INSTANCE))
"$emu" status | grep -q '^running' || { echo "the unit does not run" >&2; exit 2; }
for k in ccp_home ccp_radio; do                                  # HOME: the pop-up about the map card takes the keys
    curl -s -XPOST "$W/api/key" -d "{\"id\":\"$k\",\"action\":\"tap\"}" >/dev/null || { echo "no web panel" >&2; exit 2; }; sleep 3
done
gx() { "$emu" exec "$1" "${2:-30}" 2>/dev/null | tr -d '\r'; }
SVC=/navi/g80apps/surround/bin/surround-service
gx "grep -q SURROUND_DEV $SVC || { mount -o remount,rw /navi; sed 's/^exec/export G80_SURROUND_DEV=plughw:0,0\\nexec/' $SVC > /tmp/svc && cat /tmp/svc > $SVC; sync; mount -o remount,ro /navi; pkill -9 -f 'lib/surroundd[.]py'; }; sleep 3; grep -c SURROUND_DEV $SVC" | grep -q 1 || { echo "the card cannot be written" >&2; exit 1; }
SRC="grep -a 'MW to Micom(6) *: *01 10 00 02' /log_data/log/log.log | tail -1"          # after a boot the log lags
gx "n=0; until $SRC | grep -qE ' 02 (10|11|12|b0|B0) '; do n=\$((n + 1)); [ \$n -gt 50 ] && exit; sleep 0.5; done; echo GOT" 40 | grep -q GOT || { echo "the car plays nothing of its own" >&2; exit 1; }
"$emu" push "$D/tests/emulator_guest.py" /tmp/emulator_guest.py >/dev/null && "$emu" push "$D/tests/emulator_cluster.py" /tmp/emulator_cluster.py >/dev/null || exit 1
"$emu" exec 'python -B /tmp/emulator_cluster.py' 115 | tr -d '\r' | tee "$D/build/cluster.txt"
grep -q 'RESULT .* 0 failed' "$D/build/cluster.txt"
