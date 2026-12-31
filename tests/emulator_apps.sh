#!/bin/bash
# Emulator E2E, the owner's way: the real launcher, the real UISM and AppSettings. Surround from its tile, Cover Flow's speed, the side menu's Sound
# Settings and BACK, then the power goes while music plays: after the boot the song goes on by itself.
#   (cd ../g80-platform; G80_E2E_APPS="carplay surround" tests/emulator_e2e.sh --keep E3)      first: launcher installed, unit running
#   G80_INSTANCE=1 tests/emulator_apps.sh [menu] [share] [seek] [queue] [wind] [autoplay] [store] [cut]       pictures and logs: build/apps_e2e/
# share (launcher 1.11.0): a direction over Surround's music, CarPlay alive beside Surround, another app that speaks, plays, and dies.
# seek (launcher 1.18.0): the wheel's SEEK, pressed at the car's own button device, with the car's home screen in front: with the setting
# "SEEK controls app music" off (the car's) and on (ours). It leaves the setting on. Run it after menu or autoplay: it counts on songs in the order of their list, without a queue.
# queue (0.7.0): + with a finger and with the dial, the title bar's button, the Queue screen's buttons, play from it; the queue after the
# screen was closed, after the service died, at the end of a song, and with "cut" after the power went.
# wind (0.8.0): the dial on Now Playing's time bar: on by 5 s a click, paused and playing, the start, the end, BACK.
# autoplay (0.11.0): an album ends while Surround's screen is closed, and a song like it plays; "Play Similar Songs" from the menu keeps the song that is on.
# store (0.12.0): an album into the car's Jukebox while music plays, off the card, played from there, and out again. After menu, and after queue:
# it takes the second album off the card.
# The emulated sound card has no S/PDIF: on this card the service is told to use plughw:0,0, with the stereo route.
set -u
D=$(cd "$(dirname "$0")/.." && pwd); P="${G80_PLATFORM:-$D/../g80-platform}"; export G80_INSTANCE=${G80_INSTANCE:-1}
[ "$G80_INSTANCE" = 1 ] || { echo "instance 1 only" >&2; exit 2; }
emu="$P/emulator/g80emu"; W=http://127.0.0.1:8080; EV="$D/build/apps_e2e"; mkdir -p "$EV"; CARD="$EV/card.img"
BAD=0; ok() { echo "  PASS $*"; }; bad() { echo "  FAIL $*"; BAD=$((BAD + 1)); }
gx() { "$emu" exec "$1" "${2:-30}" 2>/dev/null | tr -d '\r'; }
until_guest() { local end=$((SECONDS + $1)); while :; do gx "n=0; while [ \$n -lt 12 ]; do if { $2; } >/dev/null 2>&1; then echo GOT; break; fi; sleep 0.3; n=\$((n + 1)); done" 12 | grep -q '^GOT' && return 0; [ $SECONDS -lt $end ] || return 1; done; }
key() { curl -s -XPOST "$W/api/key" -d "{\"id\":\"$1\",\"action\":\"tap\"}" >/dev/null; sleep "${2:-1}"; }
jog() { curl -s -XPOST "$W/api/jog" -d "{\"dial\":\"ccp\",\"steps\":$1}" >/dev/null; sleep "${2:-1.5}"; }
tap() { curl -s -XPOST "$W/api/touch" -d "{\"x\":$1,\"y\":$2,\"action\":\"down\"}" >/dev/null; sleep 0.12; curl -s -XPOST "$W/api/touch" -d "{\"x\":$1,\"y\":$2,\"action\":\"up\"}" >/dev/null; }
shot() { sleep 0.5; "$emu" shot "$EV/$1.png" >/dev/null 2>&1; }
L=/log_data/log/log.log; LL=/usr_data/g80/log/launcher.log; DOC=/navi/Documents/surround; E=/rw_data/tmp/g80svc-surround.err
SRC="grep -a 'MW to Micom(6) *: *01 10 00 02' $L | tail -1"
lines() { gx "wc -l < $1" | tr -dc 0-9; }
apps() {   # Apps in front, on its grid or in the app that was open
    local s i; for i in 1 2 3; do key ccp_home 3; s=$(lines /usr_data/g80/log/shell.log); tap 365 240
        until_guest 6 "tail -n +$((s + 1)) /usr_data/g80/log/shell.log | grep -q 'FG response sent'" && return 0; done; return 1; }

open_tile() {   # id, what the launcher's log says then. From the grid; a lost step of the dial opens another tile: BACK and again
    local n s1 i; n=$(gx "grep scan: $LL | tail -1" | sed 's/.*apps (\(.*\) ).*/\1/' | tr ' ' '\n' | grep -v '^$' | grep -n -x "$1" | cut -d: -f1)
    for i in 1 2 3; do
        s1=$(lines $LL); jog -12 3; [ "${n:-1}" -gt 1 ] && jog $((n - 1)); key ccp_push 1
        until_guest 8 "tail -n +$((s1 + 1)) $LL | grep -q '$2'" && return 0; key ccp_back 1; apps
    done; return 1; }

