#!/bin/bash
# Emulator E2E: "SiriusXM" said to the car's own voice command over our music (emulator_voice.py). The instance must be
# running since 2 minutes with a card that has an album (emulator_e2e.sh makes both); the app as built now is used from /tmp.
set -u
D=$(cd "$(dirname "$0")/.." && pwd); export G80_PLATFORM="${G80_PLATFORM:-$D/../g80-platform}"; export G80_INSTANCE=${G80_INSTANCE:-1}
[ "$G80_INSTANCE" = 3 ] && { echo "instance 3 belongs to another agent" >&2; exit 2; }
emu="$G80_PLATFORM/emulator/g80emu"; t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
mkdir "$t/sr"; cp "$D"/tests/emulator_{guest,voice}.py "$t/sr/"; (cd "$D/build/surround" && cp -R lib "$t/sr/lib")
# the line in is slow: only the Python files, packed (the guest has no gzip), over a copy of the app on the card
(cd "$t" && COPYFILE_DISABLE=1 tar --format ustar -cf sr.tar sr && python3 -c "import zlib; open('sr.z', 'wb').write(zlib.compress(open('sr.tar', 'rb').read(), 9))")
"$emu" push "$t/sr.z" /tmp/sr.z >/dev/null || { echo "push failed" >&2; exit 1; }
"$emu" exec 'cd /tmp && rm -rf sr && python -c "import zlib; open(\"sr.tar\", \"wb\").write(zlib.decompress(open(\"sr.z\", \"rb\").read()))" && tar xf sr.tar && rm sr.tar sr.z && cp -r /navi/g80apps/surround sr/app && cp -r sr/lib/* sr/app/lib/ && chmod -R a+rX sr && SR_APP=/tmp/sr/app python sr/emulator_voice.py; rm -f /tmp/g80surround.sock; pkill -9 -f "/navi/g80apps/surround/lib/surroundd[.]py"' 170 | tee "$D/build/voice.txt"
# (the socket is root's: the launcher's user could not replace it; its own service has none any more: the launcher starts it again)
grep -q 'RESULT .* 0 failed' "$D/build/voice.txt"
