#!/usr/bin/env bash
# build.sh — build the app (libg80app, spec 20 of g80-platform).
#   ./build.sh          target: build/<id>/{app.json,bin/<id>,data/icon.png}  (i686 for the car; xlink + symcheck)
#   ./build.sh host     host:   build/host/<id>/<id>  (ASan/UBSan; runs headless for test.sh)
#   ./build.sh all      both
set -euo pipefail
D="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
G80_PLATFORM="${G80_PLATFORM:-$D/../g80-platform}"
G80_SAFETY="${G80_SAFETY:-$D/../g80-safety}"
# shellcheck source=../g80-platform/tools/toolchain.sh
source "$G80_PLATFORM/tools/toolchain.sh"
SDK="$G80_PLATFORM/sdk/c"
APP="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["id"])' "$D/app.json")"
SRCS=(surround sr_lib sr_link sr_flow sr_put bs_jpeg)
what="${1:-target}"

build_target() {
    local out="$D/build/$APP" objs=() s
    [ -f "$G80_PLATFORM/build/sdk/libg80app.a" ] || "$G80_PLATFORM/build.sh"
    [ -f "$G80_SAFETY/build/target/libg80safety.a" ] || "$G80_SAFETY/build.sh" target
    mkdir -p "$out/obj" "$out/bin" "$out/data"
    for s in "${SRCS[@]}"; do
        xcc -c "$D/$s.c" -I"$D" $("$SDK/flags.sh" target-cflags) $("$G80_SAFETY/flags.sh" target-cflags) -o "$out/obj/$s.o"
        objs+=("$out/obj/$s.o")
    done
    # shellcheck disable=SC2046
    xlink "$out/bin/$APP.tmp" "${objs[@]}" "$("$G80_SAFETY/flags.sh" target-lib)" "$("$SDK/flags.sh" target-lib)" -- $("$SDK/flags.sh" target-xlibs) Xext
    mv -f "$out/bin/$APP.tmp" "$out/bin/$APP"
    rm -rf "$out/obj"
    cp "$D/app.json" "$out/app.json"
    cp "$D"/data/{icon.png,check.ac3,check.dts,silence.ac3,silence.dts} "$out/data/"
    python3 "$G80_PLATFORM/sdk/python/g80guide/py26_lint.py" "$D/surroundd.py" "$D/sr_keep.py" "$D/sr_car.py" "$D"/vendor/*.py | tail -1 | grep -q PASS || { echo "py26_lint failed" >&2; exit 1; }
    mkdir -p "$out/lib/vendor"
    cp "$D/surroundd.py" "$D/sr_keep.py" "$D/sr_car.py" "$out/lib/"; cp "$D"/vendor/*.py "$out/lib/vendor/"
    cp "$D/surround_service.sh" "$out/bin/surround-service"; chmod 755 "$out/bin/surround-service"
    echo "NEEDED: $(elf_needed "$out/bin/$APP" | tr '\n' ' ')"
    echo "target: $out/bin/$APP ($(wc -c < "$out/bin/$APP") bytes)"
}

build_host() {
    local out="$D/build/host/$APP" srcs=() s
    [ -f "$G80_PLATFORM/build/host/sdk/libg80app.a" ] || "$G80_PLATFORM/build.sh"
    [ -f "$G80_SAFETY/build/host/libg80safety.a" ] || "$G80_SAFETY/build.sh" host
    mkdir -p "$out"
    for s in "${SRCS[@]}"; do srcs+=("$D/$s.c"); done
    # shellcheck disable=SC2046
    hcc -I"$D" -o "$out/$APP" "${srcs[@]}" "$("$G80_SAFETY/flags.sh" host-lib)" \
        $("$G80_SAFETY/flags.sh" host-cflags) $("$SDK/flags.sh" host-cflags) $("$SDK/flags.sh" host-libs)
    echo "host: $out/$APP"
}

build_tests() {   # small programs for test.sh
    # shellcheck disable=SC2046
    hcc -I"$D" -o "$D/build/host/$APP/t_search" "$D/tests/t_search.c" "$D/sr_lib.c" $("$SDK/flags.sh" host-cflags) $("$SDK/flags.sh" host-libs)
}

build_flowgen() {   # tools/flowgen.c for the converter: on any computer, optimised
    mkdir -p "$D/build/host/$APP"
    # shellcheck disable=SC2046
    local o="$D/build/host/$APP/flowgen.o"; rm -rf "$o"; mkdir "$o"
    (cd "$o" && cc -std=gnu11 -O2 -Wall -Wextra -I"$D" $("$SDK/flags.sh" host-cflags) -I"${BREW:-/opt/homebrew}/include" -c "$D/tools/flowgen.c" "$D/sr_flow.c" "$D/bs_jpeg.c")
    # the SDK's host library is built with the sanitizers; our own three files are not
    cc -fsanitize=address,undefined -o "$D/build/host/$APP/flowgen" "$o"/*.o $("$SDK/flags.sh" host-libs)
}

case "$what" in
    flowgen) build_flowgen ;;
    tests) build_tests ;;
    target) build_target ;;
    host) build_host ;;
    all) build_host; build_target ;;
    *) echo "usage: build.sh [target|host|all]" >&2; exit 2 ;;
esac