SL=/usr_data/g80/log/shell.log
menu() {
    local l1
    echo "== the card: Surround with ten albums"
    local t; t=$(mktemp -d); mkdir -p "$t/S" "$t/D"
    for i in 0 1 2 3 4 5 6 7 8 9; do mkdir "$t/S/Band $i - Record $i"; for k in 1 2 3 4; do for _ in $(seq 12); do cat "$D/data/check.ac3"; done > "$t/S/Band $i - Record $i/0$k Song $i.$k.ac3"; done
        ffmpeg -v error -f lavfi -i "testsrc2=size=400x400,hue=h=$((i * 36))" -frames:v 1 "$t/S/Band $i - Record $i/cover.jpg"; done
    "$D/build.sh" flowgen; "$D/build/host/surround/flowgen" "$t"/S/* >/dev/null
    printf '{"albums": {"Band 0 - Record 0": {"genres": ["prog-rock"], "vibes": ["spatial"]}, "Band 3 - Record 3": {"genres": ["prog-rock"], "vibes": ["spatial"]}}}' > "$t/S/tags.json"
    echo '{"ac3": 3, "dts": 3}' > "$t/D/surround.json"
    sed 's/^exec/export G80_SURROUND_DEV=plughw:0,0\nexec/' "$D/surround_service.sh" > "$t/surround-service"
    "$emu" sd eject >/dev/null 2>&1; cp "$P/build/e2e/kept_card.img" "$CARD"
    export MTOOLS_SKIP_CHECK=1; local I="$CARD@@1M"
    mmd -D s -i "$I" ::/Surround ::/Documents ::/Documents/surround 2>/dev/null; mcopy -s -o -i "$I" "$t"/S/* ::/Surround/ && mcopy -o -i "$I" "$t/D/surround.json" ::/Documents/surround/ \
        && mcopy -o -i "$I" "$t/surround-service" ::/g80apps/surround/bin/surround-service || { bad "the card image"; return; }
    mmd -D s -i "$I" ::/g80apps/speaker ::/g80apps/speaker/bin 2>/dev/null; printf '#!/bin/sh\nexec sleep 3600\n' > "$t/app"
    echo '{"id":"speaker","name":"Speaker","version":1,"exec":"bin/app","protocol":"none","order":90,"service":{"exec":"bin/service"}}' > "$t/app.json"
    mcopy -o -i "$I" "$t/app.json" ::/g80apps/speaker/ && mcopy -o -i "$I" "$t/app" "$D/tests/speaker/service" "$D"/tests/speaker/{channel,old_snd}.py ::/g80apps/speaker/bin/ \
        && mcopy -o -i "$I" "$P/core/launcher/testapps/tsvc_say.py" ::/g80apps/speaker/bin/say.py || { bad "the speaker"; return; }
    for f in surround surround-store; do mcopy -o -i "$I" "$D/build/surround/bin/$f" ::/g80apps/surround/bin/; done
    mcopy -o -i "$I" "$D"/{surroundd,sr_keep,sr_car,sr_store}.py ::/g80apps/surround/lib/; mcopy -o -i "$I" "$D"/vendor/*.py ::/g80apps/surround/lib/vendor/
    # CarPlay as it is in its repository now (its build.sh was run), when the installed one is older
    [ -d "$D/../g80-app-carplay/build/carplay/lib" ] && { mcopy -s -o -i "$I" "$D"/../g80-app-carplay/build/carplay/{bin,lib} ::/g80apps/carplay/ || { bad "CarPlay's files"; return; }; }
    mdir -i "$I" ::/Surround | tail -3; rm -rf "$t"
    local s0; s0=$(lines $LL); sleep 3; "$emu" sd insert "$CARD" >/dev/null 2>&1
    until_guest 40 "tail -n +$((s0 + 1)) $LL | grep -q 'scan:.*surround'" && ok "the launcher lists Surround" || { bad "no scan: $(gx "tail -5 $LL")"; return; }
    sleep 4; key ccp_home 2; key ccp_home 2
    echo "== from its tile"
    apps && ok "Apps in front" || bad "Apps does not come"; shot 1_grid
    gx "grep -a ' popup [0-9]' $LL | tail -1" | grep -q 'popup 26 shown' && key ccp_push 2
    open_tile surround 'ready surround after' && ok "Surround opens" || bad "it did not open: $(gx "tail -5 $LL")"
    sleep 3; shot 2_main
    jog 2; key ccp_push 3; shot 3_flow                               # Search, New, Cover Flow, Albums ...
    jog 4 2; jog -3 2; jog 6 2; jog -7 2; jog 1 2; shot 4_flow; key ccp_back 1
    gx "grep -h 'cover flow:' $DOC/app-surround.log | tail -1" | tee "$EV/flow.txt"; grep -q 'cover flow' "$EV/flow.txt" && ok "Cover Flow measured" || bad "no Cover Flow report"
    jog 1; key ccp_push 2; key ccp_push 2; key ccp_push 4
    until_guest 60 "$SRC | grep -q ' 61 '" && ok "a song plays (source 0x61)" || bad "no music: $(gx "$SRC; cat $DOC/app-surround.log | tail -n 4")"
    until_guest 30 "grep -a -q play $DOC/resume.place" && ok "the place is on the card" || bad "no place: $(gx "ls -l $DOC; grep surround $LL | tail -8")"
    shot 5_now
    echo "== the side menu"
    key ccp_menu 1.5; shot 6_menu
    s0=$(lines $L); jog 1; l1=$(lines $SL); key ccp_push 1            # its first start takes 5 s and more; a BACK before it shows is lost
    until_guest 40 "tail -n +$((l1 + 1)) $SL | grep -q 'BG request'"; sleep 3; shot 7_sound
    gx "tail -n +$((s0 + 1)) $L | grep -a -iE 'AppSettings|SETTINGS_SOUND|SOFT_SETTINGS|cmd *: *221' | head -12" | tee "$EV/sound.txt"
    [ -s "$EV/sound.txt" ] && ok "the car's settings answer (picture 7)" || bad "nothing in the log: $(gx "grep 'surround' $LL | tail -5")"
    s0=$(lines /usr_data/g80/log/shell.log); key ccp_back 1; until_guest 40 "tail -n +$((s0 + 1)) /usr_data/g80/log/shell.log | grep -q 'FG response'"; shot 8_back
    gx "grep -E 'FG response sent|BG request' /usr_data/g80/log/shell.log | tail -1" | grep -q 'FG response' && ok "BACK returns to Apps (picture 8)" || bad "BACK does not return: $(gx "tail -4 /usr_data/g80/log/shell.log")"
    gx "$SRC" | grep -q ' 61 ' && ok "the music went on" || bad "the source changed: $(gx "$SRC")"
    echo "== Minimize"
    s0=$(lines $LL); key ccp_menu 1.5; shot 8b_minimize; key ccp_push 1
    until_guest 6 "tail -n +$((s0 + 1)) $LL | grep -q 'closed surround'" && ok "the screen closes" || bad "it stays: $(gx "tail -4 $LL")"
    sleep 4; shot 8c_grid; gx "$SRC" | grep -q ' 61 ' && gx 'pgrep aplay' | grep -q . && ok "the music plays on" || bad "no music: $(gx "$SRC; tail -4 $LL")"
    open_tile surround 'ready surround after' && ok "its tile opens it" || bad "it did not open: $(gx "tail -5 $LL")"
    sleep 2; shot 8d_where_it_was        # must show Now Playing
    gx "$SRC" | grep -q ' 61 ' && ok "still playing" || bad "the source changed: $(gx "$SRC")"
}

SP=/rw_data/tmp/speaker
say() { gx "n=1; while [ -e $SP/c\$n ] || [ -e $SP/d\$n ]; do n=\$((n + 1)); done; echo '$1' > $SP/t; mv $SP/t $SP/c\$n"; }
heard() { until_guest "${2:-6}" "tail -n +$((R0 + 1)) $SP/recv.txt | grep -q '$1'"; }
r0() { R0=$(lines $SP/recv.txt); R0=${R0:-0}; }
since() { gx "tail -n +$(($1 + 1)) $2"; }
sent() { since "$1" $L | grep -a -o 'MW to Micom(6) *: *01 1[02] 00 02 .. ..' | sed 's/.*: *//' | tr '\n' ',' ; }

cp_pid() { gx "grep 'open carplay' $LL | tail -1" | sed -n 's/.* pid \([0-9]*\).*/\1/p'; }
plays() { until_guest "${1:-10}" "$SRC | grep -q ' 61 '"; }
now_playing() {   # opens Surround on Now Playing
    apps; open_tile surround 'ready surround after' || return 1
    sleep 2; jog -9 1.5; jog 1; key ccp_push 2; }        # Search, Now Playing

share() {
    local l0 e0 pid
    if ! plays 1; then echo "== music"; now_playing; plays 4 || key ccp_push 2; plays 20 && ok "a song plays" || bad "no music: $(gx "tail -5 $E")"; fi
    echo "== a direction over Surround's music, from an app that does not ask (CarPlay up to 1.7.1)"
    gx "$SRC" | grep -q ' 61 ' || { bad "Surround does not play"; return; }
    l0=$(lines $L); gx "/usr/bin/python /navi/g80apps/speaker/bin/channel.py 3 old" 20 >/dev/null; sleep 2
    sent "$l0" | tee "$EV/direction.txt"; echo
    grep -q '01 12 00 02 2a 01,01 12 00 02 2a 00,01 10 00 02 61 00,$' "$EV/direction.txt" && ok "the channel closes, then Surround's source again, once" || bad "not sent as expected"

    echo "== CarPlay beside Surround"
    apps; key ccp_back 1; key ccp_back 1; key ccp_back 1; key ccp_back 1
    until_guest 5 "tail -4 $LL | grep -q 'closed surround'"; gx "$SRC" | grep -q ' 61 ' && ok "BACK leaves Surround, the music goes on" || bad "no music after BACK: $(gx "tail -4 $LL")"
    apps; open_tile carplay 'ready carplay after' && ok "CarPlay opens" || bad "CarPlay does not open: $(gx "tail -5 $LL")"
    sleep 2; key ccp_back 2; pid=$(cp_pid); l0=$(lines $LL)
    open_tile surround 'ready surround after' && ok "Surround opens" || bad "Surround does not open: $(gx "tail -5 $LL")"
    since "$l0" $LL | grep 'side:' | tee "$EV/side.txt"
    grep -q 'carplay runs on beside' "$EV/side.txt" && ok "CarPlay runs on beside it" || bad "CarPlay was closed: $(since "$l0" $LL | tail -5)"
    [ -n "$pid" ] && gx "[ -d /proc/$pid ] && echo YES" | grep -q YES && [ "$(cp_pid)" = "$pid" ] && ok "the same process ($pid)" || bad "another process than $pid"
    shot 10_surround_beside; key hu_home 2; apps; shot 11_apps_again
    l0=$(lines $LL); key ccp_back 1; key ccp_back 1; key ccp_back 1
    until_guest 5 "tail -n +$((l0 + 1)) $LL | grep -q 'side: carplay is the parked app again'" && ok "Surround closed: CarPlay is the parked app again" || bad "$(since "$l0" $LL)"
    open_tile carplay 'unpark carplay' && ok "its tile brings it back" || bad "no unpark: $(gx "tail -5 $LL")"; shot 12_carplay_again
    key ccp_back 2; now_playing; shot 12b_now

    echo "== an app that asks: it speaks"
    until_guest 5 "[ -e $SP/pid.txt ]" || { bad "the speaker's service does not run: $(gx "grep speaker $LL | tail -5")"; return; }
    gx "cat $SP/env.txt" | grep -q 1 && ok "the launcher shares out the sound" || bad "no G80_AUDIO"
    r0; l0=$(lines $L); e0=$(lines $LL); say 'audio want speech'; heard 'audio yes speech other' && ok "asked, and Surround made room" || bad "no answer: $(gx "tail -3 $SP/recv.txt; tail -4 $LL")"
    gx "/usr/bin/python /navi/g80apps/speaker/bin/channel.py 3" 20 >/dev/null; say 'audio done voice'; sleep 2.5
    sent "$l0" | tee "$EV/speech.txt"; echo; grep -q '01 12 00 02 00 01,01 12 00 02 00 00,01 10 00 02 61 00,$' "$EV/speech.txt" && ok "afterwards the source again, once" || bad "not sent as expected"
    since "$e0" $LL | grep audio: | tee -a "$EV/speech.txt"

    echo "== it plays: the driver chose it"
    r0; l0=$(lines $L); say 'audio want music auto'; heard 'audio no music busy' && ok "by itself it does not get the sound" || bad "auto"
    say 'audio want music driver'; heard 'audio yes music' 8 && ok "for the driver it does" || bad "no answer: $(gx "tail -3 $SP/recv.txt; tail -4 $LL")"
    sent "$l0"; echo; gx "$SRC" | grep -q ' 61 ' && bad "Surround kept the source" || ok "the car's own source was given back first"
    gx "pgrep aplay" | grep -q . && bad "Surround's player still runs" || ok "nobody holds the sound device"
    sleep 1; shot 13_another_app; since "$e0" $LL | grep audio: | tail -4
    say 'audio done music end'; sleep 1; key ccp_push 2
    until_guest 10 "$SRC | grep -q ' 61 '" && ok "play in Surround: it is back" || bad "no music: $(gx "$SRC; tail -4 $LL; tail -5 $E")"; shot 14_back

    echo "== crashes"
    e0=$(lines $LL); r0; say 'audio want talk'; heard 'audio yes talk other' || bad "no talk"; gx 'kill -9 $(cat '$SP'/pid.txt)'
    until_guest 6 "tail -n +$((e0 + 1)) $LL | grep -q 'audio: go surround'" && ok "the speaker dies: the music goes on" || bad "$(since "$e0" $LL | tail -6)"
    until_guest 20 "tail -n +$((e0 + 1)) $LL | grep -q 'service speaker: start'"; sleep 1
    e0=$(lines $LL); l0=$(lines $L); r0; gx 'kill -9 $(pgrep -f surroundd.py | head -1)'; sleep 2.5
    sent "$l0"; echo; gx "$SRC" | grep -q ' 61 ' && bad "the source is still Surround's" || ok "Surround's service dies: the car's own source is back"
    say 'audio want music driver'; heard 'audio yes music' && ok "and the next app gets the sound" || bad "$(since "$e0" $LL | tail -6)"; say 'audio done music'
    until_guest 20 "tail -n +$((e0 + 1)) $LL | grep -q 'service surround: start'" && ok "the service is there again" || bad "$(since "$e0" $LL | tail -6)"
    sleep 3; key ccp_push 5; gx "$SRC" | grep -q ' 61 ' && ok "and plays when asked" || bad "no music: $(gx "tail -5 $E")"; shot 15_after_crash

    echo "== the card is pulled with all of them running"
    l0=$(lines $L); "$emu" sd eject >/dev/null 2>&1; sleep 4; sent "$l0"; echo
    gx "$SRC" | grep -q ' 61 ' && bad "the source is still Surround's" || ok "the car's own source is back"
    gx "ps -eo args | grep -E '^[^ ]*(python|sh|aplay|bin/)[^ ]* .*(g80apps|cp_snd)|bin/(carplay|surround)$' | grep -v grep" | tee "$EV/left.txt"; [ -s "$EV/left.txt" ] && bad "left running" || ok "nothing of the card runs any more"
    gx 'grep -c " /navi " /proc/mounts' | grep -q '^0' && ok "the card is unmounted" || bad "still mounted"
    "$emu" sd insert "$CARD" >/dev/null 2>&1
}

seek_set() {   # on | off: "SEEK controls app music" (launcher 1.18.0, on by default since 1.21.0). The launcher starts again for it, and our service with it
    local l0; l0=$(lines $LL); "$emu" push "$P/tests/keys_e2e_guest.py" /tmp/keys_e2e_guest.py >/dev/null
    gx "python /tmp/keys_e2e_guest.py set $1" 150 | grep -q "PASS the setting is $1" && until_guest 40 "tail -n +$((l0 + 1)) $LL | grep -q 'service surround: start'" \
        && ok "the setting is $1" || { bad "the setting: $(gx "tail -5 $LL")"; return 1; }
    sleep 4; now_playing; plays 4 || key ccp_push 2; plays 20 || { bad "no music: $(gx "tail -5 $E")"; return 1; }; key hu_home 2; }

seek() {
    local t; t=$(mktemp); cat > "$t" <<'P'
# the number of the song that is on, from the service's own line
import socket
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.settimeout(3)
s.connect('/tmp/g80surround.sock')
b = ''
while '\nst\t' not in '\n' + b[:b.rfind('\n') + 1]:
    b += s.recv(4096)
print([x for x in b.split('\n') if x.startswith('st\t')][0].split('\t')[2])
P
    "$emu" push "$t" /tmp/song.py >/dev/null; rm -f "$t"
    echo "== SEEK on the wheel, the setting off"
    seek_set off && {
        "$emu" exec 'SHOW="python /tmp/song.py" python /tmp/keys_e2e_guest.py press 64 65' 110 | tr -d '\r' | tee "$EV/seek_off.txt"
        set -- $(sed -n 's/.*SHOWN //p' "$EV/seek_off.txt")
        [ $# = 3 ] && [ "$1 $1" = "$2 $3" ] && ok "Surround stays on its song ($1)" || bad "the songs: $*"
        [ "$(grep 'CAR \[' "$EV/seek_off.txt" | grep -o 'KEY P\[F[0-9]\]' | wc -l | tr -dc 0-9)" = 2 ] && ok "both presses reach the car" || bad "the car did not get them"
        qs_push; sleep 3; if gx "$SRC" | grep -q ' 61 '; then qs | grep -q '^play' && ok "the music plays on" || bad "silent: $(qs)"
        else qs | grep -qE '^(stop|pause)' && ok "the car changed its source, and Surround let go: $(gx "$SRC" | tail -c 24)" || bad "Surround plays without the source: $(qs)"; fi; }

    echo "== SEEK on the wheel, the setting on"
    seek_set on || return; shot 16_home
    # an album of the card has four songs and goes round, unless a mix or Autoplay goes on behind it; previous within 4 s of a song's start is the one before
    "$emu" exec 'SHOW="python /tmp/song.py" python /tmp/keys_e2e_guest.py press 64 64 65 65' 110 | tr -d '\r' | tee "$EV/seek.txt"
    set -- $(sed -n 's/.*SHOWN //p' "$EV/seek.txt")
    [ $# = 5 ] && { [ "$2 $3" = "$((($1 + 1) % 4)) $((($1 + 2) % 4))" ] || [ "$2 $3" = "$(($1 + 1)) $(($1 + 2))" ]; } && ok "next, next: song $1, $2, $3" || bad "next, next: $*"
    [ $# = 5 ] && [ "$4 $5" = "$2 $1" ] && ok "previous, previous: $4, $5" || bad "previous, previous: $*"
    grep -q 'CAR \[\]' "$EV/seek.txt" && ok "the car did not see it" || bad "the car saw it"
    gx "$SRC" | grep -q ' 61 ' && ok "the music plays on" || bad "the source changed: $(gx "$SRC")"
}

qs_push() {   # /tmp/qs.py [COMMAND ...]: tells the service, then prints "STATE | the song | the queue", as the service says it to the screen
    local t; t=$(mktemp); cat > "$t" <<'P'
import socket
import sys
import time
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.settimeout(3)
s.connect('/tmp/g80surround.sock')
for c in sys.argv[1:]:
    s.sendall(c.replace('_', '\t') + '\n')
    time.sleep(0.5)
s.sendall('list\n')
b, st, up, q = '', None, None, {}
end = time.time() + 5
while (st is None or up is None or len(q) != int(st[10])) and time.time() < end:
    b += s.recv(65536)
    r = b.split('\n')
    b = r.pop()
    for x in [x.split('\t') for x in r]:
        if x[0] == 'qi':
            q[x[1]] = x[3]
        elif x[0] == 'up':
            up = x[2].split()
        elif x[0] == 'st':
            st = x
print('%s | %s | %s' % (st[1], q.get(st[2], '-'), ', '.join([q[i] for i in up])))
P
    "$emu" push "$t" /tmp/qs.py >/dev/null; rm -f "$t"; }
qs() { gx "python /tmp/qs.py $*" 15; }
queue_is() {   # what, the expected line [, limit s]; then the song starts again: its 95 s are over too soon on a busy computer
    until_guest "${3:-6}" "python /tmp/qs.py | grep -qx '$2'" && ok "$1: $2" || bad "$1: $(qs), not $2"; qs seek_1 >/dev/null; }
row() { tap "${2:-300}" $((213 + 96 * $1)); sleep "${3:-1.5}"; }       # line $1 of a list, from the top

close_surround() {   # BACK until its screen is closed; at once when it is not open
    local i; for i in 1 2 3 4 5 6 7 8 9; do gx "grep -E 'open surround|closed surround' $LL | tail -1" | grep -q closed && return 0; key ccp_back 1; done; return 1; }

queue() {
    echo "== the queue"
    plays 1 || { now_playing; plays 4 || key ccp_push 2; plays 20; } || { bad "no music: $(gx "tail -5 $E")"; return; }
    apps; close_surround; qs_push; qs qclear >/dev/null; now_playing || { bad "Surround does not open: $(gx "tail -5 $LL")"; return; }
    key ccp_back 1.5; row 4; row 0; shot 17_album; row 0 800 3               # Search, Now Playing, New, Cover Flow, Albums; the first; its first song
    queue_is "an album plays, nothing is queued" 'play | Song 0.1 | '
    key ccp_back 1.5; tap 1225 405; sleep 1; tap 1225 501; queue_is "+ beside two songs" 'play | Song 0.1 | Song 0.3, Song 0.4'
    sleep 1; shot 18_added                                                  # two ticks, and 2 in the title bar
    jog -9; jog 1; key ccp_right 1; queue_is "the dial tilted to the right on a song" 'play | Song 0.1 | Song 0.3, Song 0.4, Song 0.2'
    shot 19_added_by_dial                                                   # 3 in the title bar
    tap 1110 129; sleep 1.5; shot 20_queue
    row 1; tap 1040 334; queue_is "the title bar opens the queue; Move to Top" 'play | Song 0.1 | Song 0.4, Song 0.3, Song 0.2'
    sleep 1; tap 1153 440; queue_is "Down" 'play | Song 0.1 | Song 0.3, Song 0.4, Song 0.2'
    sleep 1; tap 930 440; queue_is "Up" 'play | Song 0.1 | Song 0.4, Song 0.3, Song 0.2'
    row 2; tap 1040 546; queue_is "Remove" 'play | Song 0.1 | Song 0.4, Song 0.3'
    sleep 1; shot 21_queue_two; row 0; tap 1040 228; queue_is "Play Now" 'play | Song 0.4 | Song 0.3' 10
    gx "$SRC" | grep -q ' 61 ' && ok "the source is still ours" || bad "the source changed: $(gx "$SRC")"; sleep 1; shot 22_now_from_queue

    echo "== the queue stays: the screen closed, another album, the service dead"
    local l0; close_surround && ok "BACK closes the screen" || bad "it stays: $(gx "tail -4 $LL")"
    queue_is "the player keeps it" 'play | Song 0.4 | Song 0.3'
    apps; open_tile surround 'ready surround after' && ok "Surround opens again" || bad "it did not open: $(gx "tail -5 $LL")"; sleep 2; jog -9
    shot 23_main_again                                                      # Search, Now Playing, Queue ...; 1 in the title bar
    row 2; shot 24_queue_again; row 0; key ccp_push 1; jog 1; key ccp_push 1; queue_is "the new screen has it: Remove with the dial" 'play | Song 0.4 | '
    key ccp_back 1.5; row 4; row 1; tap 1225 213; sleep 1; tap 1225 309; queue_is "two songs of the second album" 'play | Song 0.4 | Song 1.1, Song 1.2'
    row 3 800 3; queue_is "its fourth song plays, the queue stays" 'play | Song 1.4 | Song 1.1, Song 1.2'
    qs seek_80 >/dev/null; queue_is "the song ends: the queue's first" 'play | Song 1.1 | Song 1.2' 40; sleep 3
    l0=$(lines $LL); gx 'kill -9 $(pgrep -f surroundd.py | head -1)'
    until_guest 20 "tail -n +$((l0 + 1)) $LL | grep -q 'service surround: start'" && ok "the service was killed and is there again" || bad "no service: $(gx "tail -5 $LL")"
    until_guest 10 "python /tmp/qs.py | grep -q ' | Song 1.1 | Song 1.2\$'" && ok "with the queue, from the card" || bad "not the queue: $(qs)"
    plays 8 || key ccp_push 2; plays 1 || qs resume >/dev/null; plays 20 && ok "and plays" || bad "no music: $(gx "tail -5 $E")"; shot 25_after_kill
}

wind_at() { gx "python /tmp/at.py" 15; }         # STATE SONG SECONDS
wind_is() {   # what, state, seconds from, to
    local a; a=$(wind_at); set -- "$1" "$2" "$3" "$4" $a
    [ "$5 $6" = "$2 $WS" ] && [ "$7" -ge "$3" ] && [ "$7" -le "$4" ] && ok "$1: $a" || bad "$1: '$a', not $2 $WS $3-$4"; }
wind() {
    local t p; t=$(mktemp); cat > "$t" <<'P'
import socket
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.settimeout(3)
s.connect('/tmp/g80surround.sock')
b = ''
while '\nst\t' not in '\n' + b[:b.rfind('\n') + 1]:
    b += s.recv(4096)
f = [x for x in b.split('\n') if x.startswith('st\t')][0].split('\t')
print('%s %s %d' % (f[1], f[2], round(float(f[3]))))
P
    "$emu" push "$t" /tmp/at.py >/dev/null; rm -f "$t"
    echo "== the dial on the time bar"
    apps; close_surround; now_playing || { bad "Surround does not open: $(gx "tail -5 $LL")"; return; }
    plays 4 || key ccp_push 2; plays 20 || { bad "no music: $(gx "tail -5 $E")"; return; }
    jog -9; shot 26_bar; key ccp_push 1; jog -30 2; key ccp_push 2          # the start, then paused
    set -- $(wind_at); WS=$2; p=$3; [ "$1" = pause ] && [ "$p" -lt 12 ] && ok "back at the start, paused: $*" || bad "not paused at the start: $*"
    jog 4 2; wind_is "four clicks on, still paused" pause $((p + 19)) $((p + 21)); shot 27_wind
    jog -2 2; wind_is "two back" pause $((p + 9)) $((p + 11))
    jog 60 5; wind_is "far beyond the end: 3 s are left, the same song" pause 91 92; shot 28_wind_end
    jog -5 2; set -- $(wind_at); p=$3; key ccp_push 3; wind_is "play goes on there" play $((p + 1)) $((p + 9))
    jog -4 2; wind_is "turned while it plays: it plays on from there" play $((p - 19)) $((p - 4))
    gx 'pgrep aplay' | grep -q . && gx "$SRC" | grep -q ' 61 ' && ok "the sound goes on" || bad "no sound: $(gx "tail -5 $E")"
    gx "grep -cE 'the player ended|skipped' $E" | grep -q '^0' && ok "the player never stopped, no damaged frame" || bad "$(gx "grep -E 'the player ended|skipped' $E")"
    key ccp_back 1.5; shot 29_after_back; gx "grep -E 'open surround|closed surround' $LL | tail -1" | grep -q open && ok "BACK ends it, Now Playing stays" || bad "BACK closed the app"
}

autoplay() {
    echo "== Autoplay: the album is over, the screen is closed"
    apps; close_surround; qs_push; qs qclear autoplay_1 >/dev/null; now_playing || { bad "Surround does not open: $(gx "tail -5 $LL")"; return; }
    key ccp_back 1.5; row 4; row 0; row 3 800 3                             # Albums, the first, its fourth and last song
    queue_is "the album's last song plays" 'play | Song 0.4 | ' 10; shot 30_next
    close_surround && ok "the screen is closed" || bad "it stays: $(gx "tail -4 $LL")"
    qs seek_88 >/dev/null; queue_is "a song of the album that is like it" 'play | Song 3.. | ' 40
    plays 20 && ok "and it is heard" || bad "no music: $(gx "tail -5 $E")"
    echo "== Play Similar Songs: the song that is on plays on"
    local a b; now_playing || { bad "Surround does not open: $(gx "tail -5 $LL")"; return; }
    shot 31_autoplay; a=$(qs); key ccp_menu 1.5; jog 3; key ccp_push 1.5; shot 32_more; key ccp_push 2; b=$(qs); shot 33_mix
    [ -n "$a" ] && [ "$a" = "$b" ] && ok "still $b" || bad "it was '$a', now '$b'"
    gx "grep -c 'the player ended' $E" | grep -q '^0' && ok "the output was not opened again" || bad "$(gx "grep 'the player ended' $E")"
    qs next >/dev/null; queue_is "then a similar one" 'play | Song 0.. | '
}

JB=/usr_data/g80/store/surround
store() {
    local a="Band 1 - Record 1" n t0
    echo "== Store in Jukebox, while music plays"
    gx "rm -rf '$JB/$a'"; apps; close_surround; qs_push; qs qclear >/dev/null; now_playing || { bad "Surround does not open: $(gx "tail -5 $LL")"; return; }
    key ccp_back 1.5; row 4; row 1 800 2                             # Albums, the second one
    key ccp_menu 1.5; jog 5; shot 34_store; t0=$SECONDS; key ccp_push 2; shot 35_storing
    close_surround && ok "the screen is closed" || bad "it stays: $(gx "tail -4 $LL")"
    until_guest 90 "[ -d '$JB/$a' ]" && ok "stored, $((SECONDS - t0)) s" || { bad "not stored: $(gx "ls -la $JB; tail -5 $E")"; return; }
    n=$(gx "diff -r '/navi/Surround/$a' '$JB/$a' && ls '$JB/$a' | wc -l"); [ "$(echo "$n" | tr -dc 0-9a-zA-Z)" = 6 ] && ok "all 6 files are the same" || bad "$n"
    gx "ls -ld '$JB/$a'" | tee "$EV/store.txt" | grep -q 'meego meego' && ok "it is meego's" || bad "$(cat "$EV/store.txt")"
    gx "grep -c 'the player ended' $E" | grep -q '^0' && plays && ok "the music played on" || bad "$(gx "$SRC; tail -5 $E")"
    echo "== the card has lost the album"
    local I="$CARD@@1M" l0; l0=$(lines $LL); "$emu" sd eject >/dev/null 2>&1; sleep 5
    MTOOLS_SKIP_CHECK=1 mdeltree -i "$I" "::/Surround/$a" || { bad "the card image"; return; }
    "$emu" sd insert "$CARD" >/dev/null 2>&1; until_guest 40 "tail -n +$((l0 + 1)) $LL | grep -q 'scan:.*surround'"; sleep 4; key ccp_home 2
    apps; open_tile surround 'ready surround after' || { bad "it did not open: $(gx "tail -5 $LL")"; return; }
    sleep 3; jog -9 1.5; row 4; shot 36_albums; row 1 800 2; shot 37_page; key ccp_push 4; qs_push
    queue_is "it plays from the Jukebox" 'play | Song 1.1 | ' 20; plays 20 && ok "and it is heard" || bad "no music: $(gx "tail -5 $E")"
    gx "ls -l /proc/\$(pgrep -f surroundd.py | head -1)/fd" | grep -q "$JB" && ok "its file is open there" || echo "  (the player does not hold the file open)"
    echo "== Remove from Jukebox: asked twice"
    key ccp_back 1.5; key ccp_menu 1.5; jog 5; shot 38_remove; key ccp_push 0.7; shot 39_sure; gx "[ -d '$JB/$a' ] && echo there" | grep -q there && ok "still there after the first press" || bad "gone at once"
    key ccp_push 2; until_guest 15 "[ ! -e '$JB/$a' ]" && ok "removed" || bad "still there: $(gx "ls -la $JB; tail -4 $E")"
    until_guest 6 "python /tmp/qs.py | grep -q '^stop'" && ok "its music has stopped" || bad "$(qs)"
    sleep 2; shot 40_removed; row 1; plays 20 && ok "Continue plays the last song that is still there" || bad "no music: $(gx "tail -5 $E")"
    gx "ls -A $JB | wc -l" | grep -q '^0' && ok "nothing is left" || bad "$(gx "ls -la $JB")"
}

cut_power() {
    echo "== the power goes while music plays"
    sleep 12; gx "strings $DOC/resume.place" | cut -c1-60 | tee "$EV/place.txt"
    local b b1 t0 q; qs_push; q=$(qs); b=$(gx 'cat /proc/sys/kernel/random/boot_id'); echo system_reset | nc -w 1 127.0.0.1 4556 >/dev/null; t0=$SECONDS
    while [ $((SECONDS - t0)) -lt 240 ]; do sleep 3; b1=$(gx 'cat /proc/sys/kernel/random/boot_id' 8 | grep -E '^[0-9a-f-]{36}$'); [ -n "$b1" ] && [ "$b1" != "$b" ] && break; done
    [ -n "$b1" ] && [ "$b1" != "$b" ] && ok "a new boot after $((SECONDS - t0)) s" || { bad "no new boot"; return; }
    until_guest 200 "grep -a -q 'going on by itself: over' $E" && ok "the service goes on" || bad "nothing from the service: $(gx "cat $E")"
    until_guest 60 "$SRC | grep -q ' 61 '" && ok "the music goes on by itself, $((SECONDS - t0)) s after the cut" || bad "no music: $(gx "$SRC")"
    qs_push; b1=$(qs); [ -n "$q" ] && [ "$b1" = "$q" ] && ok "the same song and queue: $q" || bad "it was '$q', now '$b1'"
    gx "cat $E; $SRC; cut -d' ' -f1 /proc/uptime" | tee "$EV/resume.txt"
    apps; sleep 2; shot 9_after_boot
}
"$emu" status | grep -q '^running' || { echo "the unit does not run" >&2; exit 2; }
if ! curl -s -o /dev/null "$W/api/status"; then "$emu" web --port 8080 > "$EV/web.txt" 2>&1 & w=$!; trap 'pkill -P $w; kill $w' EXIT; sleep 3; fi
[ $# -gt 0 ] || set -- menu share
for x in "$@"; do case $x in menu) menu ;; share) share ;; seek) seek ;; queue) queue ;; wind) wind ;; autoplay) autoplay ;; store) store ;; cut) cut_power ;; esac; done
echo "RESULT $BAD failed"; [ $BAD = 0 ]
