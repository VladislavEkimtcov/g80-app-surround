#!/usr/bin/env bash
# test.sh: the player's tests, then the UI headless with a small library and a stand-in player (screenshots in
# build/host/surround/screens/run), then the target build. LIB=<folder> uses another library, for the pictures.
# The parts of the UI tests run side by side, each with its own data folder and log; inside a part the order matters.
set -euo pipefail
D="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export G80_PLATFORM="${G80_PLATFORM:-$D/../g80-platform}"
B="$D/build/host/surround"
fail() { echo "FAIL: $*" >&2; exit 1; }
exec 3<&-
echo "== player"
mkdir -p "$D/build"
python3 -W ignore "$D/tests/test_surroundd.py" >"$D/build/player.log" 2>&1 & PLAYER=$!        # 12 s, beside the rest
"$D/build.sh" host >/dev/null; "$D/build.sh" tests >/dev/null; "$D/build.sh" flowgen
python3 -W ignore "$D/tests/test_both.py" >"$D/build/both.log" 2>&1 & BOTH=$!                  # the screen and the player together, 20 s
T="$B/screens"; rm -rf "$T"; mkdir -p "$T/app" "$T/lib"
L="${LIB:-$T/lib}"
if [ -z "${LIB:-}" ]; then
    for i in 1 2 3; do mkdir "$L/Artist $i - Album $i"; for n in 01 02 03 04 05 06 07 08; do echo x > "$L/Artist $i - Album $i/$n Song $i.$n.ac3"; done; done
    echo x > "$L/Artist 3 - Album 3/09 Disc song.dts"
    printf '{"artist":"The Artist 2","album":"Album \\"2\\"","year":1999,"genre":"Rock","tracks":[{"title":"One","file":"01 Song 2.01.ac3","secs":200},{"title":"Two","file":"../x.ac3"},{"title":"Three","file":"03 Song 2.03.ac3","secs":61}]}' > "$L/Artist 2 - Album 2/album.json"
    mkdir "$L/empty"; echo '{broken' > "$L/Artist 1 - Album 1/album.json"
