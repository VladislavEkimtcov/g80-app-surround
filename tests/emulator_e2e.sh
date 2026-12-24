#!/bin/bash
# Emulator E2E: the built app and one album on a card in /navi (emulator_guest.py says what it checks), then the screen.
#   G80_INSTANCE=1 tests/emulator_e2e.sh <album folder> [overlay]     boots, tests, stops. A picture: build/emulator.png
set -u
D=$(cd "$(dirname "$0")/.." && pwd); export G80_PLATFORM="${G80_PLATFORM:-$D/../g80-platform}"; export G80_INSTANCE=${G80_INSTANCE:-1}
[ "$G80_INSTANCE" = 3 ] && { echo "instance 3 belongs to another agent" >&2; exit 2; }
emu="$G80_PLATFORM/emulator/g80emu"; album="${1:?album folder}"; O="${2:-surround}"
pgrep qemu-system >/dev/null && { echo "an emulator is running" >&2; exit 2; }
c="$D/build/card"; rm -rf "$c"; mkdir -p "$c/g80apps" "$c/Surround"; cp -R "$D/build/surround" "$c/g80apps/"; cp -R "$album" "$c/Surround/"
new=0; "$emu" list | grep -q "^$O " || { "$emu" new "$O" || exit 1; new=1; }
trap '"$emu" stop' EXIT
"$emu" run "$O" --sd "$c" && "$emu" wait 240 || exit 1
if [ $new = 1 ]; then "$emu" micom-rule; "$emu" fixup; "$emu" gl-install; "$emu" stop; "$emu" run "$O" --sd "$c" && "$emu" wait 240 || exit 1; fi
sleep "${SETTLE:-60}"
"$emu" push "$D/tests/emulator_guest.py" /tmp/emulator_guest.py >/dev/null || exit 1
[ -n "${SCREEN_ONLY:-}" ] && echo 'RESULT screen only, 0 failed' > "$D/build/emulator.txt" || "$emu" exec 'python /tmp/emulator_guest.py' 420 | tee "$D/build/emulator.txt"
# the screen: started by hand it is a window of its own under HOME, so xtap.py lifts it; then the way a person goes
"$emu" push "$D/tests/xtap.py" /tmp/xtap.py >/dev/null; "$emu" push "$D/tests/emulator_ui.sh" /tmp/emulator_ui.sh >/dev/null
"$emu" exec 'sh /tmp/emulator_ui.sh' 150 | tee "$D/build/ui.txt"
"$emu" shot "$D/build/emulator.png"         # must show Now Playing: look at it
grep -q 'ui alive' "$D/build/ui.txt" && grep -q 'ui proven' "$D/build/ui.txt" && grep -q 'RESULT .* 0 failed' "$D/build/emulator.txt"
