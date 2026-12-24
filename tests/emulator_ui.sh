# Emulator only (emulator_e2e.sh), in the guest: the service and the screen; taps: passenger, Albums, the album, its first
# song, Start; then "The names, all around me", Done.
export G80_APP_DIR=/navi/g80apps/surround G80_SURROUND_DEV=plughw:0,0 G80_DATA_DIR=/tmp/srdata G80_LOG_DIR=/tmp/srdata DISPLAY=:0 XAUTHORITY=/home/meego/.Xauthority
rm -rf /tmp/srdata; mkdir -p /tmp/srdata; cd /tmp
sh $G80_APP_DIR/bin/surround-service </dev/null >/dev/null 2>/tmp/sr1.err &
$G80_APP_DIR/bin/surround </dev/null >/tmp/sr2.err 2>&1 &
u=$!
sleep 6
w=$(sed -n 's/.*X: window \(0x[0-9a-f]*\).*/\1/p' /tmp/srdata/app-surround.log)
python /tmp/xtap.py $w 640 548 200 405 400 210 800 210 640 627
sleep 11
python /tmp/xtap.py $w 640 383 640 627
sleep 5
python /tmp/xtap.py $w
kill -0 $u && echo "ui alive $(grep VmRSS /proc/$u/status)"
cat /tmp/sr1.err /tmp/sr2.err
# again, after the car's sound test said yes (Excursion 29's report on the unit): no sound check, the song plays
kill $u; sleep 2; rm -f /tmp/srdata/surround.json; R=/log_data/g80x30/x30_19990101_000000; mkdir -p $R; echo ac3_raw=each > $R/routes.txt
$G80_APP_DIR/bin/surround </dev/null >/tmp/sr3.err 2>&1 &
u=$!
sleep 6
w=$(sed -n 's/.*X: window \(0x[0-9a-f]*\).*/\1/p' /tmp/srdata/app-surround.log | tail -1)
python /tmp/xtap.py $w 640 548 200 405 400 210 800 210
sleep 3
python /tmp/xtap.py $w
grep 'proven by' /tmp/srdata/app-surround.log && grep -q '"ac3": 2' /tmp/srdata/surround.json && kill -0 $u && echo "ui proven"
rm -r $R