fi
export G80_SURROUND_FAKE=1
PARTS=()
# on a small computer one after the other: the player's tests beside them measure times
pace() { [ "$(getconf _NPROCESSORS_ONLN)" -ge 8 ] || while kill -0 "$!" 2>/dev/null; do sleep 0.1; done; }
part() { DATA="$T/data-$1"; export G80_LOG_DIR="$T/log-$1"; }        # first line of a part
run() {   # run NAME < script
    cat > "$T/$1.txt"
    G80_HEADLESS="$T/run/$1" G80_SCRIPT="$T/$1.txt" G80_APP_DIR="$T/app" G80_DATA_DIR="$DATA" G80_SURROUND_ROOT="$L" "$B/surround" || fail "$1: exit $?"
}
S="$T/sug"; mkdir -p "$S"
salbum() {
    mkdir -p "$S/$1"
    echo x > "$S/$1/01 Opening.ac3"; echo x > "$S/$1/02 Finale.ac3"
    [ -n "${2:-}" ] && printf '%s\n' "$2" > "$S/$1/album.json"
}
salbum "Band A - Cosmic Voyage" '{"artist":"Band A","album":"Cosmic Voyage","year":1975,"genre":"Rock","genres":["prog-rock","space-rock"],"vibes":["spatial","atmospheric","epic","cinematic"]}'
salbum "Band B - Orbit Echo"    '{"artist":"Band B","album":"Orbit Echo","year":1974,"genre":"Rock","genres":["prog-rock","space-rock","art-rock"],"vibes":["spatial","atmospheric","hypnotic","cinematic"]}'
salbum "Band B - Orbit Two"     '{"artist":"Band B","album":"Orbit Two","year":1976,"genre":"Rock","genres":["prog-rock","space-rock"],"vibes":["spatial","atmospheric","epic"]}'
salbum "Band B - Orbit Three"   '{"artist":"Band B","album":"Orbit Three","year":1977,"genre":"Rock","genres":["prog-rock","space-rock"],"vibes":["spatial","atmospheric","cinematic"]}'
salbum "Band C - Night Trio"    '{"artist":"Band C","album":"Night Trio","year":1969,"genre":"Jazz","genres":["modal-jazz","jazz-fusion"],"vibes":["nocturnal","moody","smooth","virtuosic"]}'
salbum "Band D - Iron Hammer"   '{"artist":"Band D","album":"Iron Hammer","year":1981,"genre":"Metal","genres":["heavy-metal","hard-rock"],"vibes":["dark","heavy","raw","rebellious"],"tracks":[{"title":"Intro (Live)","file":"01 Opening.ac3","secs":95},{"title":"Hammer Down","file":"02 Finale.ac3","secs":240}]}'
salbum "Band E - Velvet Rain"   '{"artist":"Band E","album":"Velvet Rain","year":1985,"tracks":[{"title":"Rain","file":"01 Opening.ac3","secs":210}]}'
salbum "Band F - Old Tape"      '{"artist":"Band F","album":"Old Tape","year":1972,"genre":"Rock"}'
printf '{"albums":{"Band E - Velvet Rain":{"genres":["sophisti-pop","synth-pop"],"vibes":["nocturnal","atmospheric","smooth","late-rain-drive"]}}}\n' > "$S/tags.json"
(
part play
echo "== browse, sound check, play"
run a <<'S'
parked 0
wait 300
shot 01_main
key down press
key down press
key push press
wait 1500
shot 02_flow
key jog press 2
wait 90
shot 03_flow_moving
wait 1500
shot 04_flow_end
key push press
wait 300
shot 05_tracks
key jog press 1
key push press
expect-title check 0 flag 0
shot 06_check_volume
key push press
wait 1000
shot 07_check_listen
wait 8000
shot 08_check_question
key jog press 1
key push press
expect-title check 0 stereo 0
key push press
wait 9000
key push press
wait 200
shot 09_check_stereo_works
key back press
key back press
key back press
key back press
key back press
S
grep -q '"ac3": 3' "$DATA/surround.json" || fail "the stereo answer is not kept"
rm -rf "$DATA"
run b <<'S'
parked 1
key jog press 3
key push press
wait 500
shot 10_albums
key push press
key push press
key push press
wait 9000
key push press
wait 200
shot 11_check_surround_works
key push press
wait 65000
shot 12_now
key jog press 2
key push press
key jog press 1
key push press
wait 300
shot 13_now_shuffle_repeat
tap 1000 356
wait 300
shot 14_now_seek
key right press
wait 300
shot 15_next
key jog press -3
key push press
wait 300
shot 16_paused
key back press
key back press
wait 300
shot 17_albums_now
key back press
wait 300
shot 18_main_now
key jog press 2
key push press
wait 500
shot 19_songs
key jog press 9
wait 500
shot 20_songs_down
key back press
key jog press 9
key push press
shot 21_settings
key back press
key jog press -3
key push press
wait 500
shot 22_artists
key back press
key back press
S
grep -q '"ac3": 1, "dts": 0' "$DATA/surround.json" || fail "the surround answer is not kept"
tail -1 "$T/run/b/proto.txt" | grep -q '^back-unhandled' || fail "BACK must end in back-unhandled"
echo "== the bubble: above the controls, gone with the next touch, which still works"
G80_SURROUND_SAY=other run n <<'S'
parked 1
key jog press 3
key push press
key push press
key push press
wait 1500
tap 1000 356
wait 300
shot 43_bubble
tap 719 496
wait 300
shot 44_bubble_gone_paused
key back press
key back press
key back press
key back press
S
echo "== the dial on the time bar: a ring, then winding; the shown place follows at once"
run t <<'S'
parked 1
key jog press 3
key push press
key push press
key push press
wait 1500
expect-title now Song 1.01 1
key jog press -9
expect-title now Song 1.01 -1
wait 100
shot 62_bar_selected
key push press
expect-title now Song 1.01 seek
key jog press 2
wait 50
shot 63_wind
wait 200
key jog press 9
wait 50
shot 64_wind_fast
key push press
wait 300
shot 65_wind_paused
key up press
key jog press 30
key jog press 30
wait 500
expect-title now Song 1.01 seek
shot 66_wind_end
key jog press -30
key jog press -30
wait 50
shot 67_wind_start
key back press
expect-title now Song 1.01 -1
key jog press 1
expect-title now Song 1.01 0
key jog press -1
key push press
tap 1000 356
wait 100
expect-title now Song 1.01 seek
shot 68_wind_touch
key menu press
expect-title menu 0 of 8
key menu press
expect-title now Song 1.01 -1
key push press
tap 845 496
wait 200
expect-title now Song 1.02 2
key jog press -9
key push press
key left press
wait 200
expect-title now Song 1.01 -1
key back press
expect-title Song 1.01 0
key back press
key back press
key back press
S
echo "== the car's sound test has answered already"
rm -rf "$DATA"; mkdir -p "$T/x29/x29_20261223_100000" "$T/x29/x30_20261223_100000"
printf 'ref=all\nac3_flag=each\n' > "$T/x29/x29_20261223_100000/routes.txt"          # an older run does not count
printf 'ref=all\nac3_flag=noise\nac3_raw=each (car switched to 0x11)\ndts_flag=no-answer\nunit_ac3=each\n' > "$T/x29/x30_20261223_100000/routes.txt"
export G80_SURROUND_X29="$T/x29/*/routes.txt"
run d <<'S'
parked 1
key jog press 3
key push press
key push press
key push press
wait 1500
shot 24_plays_without_check
key back press
key back press
key back press
key back press
S
unset G80_SURROUND_X29
grep -q '"ac3": 2, "dts": 0' "$DATA/surround.json" || fail "the sound test's answer is not used"
:
) >"$T/part-play.txt" 2>&1 & PARTS+=($!:play); pace
(
part search
echo "== search"
mkdir -p "$T/find"
album() { mkdir -p "$T/find/$1"; echo x > "$T/find/$1/01 a.ac3"; printf '{"artist":"%s","album":"%s","tracks":[{"title":"%s","file":"01 a.ac3"}]}' "$2" "$3" "$4" > "$T/find/$1/album.json"; }
album 1 R.E.M. Up "Don't Stop"; album 2 Jay-Z "Black Album" "One"; album 3 AC/DC "Back in Black" "Two"; album 4 "Beyoncé" "Four" "Three"; album 5 "Pink Floyd" "The Wall" "Hey You"
"$B/t_search" "$T/find" || fail "search"
run s <<'S'
parked 1
wait 200
key push press
expect-title search 0
shot 25_search_empty
tap 1160 233
tap 1010 453
tap 716 233
wait 200
shot 26_search_one
tap 1227 125
tap 600 563
wait 200
shot 27_search_123
tap 641 233
wait 200
shot 28_search_num
tap 600 563
tap 1227 125
tap 604 343
tap 789 233
tap 863 233
wait 200
shot 29_search_art
tap 1180 563
wait 200
shot 30_search_results_focus
key push press
expect-title tracks 0
key back press
expect-title search ART 0
tap 1196 453
wait 200
shot 31_search_bs
tap 1196 453
tap 1196 453
tap 640 453
tap 640 453
wait 200
shot 32_search_nomatch
key back press
expect-title main 0
key back press
S
echo "== search with the dial alone, as on the factory keypad"
run k <<'S'
parked 1
wait 200
key push press
expect-title search 0
key jog press 9
key push press
expect-title search P 0
key jog press 1
key push press
expect-title search PA 0
key jog press -10
key push press
expect-title search PAQ 0
key jog press 26
wait 100
shot 33_dial_backspace
key push press
expect-title search PA 0
key jog press 2
key push press
key jog press -1
key push press
key jog press -27
key push press
expect-title search PA 1 0
key jog press -1
wait 100
shot 34_dial_round_to_clear
key push press
expect-title search 0
key jog press -2
key push press
key jog press -16
key push press
expect-title search A 0
key jog press -12
wait 100
shot 35_dial_results
key push press
wait 100
shot 36_dial_in_results
key push press
expect-title tracks 0
key back press
expect-title search A 0
key right press
key left press
key back press
key back press
S
:
) >"$T/part-search.txt" 2>&1 & PARTS+=($!:search); pace
(
part menu
echo "== side menu, Cover Flow from files"
F="$T/flow"; mkdir -p "$F"
for i in 1 2 3 4 5 6 7 8 9; do mkdir "$F/$i"; echo x > "$F/$i/01 a.ac3"; ffmpeg -v error -f lavfi -i "testsrc2=size=400x400,hue=h=$((i * 40))" -frames:v 1 "$F/$i/cover.jpg"; done
"$B/flowgen" "$F"/[1-7] >/dev/null; echo x >> "$F/7/cover.jpg"                      # 7: the file is of another cover; 8, 9: none
rm -rf "$DATA" "$G80_LOG_DIR"; mkdir "$DATA"; echo '{"ac3": 1, "dts": 1}' > "$DATA/surround.json"
L="$F"; run m <<'S'
parked 1
wait 800
key menu press
expect-title menu 0 of 5
shot 38_menu
key jog press 2
key push press
expect-title menu 2 of 5
key jog press 1
key push press
expect-title menu 3 of 5
key menu press
expect-title main 0
key jog press 2
key push press
expect-title flow 0
wait 200
key jog press 2
wait 80
shot 39_flow_turning
wait 1000
shot 40_flow
key jog press 9
wait 6000
expect-title flow 8
shot 41_flow_made_here
key push press
key push press
wait 300
tap 1230 36
expect-title menu 0 of 8
shot 42_menu_playing
key jog press 9
expect-title menu 7 of 8
key push press
wait 300
key menu press
expect-title menu 0 of 8
tap 300 300
key back press
key back press
key back press
key back press
S
python3 -c 'import json, sys; d = json.load(open(sys.argv[1], encoding="utf-8")); assert d["resume"] == 0 and d["autoplay"] == 0 and d["song"].endswith("/9/01 a.ac3")' "$DATA/surround.json" || fail "surround.json: $(cat -v "$DATA/surround.json")"
grep -h 'cover flow:' "$G80_LOG_DIR"/* || fail "no Cover Flow report"
echo "== Minimize: the screen closes, the next start goes back to where it was, once"
run w <<'S'
parked 1
wait 200
key jog press 3
key push press
key jog press 3
key push press
expect-title tracks 0
key menu press
expect-title menu 0 of 7
shot 45_minimize
key push press
S
grep -q '^back-unhandled' "$T/run/w/proto.txt" || fail "Minimize must end in back-unhandled"
grep -q '"screens": "9 9 ' "$DATA/surround.json" || fail "Minimize keeps no screens: $(cat -v "$DATA/surround.json")"
run x <<'S'
parked 1
wait 300
shot 46_back_where_it_was
key jog press 1
expect-title tracks 0
key back press
expect-title flow 3
key back press
expect-title main 3
key jog press -3
key push press
tap 641 233
wait 200
key menu press
key push press
S
run y <<'S'
parked 1
wait 200
shot 47_back_in_search
key back press
expect-title main 0
key push press
expect-title search 0
key back press
key back press
S
run z <<'S'
parked 1
wait 200
key jog press 1
expect-title main 1
key back press
S
grep -q '"screens"' "$DATA/surround.json" && fail "the screens are kept after they were used"
:
) >"$T/part-menu.txt" 2>&1 & PARTS+=($!:menu); pace
(
part queue
echo "== the queue: + beside a song, the title bar's button, the buttons, the dial"
L="$T/lib"; rm -rf "$DATA"; mkdir "$DATA"; echo '{"ac3": 1, "dts": 1}' > "$DATA/surround.json"
run q <<'S'
parked 1
key jog press 3
key push press
key jog press 1
key push press
expect-title tracks 0
tap 1225 216
wait 200
expect-title tracks 1
tap 1225 312
tap 1225 408
wait 200
shot 50_queue_added
tap 1225 216
wait 200
tap 1225 216
wait 200
tap 1110 36
expect-title queue 3 0
shot 51_queue
tap 300 312
expect-title queue 3 2
tap 930 347
wait 200
expect-title queue 3 1
tap 1040 241
wait 200
expect-title queue 3 0
key push press
expect-title queue 3 button 0 0
key jog press 1
expect-title queue 3 button 3 0
key push press
wait 200
expect-title queue 3 button 3 1
shot 52_queue_dial
key jog press 1
key push press
wait 200
expect-title queue 2 button 4 1
key back press
expect-title queue 2 1
tap 1040 135
wait 200
expect-title now Song 1.04 1
shot 53_now_from_the_queue
key jog press 4
expect-title now Song 1.04 5
key push press
expect-title queue 1 0
tap 1040 559
wait 200
expect-title queue 1 0
shot 54_queue_sure
wait 4500
tap 1040 559
wait 200
expect-title queue 1 0
tap 1040 559
wait 200
expect-title queue 0 0
shot 55_queue_empty
tap 1110 36
expect-title Song 1.04 1
key back press
key back press
key back press
S
run r <<'S'
parked 1
key jog press 3
key push press
key jog press 1
key menu press
expect-title menu 0 of 7
key jog press 2
wait 100
shot 56_menu_add
key push press
wait 200
shot 57_album_added
key push press
wait 100
shot 58_album_in_queue
key push press
wait 200
tap 1110 36
expect-title queue 8 0
key back press
expect-title now Song 1.01 1
S
echo '{"ac3": 1, "dts": 1}' > "$DATA/surround.json"
run u <<'S'
parked 1
key jog press 5
key push press
key jog press 3
key right press
wait 200
key right press
wait 200
key right press
key jog press 1
key right press
wait 200
shot 59_songs_added
key menu press
expect-title menu 0 of 8
key back press
tap 300 600
wait 300
tap 1110 36
expect-title queue 2 0
tap 1040 135
wait 200
key menu press
expect-title menu 0 of 8
key back press
key back press
expect-title queue 1 0
key back press
key back press
key back press
expect-title Song 1.02 7
wait 100
shot 60_main_with_queue
key jog press -5
key push press
expect-title queue 1 0
key back press
key push press
key back press
key jog press -2
key push press
tap 678 343
wait 200
tap 476 120
wait 200
shot 61_search_add
tap 1110 36
expect-title queue 2 0
S
:
) >"$T/part-queue.txt" 2>&1 & PARTS+=($!:queue); pace
(
part new
echo "== names the unit cannot say: album.json has the accents, the folder has what readdir says of it"
A="$T/accents"; mkdir -p "$A/Nobody - Test" "$A/Zo? - Test"
echo x > "$A/Nobody - Test/07 D?j? Vu (ft. ?ngstr?m).ac3"; echo x > "$A/Zo? - Test/01 Something.ac3"
printf '{"artist":"Nobody","album":"Test","tracks":[{"title":"Déjà Vu (ft. Ångström)","file":"07 Déjà Vu (ft. Ångström).ac3","secs":300}]}' > "$A/Nobody - Test/album.json"
mkdir -p "$A/No List"; echo x > "$A/No List/02 Caf? del Mar.ac3"
"$B/t_search" "$A" --paths > "$T/accents.txt" || fail "a song with an accent has no file: $(cat "$T/accents.txt")"
echo "== New: the albums put on the card last, newest first; what is older than 60 days beside the newest, or not among the last 20, is not there"
N="$T/new"; mkdir -p "$N"
fresh() { mkdir -p "$N/$1"; echo x > "$N/$1/01 a.ac3"; touch -t "$2" "$N/$1"; }        # on the Mac a folder is as old as it says
fresh "A - Newest" 201903100000; fresh "B - Too old" 201901080000; fresh "C - Just in time" 201901100000; fresh "D - Second" 201903090000
touch "$N/D - Second/01 a.ac3"; touch "$N/B - Too old"                                 # a new flow.bin makes no album new
"$B/t_search" "$N" --new > "$T/new.txt"; printf 'Newest\nSecond\nJust in time\n' | diff - "$T/new.txt" || fail "New: which albums, in which order"
rm -rf "$DATA"; mkdir "$DATA"; echo '{"ac3": 1, "dts": 1}' > "$DATA/surround.json"
L="$N"; run e <<'S'
parked 1
key jog press 1
wait 100
shot 70_main_new
key push press
expect-title new 0
key jog press 9
expect-title new 2
wait 200
shot 71_new
key jog press -1
key push press
expect-title tracks 0
key push press
expect-title now a 1
key back press
key back press
expect-title a 1
wait 100
shot 72_new_playing
key back press
key jog press -9
key jog press 2
key push press
key jog press 1
key menu press
key push press
S
run f <<'S'
parked 1
wait 200
key jog press 1
expect-title new 2
key back press
expect-title main 2
key back press
S
for i in $(seq 10 40); do fresh "E - Later $i" "2019031100$i"; done
"$B/t_search" "$N" --new > "$T/new.txt"; [ "$(wc -l < "$T/new.txt" | tr -d ' ') $(head -1 "$T/new.txt") $(tail -1 "$T/new.txt")" = "20 Later 40 Later 21" ] || fail "New: the last 20: $(cat "$T/new.txt")"
:
) >"$T/part-new.txt" 2>&1 & PARTS+=($!:new); pace
(
part suggest
echo "== suggestions: genres, vibes, sidecar tags.json, MMR diversity, moods, UI"
"$B/t_suggest" "$S" || fail "suggestions"
rm -rf "$DATA"; mkdir "$DATA"; echo '{"ac3": 1, "dts": 1}' > "$DATA/surround.json"
L="$S"; run g <<'S'
parked 1
key jog press 7
wait 100
shot 80_main_suggest
key push press
expect-title suggest -2
wait 200
shot 81_suggest_for_you
key jog press 1
expect-title suggest -1
key push press
expect-title moods 0
wait 200
shot 82_moods
key back press
expect-title suggest -1
key right press
expect-title suggest 0
key left press
expect-title suggest -2
tap 220 580
expect-title moods 0
tap 300 150
expect-title suggest -1
wait 200
shot 83_suggest_mood
key jog press 1
expect-title suggest 0
key push press
expect-title tracks 0
key back press
expect-title suggest 0
key back press
key back press
key back press
key jog press -9
key jog press 3
key push press
key menu press
expect-title menu 0 of 7
shot 84_menu_like
key jog press 3
key push press
wait 100
expect-title more 1 of 7
shot 85_more
key back press
expect-title menu 3 of 7
key push press
expect-title more 1 of 7
key jog press 1
key push press
expect-title suggest -1
wait 200
shot 86_suggest_like
key menu press
key menu press
expect-title suggest -1
key back press
expect-title albums 0
key push press
expect-title tracks 0
shot 96_album
tap 224 580
expect-title more 1 of 7
key back press
expect-title tracks 0
key back press
key back press
S
:
) >"$T/part-suggest.txt" 2>&1 & PARTS+=($!:suggest); pace
(
part like
echo "== more like this: from the song that plays, which plays on; never; Autoplay behind an album; the menu keeps its last line"
rm -rf "$DATA"; mkdir "$DATA"; echo '{"ac3": 1, "dts": 1}' > "$DATA/surround.json"; L="$S"
run h <<'S'
parked 1
key jog press 3
key push press
key push press
key push press
wait 1500
expect-title now Opening 1
shot 87_now_next
key right press
wait 200
expect-title now Finale 1
key right press
wait 300
shot 88_now_autoplay
key left press
wait 200
expect-title now Finale 1
key menu press
expect-title menu 0 of 8
key jog press 3
key push press
expect-title more 1 of 7
shot 89_more_now
key push press
wait 300
expect-title now Finale 1
shot 90_plays_on
key right press
wait 300
shot 91_now_mix
key menu press
key jog press 9
expect-title menu 7 of 8
key back press
key back press
key back press
key back press
key back press
S
echo "== Suggestions, minimized: opened again where it was"
rm -rf "$DATA"; mkdir "$DATA"; echo '{"ac3": 1, "dts": 1}' > "$DATA/surround.json"
run i <<'S'
parked 1
key jog press 7
key push press
key jog press 1
key push press
key jog press 1
key push press
expect-title suggest -1
key jog press 2
expect-title suggest 1
key menu press
key push press
S
grep -q '"screens": "[^"]* 12 -101 1 ' "$DATA/surround.json" || fail "Minimize in Suggestions: $(cat -v "$DATA/surround.json")"
run j <<'S'
parked 1
wait 300
shot 92_back_in_suggestions
key left press
expect-title suggest -1
key push press
wait 300
shot 93_mix_plays
key back press
key back press
key back press
key back press
key jog press 9
key push press
wait 100
shot 94_settings
key jog press 2
key push press
wait 100
shot 95_settings_autoplay_off
key back press
key back press
S
grep -q '"autoplay": 0' "$DATA/surround.json" || fail "Settings: Autoplay"
:
) >"$T/part-like.txt" 2>&1 & PARTS+=($!:like); pace
(
part none
echo "== no music"
L="$T/none"; run c <<'S'
parked 1
wait 200
shot 23_no_music
key back press
S
:
) >"$T/part-none.txt" 2>&1 & PARTS+=($!:none); pace
BAD=""
for i in "${PARTS[@]}"; do wait "${i%:*}" || BAD="$BAD ${i#*:}"; cat "$T/part-${i#*:}.txt"; done
[ -z "$BAD" ] || fail "parts:$BAD"
echo "== player: the result"
wait $PLAYER || { cat "$D/build/player.log"; fail "tests/test_surroundd.py"; }
wait $BOTH || { cat "$D/build/both.log"; fail "tests/test_both.py"; }
echo "== target build"
"$D/build.sh" target
echo "test.sh: all passed"
