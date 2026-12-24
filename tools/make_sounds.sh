#!/bin/bash
# data/: the sound check (each speaker says its name, quiet) and one frame of coded silence, as AC-3 and DTS, 48 kHz 5.1.
# The results are committed; run it again only to change them. Needs ffmpeg and Piper (pip install piper-tts).
#   VOICE=<folder>/en_US-ljspeech-high.onnx PIPER=<piper> tools/make_sounds.sh
# The voice: https://huggingface.co/rhasspy/piper-voices (MIT), en/en_US/ljspeech/high, trained from scratch on the LJ Speech
# recordings, which are in the public domain. Not the voice of an operating system: those may not be given to others.
set -euo pipefail
: "${VOICE:?the .onnx file of the voice}"; VOICE=$(cd "$(dirname "$VOICE")" && pwd)/$(basename "$VOICE"); PIPER=${PIPER:-piper}
cd "$(dirname "$0")/.."; t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
names=("Front left" "Front right" "Center" "Bass" "Rear left" "Rear right")
in=(); f=""; m=""
for i in 0 1 2 3 4 5; do
    if [ $i = 3 ]; then ffmpeg -v error -y -f lavfi -i "sine=60:d=0.9:r=48000,volume=6dB,afade=in:d=0.1,afade=out:st=0.75:d=0.15" "$t/$i.wav"
    else
        "$PIPER" -m "$VOICE" -f "$t/$i.raw.wav" -- "${names[$i]}."
        ffmpeg -v error -y -i "$t/$i.raw.wav" -ar 48000 -ac 1 -af "silenceremove=start_periods=1:start_threshold=-45dB,loudnorm=I=-26:TP=-9,aresample=48000" "$t/$i.wav"
    fi
    in+=(-i "$t/$i.wav"); f+="[$i:a]atrim=0:1.2,adelay=$((i * 1300)),apad=whole_dur=7.9[c$i];"; m+="[c$i]"
done
f+="${m}join=inputs=6:channel_layout=5.1(side):map=0.0-FL|1.0-FR|2.0-FC|3.0-LFE|4.0-SL|5.0-SR[o]"
ffmpeg -v error -y "${in[@]}" -filter_complex "$f" -map '[o]' -ar 48000 "$t/check.wav"
Q="anullsrc=cl=5.1(side):r=48000"
ffmpeg -v error -y -i "$t/check.wav" -c:a ac3 -b:a 448k data/check.ac3
ffmpeg -v error -y -i "$t/check.wav" -c:a dca -strict -2 -b:a 1509750 -f dts data/check.dts
ffmpeg -v error -y -f lavfi -i "$Q" -t 0.32 -c:a ac3 -b:a 448k "$t/s.ac3"
ffmpeg -v error -y -f lavfi -i "$Q" -t 0.32 -c:a dca -strict -2 -b:a 1509750 -f dts "$t/s.dts"
# a frame from the middle: no encoder start-up in it
python3 -c "
import sys
for e, n in (('ac3', 1792), ('dts', 2013)):
    d = open('$t/s.' + e, 'rb').read(); n = n if e == 'ac3' else ((d[5] & 3) << 12 | d[6] << 4 | d[7] >> 4) + 1
    open('data/silence.' + e, 'wb').write(d[5 * n:6 * n])"
ls -l data
