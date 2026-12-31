# -*- coding: utf-8 -*-
"""surroundd: the music player behind the Surround app. Runs as the app's service (g80svc/1), so the music goes on while
another app (CarPlay) is in front.

    UI (surround.c) --Unix socket, tab-separated lines--> surroundd --IEC 61937 bursts--> aplay --S/PDIF--> amplifier
                                                             |--> cp_snd.py (as meego) --> MICOM: source 0x61, cluster text
                                                             |--> can0 0x114: the cluster's Jukebox state, the song's time

Three routes, chosen per format by the sound check in the UI:
    flag    the encoded frames as they are, S/PDIF channel status "not audio" (ALSA's iec958 device). A receiver that
            honours the flag stays silent when it cannot decode, instead of playing the data as noise
    raw     the same without the flag (hw:0,1)
    stereo  decoded and mixed down by the car's own GStreamer, ordinary PCM: always audible, two channels

A format without a proven route is never played: "check-needed". While we are paused, or while the car speaks, coded
silence is sent, so that the amplifier's decoder stays locked and nothing clicks.

Source handling is CarPlay's (cp_music.SourceLog, cp_snd.Gate, vendored): the source is taken only when the car's own is
known, never from a disc, given back at the end and after a crash; a source the driver chooses wins.

After the car was switched off with our music on, it goes on by itself at the next start, where it was (sr_keep.py; "resume"
in the app's surround.json, on by default): the service waits until the car is on and has set its own source.

Suggested songs: the UI sends some with every album ("auto"), the ones most like it (sr_suggest.c). They stand behind the album's in the
same list: entries 0 ... base-1 are the album's, base ... own-1 the suggested ones. With "autoplay" on the music goes on into them when the album
is over; repeat "all" stays in the album. A mix is a list of suggested songs only: base = 0, and it plays whatever "autoplay" says. Nobody needs the UI
for all that: it may be closed or stopped. What was listened to, and which suggestions were passed over, is noted for the next ones (sr_keep.Taste).

The driver's queue: songs that play next, after the current one and before the rest of the album. They are entries of the same
list, behind the album's own (index >= own), and stand in the play order right after the current song. So next, previous,
going on after a start all work as for any song. A new album does not empty the queue; a song that was played leaves it.

Commands (UI -> here)               add PATH TITLE ARTIST ALBUM | auto PATH TITLE ARTIST ALBUM (a suggested song) | clear [GEN [NAME]] | play I [SECS] | toggle | pause | resume | next |
    prev | seek SECS | stop | shuffle 0|1 | repeat 0|1|2 | routes ac3=R dts=R | check FMT ROUTE | list | autoresume 0|1 | car ready|sound (sr_car.py: the car's Sound screen)
    keep GEN NAME | auto ... | filled (a new list around the song that is on, which plays on: a mix like it) | autoplay 0|1 | never PATH 0|1 (its album)
    store DIR NAME ADDED GENRE YEAR GENRES VIBES (the album folder DIR into the car's Jukebox: sr_store.py) | unstore NAME (out of it) | nostore NAME (not after all)
    queue PATH TITLE ARTIST ALBUM (at its end) | qmove I STEPS (-1: one place earlier) | qdrop I | qplay I (now) | qclear
Lines (here -> UI)                  st STATE I POS DUR SHUFFLE REPEAT ROUTE NOTE QVER N SEEK HELD NEXT GEN | q QVER N GEN OWN BASE NAME | qi I PATH TITLE ARTIST ALBUM
    qn GEN I PATH (an entry the driver queued) | up GEN I I ... (the queue, in its order; sent when it changes)
    h HEARD PASSED LAST NEVER FOLDER | hs SEQ CRC ... (sr_keep.Taste: all of it after "list", then what changed)
    jb store|drop|- NAME PERCENT FREE_MB | jw NAME ... (waiting for the Jukebox) | js NAME ... (the albums in it) | je store|drop NAME CODE (over: 0 or g80_jukebox.h)
I is a place in the list and stays the same until the next "clear"; GEN says which list a line is about.
STATE: stop, wait, play, pause, check.  Head unit Python 2.6; Python 3 for the tests.
"""
import array
import errno
import json
import os
import random
import re
import select
import signal
import socket
import struct
import subprocess
import sys
import threading
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
for _p in (os.path.join(_HERE, 'vendor'), _HERE):
    if _p not in sys.path:
        sys.path.append(_p)
import cp_clock  # noqa: E402,F401  (before our other modules: time.time() never jumps)
import cp_can  # noqa: E402
import cp_music  # noqa: E402
import cp_snd  # noqa: E402
import sr_car  # noqa: E402
import sr_keep  # noqa: E402
import sr_store  # noqa: E402

SOCK = os.environ.get('G80_SURROUND_SOCK') or '/tmp/g80surround.sock'
BYTES_PER_S = 192000                     # what S/PDIF carries: 48 kHz, two 16-bit words
AES = 'iec958:CARD=0,AES0=0x%x,AES1=0x82,AES2=0x0,AES3=0x2'
APLAY = 'exec aplay -q -D %s -t raw -f S16_LE -r 48000 -c 2 --buffer-time=300000 --period-time=20000'
# the parser and decoder names are the car's own GStreamer 0.10 elements
DECODE = ('gst-launch-0.10 -q fdsrc fd=0 ! %s ! audioconvert ! '
          'audio/x-raw-int,rate=48000,channels=2,width=16,depth=16,signed=true,endianness=1234 ! fdsink fd=3 '
          '3>&1 1>/dev/null 2>/dev/null | ')
DECODER = {'ac3': 'ac3parse ! ffdec_ac3', 'dts': 'dcaparse ! ffdec_dca'}
ROUTES = ('flag', 'raw', 'stereo')


def text(b):
    """A line of the UI. File names in it are the unit's bytes, not always UTF-8 ("Caf\xe9"): they must come through as they are."""
    return b if str is bytes else b.decode('utf-8', 'surrogateescape')


def data(s):
    return s if isinstance(s, bytes) else s.encode('utf-8', 'surrogateescape')
LATENCY = 0.35                           # aplay's buffer and the pipe: what is written but not heard yet
AC3_KBPS = (32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 448, 512, 576, 640)


# ------------------------------------------------------------------ frames and bursts
class BadFile(Exception):
    pass


def ac3_size(h):
    """The length of the 48 kHz AC-3 frame that starts with these bytes; BadFile when it is none."""
    b = bytearray(h[:6])
    if len(b) < 6 or b[0] != 0x0B or b[1] != 0x77:
        raise BadFile('no AC-3 frame')
    if b[4] >> 6:
        raise BadFile('not 48 kHz')
    code = b[4] & 0x3F
    if code >= 38 or b[5] >> 3 > 10:
        raise BadFile('not plain AC-3')
    return AC3_KBPS[code >> 1] * 4       # kbit/s * 1536 / 48000 / 8


def dts_size(h):
    b = bytearray(h[:10])
    if len(b) < 10 or bytes(b[:4]) != b'\x7f\xfe\x80\x01':
        raise BadFile('no DTS frame')
    samples = (((b[4] & 1) << 6 | b[5] >> 2) + 1) * 32
    size = ((b[5] & 3) << 12 | b[6] << 4 | b[7] >> 4) + 1
    if samples != 512 or (b[8] >> 2) & 15 != 13:
        raise BadFile('not 48 kHz DTS with 512 samples')
    if size > 2040:
        raise BadFile('the DTS frame does not fit')
    return size


SIZE = {'ac3': ac3_size, 'dts': dts_size}
SAMPLES = {'ac3': 1536, 'dts': 512}


def burst(kind, frame):
    """One IEC 61937 burst: preamble F872 4E1F Pc Pd, the frame as big-endian words, zeros. Little-endian S16 out."""
    pc = 0x0B if kind == 'dts' else 0x01 | (bytearray(frame[5:6])[0] & 7) << 8
    n = len(frame)
    a = array.array('H', frame + b'\0' * (n & 1))
    a.byteswap()                         # the file's bytes are big-endian words, whatever this machine is
    body = a.tostring() if hasattr(a, 'tostring') else a.tobytes()
    return struct.pack('<4H', 0xF872, 0x4E1F, pc, n * 8) + body + b'\0' * (SAMPLES[kind] * 4 - 8 - len(body))


class Track(object):
    """A file of equal frames: a constant bit rate, so a time is an offset."""

    def __init__(self, path):
        self.f = open(path, 'rb')
        try:
            h = self.f.read(16)
            self.kind = 'dts' if h[:1] == b'\x7f' else 'ac3'
            self.size = SIZE[self.kind](h)
            self.f.seek(0, 2)
            self.count = self.f.tell() // self.size
            self.step = SAMPLES[self.kind] / 48000.0
        except Exception:
            self.f.close()
            raise
        self.at = 0
        self.buf, self.first = b'', 0
        self.seek(0.0)

    secs = property(lambda self: self.count * self.step)
    pos = property(lambda self: self.at * self.step)

    def seek(self, secs):
        self.at = min(max(0, int(secs / self.step)), self.count)

    def frame(self):
        """The next frame, or None at the end."""
        if self.at >= self.count:
            return None
        o = (self.at - self.first) * self.size
        if o < 0 or o + self.size > len(self.buf):
            self.f.seek(self.at * self.size)
            self.buf, self.first, o = self.f.read(self.size * 32), self.at, 0
        fr = self.buf[o:o + self.size]
        if len(fr) < self.size or SIZE[self.kind](fr[:16]) != self.size:
            raise BadFile('damaged at %.1f s' % self.pos)
        self.at += 1
        return fr

    def close(self):
        self.f.close()


# ------------------------------------------------------------------ the sound output
def out_command(kind, route):
    dev = os.environ.get('G80_SURROUND_DEV')                     # the emulator has no S/PDIF: plughw:0,0
    if route == 'stereo':
        return DECODE % DECODER[kind] + APLAY % (dev or 'hw:0,1')
    return APLAY % (dev or ("'%s'" % (AES % 6) if route == 'flag' else 'hw:0,1'))


class Output(object):
    """aplay (after the decoder, for stereo) in its own process group, fed by a thread from pull() -> bytes."""

    def __init__(self, kind, route, pull, ended, command=out_command):
        self.kind, self.route, self.pull, self.ended = kind, route, pull, ended
        self.stopped = False
        # aplay's stderr: the car's ALSA library writes 24 KB of debug text a second there
        self.null = open(os.devnull, 'r+b')
        self.p = subprocess.Popen(['/bin/sh', '-c', command(kind, route)], stdin=subprocess.PIPE, stdout=self.null,
                                  stderr=self.null, close_fds=True)
        import fcntl
        fd = self.p.stdin.fileno()
        fcntl.fcntl(fd, fcntl.F_SETFD, fcntl.fcntl(fd, fcntl.F_GETFD) | fcntl.FD_CLOEXEC)
        try:
            fcntl.fcntl(fd, 1031, 16384)                         # F_SETPIPE_SZ: pause and skip are heard at once
        except (IOError, OSError):
            pass
        self.t = threading.Thread(target=self._run)
        self.t.daemon = True
        self.t.start()

    def _run(self):
        why = ''
        try:
            fd = self.p.stdin.fileno()
            while not self.stopped:
                d = self.pull(self)
                if d is None:
                    break
                while d and not self.stopped:
                    if not select.select([], [fd], [], 0.5)[1]:
                        continue
                    d = d[os.write(fd, d[:4096]):]
        except Exception:
            why = str(sys.exc_info()[1])
        if not self.stopped:
            self.ended(self, why)

    def stop(self):
        """Silent when this returns."""
        self.stopped = True
        if threading.currentThread() is not self.t:
            self.t.join(1.5)
        try:
            self.p.stdin.close()
        except (IOError, OSError):
            pass
        end = time.time() + 0.6
        while self.p.poll() is None and time.time() < end:
            time.sleep(0.02)
        if self.p.poll() is None:
            try:
                self.p.kill()
            except OSError:
                pass
            self.p.wait()
        self.null.close()


# ------------------------------------------------------------------ the car's log: its source, and its power
class CarLog(cp_music.SourceLog):
    """cp_music.SourceLog, and ('power', 1 | 0, 0): the car is switched on or off. Its stand-by app writes both events with
    two spaces after "::"; the "EVT_ACC_CHANGED =>" lines before them name the wrong one (car logs of 2026-12-11 and 16).
    ('back', 0, 0): BACK left an app of the car; ('left', 0, 0): its Settings leave the screen.
    ('same', n, 0): the car was asked for the source it thinks is on already, and then sends nothing to MICOM (n: its number)."""
    SAME = re.compile(br'MainAudioPathChange --> ucAvModeState\[(\w+)\], m_ucCurrentMicomAVMode\[(\w+)\]')
    POWER = b'NotifyFromUIStateManagerCommon ::  EVT_POWER_STATE_NORMAL_O'
    BACK, LEFT = b':: OnHandleBackKey [', b'EVT_REQUEST_BG START'

    def _parse(self, data):
        out = []
        for line in data.split(b'\n'):
            i = line.find(self.POWER)
            if i >= 0:
                out.append(('power', int(line[i + len(self.POWER):i + len(self.POWER) + 1] == b'N'), 0))
            elif self.BACK in line:
                out.append(('back', 0, 0))
            elif self.LEFT in line and b'AppSettings' in line:
                out.append(('left', 0, 0))
            elif b'MainAudioPathChange -->' in line:
                m = self.SAME.search(line)
                if m and m.group(1) == m.group(2):
                    out.append(('same', m.group(1).decode('ascii', 'replace'), 0))
            elif b'MMus' in line or b'OnHandleVehicleVRCommand C[' in line:
                out += cp_music.SourceLog._parse(self, line)
        return out


# ------------------------------------------------------------------ the player
class Engine(object):
    CLAIM_S = 0.3                        # after the source was switched, before the first sound
    CLAIM_MAX_S = 5.0
    REASSERT_S = 0.5
    MICOM_BACK = (0x00, 0x70)            # after these mixed channels MICOM brings the source back itself, after the others nobody does
    MIX_CLOSED_S = 1.5
    CHOSE_S = 10.0                       # asked by voice: the source that comes within this is the driver's
    MIX_MAX_S = 90.0                     # a lost "closed" line must not keep the music quiet for ever
    FIGHTS = 6                           # the source is taken back at most so often a minute, then the car wins
    PAUSE_MAX_S = 300.0                  # then the car's own source comes back; the place in the song is kept
    LEAD_S = 0.4                         # coded silence first: the decoder locks before the first note
    GAP_S = 0.25                         # digital silence between two different formats
    # going on by itself after the start of the car
    ASK_S, ASK_OFF_S = 1.5, 5.0          # between two questions to the car
    SETTLED_S = 3.0                      # its source has been the same for so long
    NONE_S = 20.0                        # the car names no source for so long: it has none to play, and we go on
    AUTO_MAX_S = 180.0                   # no answer for so long (with the car on): given up
    BOOT_S = 20.0                        # so long afterwards the car setting its own source again is its start, not the driver
    WAKE_S = 5.0                         # the car is on again: whatever source it sets within this is its own doing
    OTHER_S = 8.0                        # another source, and the car is off within this: that was its way out, not the driver
    PAIR_S = 3.0
    SOUND_S = 900.0                      # the car's Sound screen may be open for so long
    # sharing the sound with other apps: the launcher decides (g80-platform specs/30 section 11)
    SHARE_S = 5.5                        # no answer for so long: play as if nobody else were there
    SHARE_AGAIN_S = 1.0                  # somebody speaks: ask again
    HELD_S = 0.4                         # "hold": what was written before the silence has been heard after this
    GIVE_S = 1.0                         # for cp_snd's word that the car's source is back
    SEEN_S = 3.0                         # for our own source to show up in the car's log
    OFF_S = 5.0                          # the car is off: silence at once, the device is let go after this
    QUEUE_MAX = 100
    AUTO_MAX = 100                       # suggested songs in a list
    FILL_S = 2.0                         # so long the end of a song waits for the rest of a list that is being filled
    HEARD_S = 90.0                       # listened to: so long, or half of the song
    PASSED_S = (2.0, 45.0)               # "next" within this: a suggestion that did not please. Earlier it was not even heard
    SEEK_END_S = 3.0                     # nobody winds nearer to the end of a song: that would be the next one (surround.c: SK_END)

    def __init__(self, snd, source, data, output=Output, clock=time.time, log=None, can=None):
        self.snd, self.source, self.output, self.clock = snd, source, output, clock
        self.log_out = log or (lambda s: None)
        self.lock = threading.RLock()
        self.quiet = {}
        self.data = data
        for k in ('ac3', 'dts'):
            f = open(os.path.join(data, 'silence.' + k), 'rb')
            q = f.read()
            f.close()
            self.quiet[k] = (burst(k, q), q)
        self.queue, self.order, self.qver = [], [], 0
        self.own, self.gen = 0, 0        # so many entries are the list's; which list this is
        self.alb, self.name = 0, ''      # so many of them are the album's, the others are suggested; the name of a mix
        self.autoplay = True
        self.where = lambda path: path   # by main(): the song's file, when it is not where the list says
        self.taste = sr_keep.Taste()     # main() gives the one of the card
        self.on, self.on_s, self.counted = None, 0.0, False      # the entry that was opened last, how much of it was heard, is it noted
        self.fill_at = -1e9
        self.carry, self.filling = [], False         # between "clear" and "play": the driver's queue; the list is not whole yet
        self.snap_ver, self.snap_bytes = None, b''
        self.at = -1                     # place in order
        self.shuffle, self.repeat = 0, 0
        self.routes = {'ac3': None, 'dts': None}
        self.state = 'stop'              # stop, wait (for the source), play, pause
        self.track = None
        self.route = None
        self.note = ''
        self.out = None
        self.dead = []                   # outputs that ended by themselves, for tick()
        self.lead = 0.0
        self.resume_at = 0.0             # place in the song when no track is open
        self.seeked = 0                  # the UI's number of the last seek that was dealt with
        self.checking = None             # (fmt, route) of a running sound check
        self.held = False                # silence instead of music: the car speaks
        self.base = None
        self.watching = False
        self.claimed = False
        self.ours = False                # the source is (being) switched to us
        self.main_at = self.claim_at = self.asked_at = self.paused_at = None
        self.mix_open, self.mix_closed_at = {}, None
        self.chose_at = self.fought_at = None        # the driver asked by voice; the car's source was taken for a cancelled command
        self.interrupted = False
        self.reassert_at = None
        self.sames, self.last_event = 0, (None, 0.0)
        self.fights = []
        self.cluster = cp_music.Cluster(lambda s: self.snd.put(s), can, self.log)
        self.line = None                 # the song, for the cluster
        self.fails = []
        self.autoresume = True
        self.car = None                  # sr_car.py, by main(); None: the car is taken to be on
        self.auto = None                 # when the wait for the car began: the music is to go on by itself
        self.auto_ask = self.auto_heard = None
        self.auto_src = None             # (source, since when)
        self.auto_log = None             # what the car's log named last, also 0x00: nothing
        self.power = None                # 'on', 'off' as sr_car.py said it; None: not known
        self.boot_until = self.wake_until = -1e9
        self.off_at = None               # the car was switched off while we play
        self.sound_until, self.left = -1e9, {}
        self.come_back = None            # by main(): asks the launcher to show the app
        self.other_at = -1e9             # another source took over
        self.ask = None                  # by main(): a line to the launcher, if it shares out the sound
        self.grant = None                # None, 'asked', 'yes', 'stopping' (another app is to have it)
        self.by = self.ask_by = 'driver'  # or 'auto': going on by itself
        self.share_at = self.give_at = self.go_at = -1e9
        self.share_held = self.said_held = self.given = False
        self.why = 'end'
        self.seen_ours = True            # our own source has been in the car's log since it was taken
        self.as_was = False              # what is on the card stays as it is until the driver plays something

    def log(self, s):
        self.log_out(s)

    # -- commands
    def command(self, line):
        """One line of the UI -> lines to answer."""
        p = line.split('\t')
        c, a = p[0], p[1:]
        self.lock.acquire()
        try:
            if c in ('clear', 'play', 'toggle', 'pause', 'resume', 'stop', 'next', 'prev', 'check', 'qplay'):
                self.as_was, self.by = False, 'driver'
                if self.auto is not None:
                    self._auto_end('the driver was faster')
            if c == 'list':
                return ['q\t%d\t%d\t%d\t%d\t%d\t%s' % (self.qver, len(self.queue), self.gen, self.own, self.alb, self.name)] + \
                    ['qi\t%d\t%s' % (i, '\t'.join(q)) for i, q in enumerate(self.queue)]
            if c == 'add' and len(a) == 4 and self.alb == len(self.queue):
                self._add(a)
                self.alb += 1
            elif c == 'auto' and len(a) == 4 and self.own == len(self.queue):
                if self.own - self.alb < self.AUTO_MAX:
                    self._add(a)
            elif c == 'clear':
                gen = int(a[0]) if a else self.gen + 1
                self._close()
                self._new_list([], gen, a[1] if len(a) > 1 else '')
            elif c == 'keep' and a:
                i = self.order[self.at] if self.checking is None and 0 <= self.at < len(self.order) else -1
                self._new_list(i >= 0 and [self.queue[i]] or [], int(a[0]), a[1] if len(a) > 1 else '')
                if i >= 0 and self.on is not None:               # still the same song, half heard perhaps
                    self.on = (self.gen, 0)
            elif c == 'filled':
                self.filling, songs, self.carry = False, self.carry, []
                self._enqueue(songs)
            elif c == 'never' and len(a) == 2:
                self.taste.never(a[0], a[1] == '1')
            elif c == 'queue' and len(a) == 4:
                self._enqueue([a])
            elif c in ('qmove', 'qdrop', 'qplay') and a:
                self._queued(c, int(a[0]), int(a[1]) if c == 'qmove' else 0)
            elif c == 'qclear':
                self._set_upcoming([])
            elif c == 'play' and a:
                self._cue(int(a[0]), float(a[1]) if len(a) > 1 else 0.0)
            elif c == 'toggle':
                self._pause() if self.state in ('play', 'wait') else self._resume()
            elif c == 'pause':
                self._pause()
            elif c == 'resume':
                self._resume()
            elif c == 'next':
                self._step(1)
            elif c == 'prev':
                if self.track is not None and self.track.pos > 4.0:
                    self.track.seek(0)
                else:
                    self._step(-1)
            elif c == 'seek' and a:                              # seconds, the entry it is meant for, the UI's number for it
                if len(a) > 2:
                    self.seeked = int(a[2])
                self._seek(float(a[0]), int(a[1]) if len(a) > 1 else None)
            elif c == 'stop':
                self._stop()
            elif c == 'shuffle' and a:
                self._shuffle(a[0] == '1')
            elif c == 'repeat' and a:
                self.repeat = int(a[0]) % 3
            elif c == 'routes':
                for kv in a:
                    k, _s, v = kv.partition('=')
                    if k in self.routes:
                        self.routes[k] = v if v in ROUTES else None
            elif c == 'autoplay' and a:
                self.autoplay = a[0] == '1'
            elif c == 'autoresume' and a:
                self.autoresume = a[0] == '1'
            elif c == 'car' and a and self.car is not None:      # "ready" when the menu opens: starting it takes a second
                if (self.car.alive() or self.car.start()) and a[0] == 'sound':
                    self.car.put('sound')
                    self.sound_until, self.left = self.clock() + self.SOUND_S, {}
            elif c == 'check' and len(a) == 2 and a[0] in self.routes and a[1] in ROUTES:
                self._check(a[0], a[1])
            else:
                self.log('unknown command %r' % line[:60])
        except (ValueError, IndexError):
            self.log('bad command %r' % line[:60])
        finally:
            self.lock.release()
        return []

    def reading(self):
        """Is music being read from the card? Somebody who copies from it takes his time then."""
        return self.state in ('play', 'wait')

    def status(self):
        self.lock.acquire()
        try:
            t, st = self.track, self.state
            if self.checking is not None and st in ('play', 'wait'):
                st = 'check' if st == 'play' else 'wait'
            i = self.order[self.at] if 0 <= self.at < len(self.order) else -1
            pos = max(0.0, t.pos - (LATENCY if st in ('play', 'check') else 0)) if t else self.resume_at
            return 'st\t%s\t%d\t%.1f\t%.1f\t%d\t%d\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d' % (
                st, i, pos, t.secs if t else 0.0, self.shuffle, self.repeat, self.route or '-', self.note or '-',
                self.qver, len(self.queue), self.seeked, int(self.held), self._next(), self.gen)
        finally:
            self.lock.release()

    # -- kept on the card
    def snapshot(self):
        """For sr_keep.Card.job: the list, the place, the state ('play' also while the car speaks). None: leave what is on the
        card, for example while the car is off, when what was before counts."""
        self.lock.acquire()
        try:
            if self.checking is not None or self.filling or (self.at < 0 and self.own) or \
                    (not self.order and self.snap_ver is None) or self.off_at is not None or \
                    self.auto is not None or self.as_was or self.clock() - self.other_at < self.OTHER_S:
                return None
            if self.snap_ver != (self.qver, self.order, self.routes, self.shuffle, self.repeat):
                self.snap_ver = (self.qver, list(self.order), dict(self.routes), self.shuffle, self.repeat)
                used = sorted(self.order)                        # without what was queued and removed
                new = dict([(i, k) for k, i in enumerate(used)])
                self.snap_bytes = sr_keep.queue_bytes([self.queue[i] for i in used], [new[i] for i in self.order], self.routes,
                                                      self.shuffle, self.repeat, len([i for i in used if i < self.own]),
                                                      len([i for i in used if i < self.alb]), self.name)
            pos = max(0.0, self.track.pos - LATENCY) if self.track is not None else self.resume_at
            st = 'play' if self.state in ('play', 'wait') else self.state
            return (self.snap_bytes, self.at, pos, st if self.autoresume else 'stop')
        finally:
            self.lock.release()

    def restore(self, k, go_on):
        """At the start: the list as it was. go_on: play when the car is ready."""
        self.queue, self.order, self.routes = k['queue'], k['order'], k['routes']
        self.shuffle, self.repeat = k['shuffle'], k['repeat']
        self.own, self.alb, self.name, self.filling = k['own'], k.get('base', k['own']), k.get('name', ''), False
        self.at, self.resume_at = k['at'], k['secs']
        self.qver += 1
        if self.at < 0:                                          # songs were queued, nothing was played
            return
        path = self.queue[self.order[self.at]][0]
        self.log('kept: song %d of %d at %.0f s, %s' % (self.at + 1, len(self.order), self.resume_at, k['state']))
        self.auto_ask = self.auto_src = self.power = None
        self.by = 'auto'
        if go_on and k['state'] == 'play':
            if os.path.exists(self.where(path)):
                self.auto = self.clock()
            else:
                self.log('it is not on the card any more')

    def _auto_end(self, why, as_was=False):
        self.auto, self.as_was = None, as_was                    # as_was: another try at the next start
        self.log('going on by itself: %s' % why)

    def _auto(self, now):
        """Has the car set its own source? Then play. A disc is left alone, and nothing plays while the car is off."""
        if self.auto_ask is None:
            self.auto_log = self.source.start()                  # from here on its log is read as it grows
            self.watching = True
        self._may(now)                                           # asked at once: a phone that starts by itself comes second
        for kind, a, b in self.source.poll():
            if kind in ('back', 'left'):
                self._car(kind, a, b, now)
            elif kind == 'main' and a == 0:
                self.auto_src, self.auto_log = None, (0, 0)
            elif kind == 'main' and a not in cp_music.TRANSIENT and a not in (cp_snd.OURS, 0xFF):
                if self.auto_src is None or self.auto_src[0] != a:
                    self.auto_src = (a, now)
            elif kind == 'mix':
                if b:
                    self.mix_open[a] = now
                else:
                    self.mix_open.pop(a, None)
        if self.auto_ask is None or now - self.auto_ask >= (self.ASK_OFF_S if self.power == 'off' else self.ASK_S):
            self.auto_ask = now
            if self.snd.alive() or self.snd.start():
                self.snd.put('query')
            if self.car is None:
                self.power = 'on'
            elif self.car.alive() or self.car.start():
                self.car.put('power')
        if self.power != 'on':
            if self.power == 'off':
                self.auto = now                                  # on the battery: as long as it takes
            elif now - self.auto > self.AUTO_MAX_S:
                self._auto_end('no word whether the car is on', True)
            return
        if self.auto_src is None and self.auto_log is not None and now - self.auto >= self.NONE_S:
            # the power went while we played: the unit goes back to the Jukebox, which is us, finds no music there and
            # sets source 0x00, nothing. That is then what it gets back (emulator, 2026-12-24)
            self.auto_src = (self.auto_log[0], now - self.SETTLED_S)
        if self.auto_src is None or self.mix_open or now - self.auto_src[1] < self.SETTLED_S:
            if now - self.auto > self.AUTO_MAX_S:
                self._auto_end('the car did not say what it plays', True)
            return
        self.base = (self.auto_src[0], 0)
        if self.base[0] in cp_snd.DISC:
            self._auto_end('not from a disc')
            return
        self._auto_end('over source 0x%02x' % self.base[0])
        self.boot_until = now + self.BOOT_S
        self._start()

    def on_car(self, line):
        self.lock.acquire()
        try:
            p = line.split()
            if p[:1] == ['power'] and len(p) == 2:
                self.power = p[1] if p[1] in ('on', 'off') else None
            elif p[:1] in (['error'], ['refused']):
                self.log('car: %s' % line)
        finally:
            self.lock.release()

    def _switched(self, on, now):
        """The car goes off (the unit runs on for a while) or on again: the song waits, the source is ours again."""
        if not on and now - self.other_at < self.OTHER_S:
            self.other_at, self.as_was = -1e9, True
        elif not on and self.off_at is None and self.state in ('play', 'pause') and self.checking is None:
            self.log('the car is off')
            self.off_at = now
        elif on and self.off_at is not None:
            self.log('the car is on again')
            self.off_at, self.interrupted = None, False
            self.cluster.again(now)
            if self.paused_at is not None:
                self.paused_at = now
            self.snd.put('base 0x%02x %d' % self.base)
            self.boot_until, self.wake_until, self.reassert_at = now + self.BOOT_S, now + self.WAKE_S, now + 2.0

    # -- the list, and the suggested songs in it
    def _add(self, song):
        self.queue.append(song)
        self.order.append(len(self.queue) - 1)
        self.own += 1
        self.qver += 1

    def _new_list(self, songs, gen, name):
        """Songs that play on come first; the rest follows ("add", "auto"), then "play" or "filled". The driver's queue stays."""
        self.carry += [self.queue[i] for i in self._upcoming()]
        self.gen, self.name, self.filling, self.fill_at = gen, name, True, self.clock()
        self.queue, self.order, self.at = songs, list(range(len(songs))), len(songs) - 1
        self.own, self.alb = len(songs), 0
        self.qver += 1

    def _suggested(self, i):
        return self.alb <= i < self.own

    def _over(self, n):
        """Place n in the order: is it behind the end of the list?"""
        if n >= len(self.order):
            return True
        if not self.alb or not self._suggested(self.order[n]):
            return False
        if not self.autoplay or self.repeat != 1:
            return not self.autoplay
        last = [i for i in self.order[:max(0, n)] if i < self.own][-1:]              # "repeat all": the album again, unless it is left behind already
        return not (last and self._suggested(last[0]))

    def _next(self):
        """The entry that comes by itself after the current one, for the UI. -1: none."""
        if self.checking is not None or self.repeat == 2 or not self.order:
            return -1
        if not self._over(self.at + 1):
            return self.order[self.at + 1]
        return ([i for i in self.order if i < self.own] or [-1])[0] if self.repeat == 1 else -1

    def _listened(self):
        """Another frame of the song went out."""
        self.on_s += self.track.step
        if not self.counted and self.checking is None and self.on_s >= min(self.HEARD_S, self.track.secs / 2):
            self.counted, i = True, self.order[self.at]
            self.taste.heard(self.queue[i][0], not self._suggested(i))

    def _passed_over(self):
        """The driver goes on to the next song. Within an album that says nothing; of a suggested song it does."""
        i = self.order[self.at] if 0 <= self.at < len(self.order) else -1
        if self._suggested(i) and (self.alb or i) and self.on == (self.gen, i) and not self.counted and \
                self.PASSED_S[0] <= self.on_s < self.PASSED_S[1]:
            self.counted = True
            self.taste.passed(self.queue[i][0])

    # -- the queue
    def _upcoming(self):
        """The driver's queue: the queued songs right after the current one."""
        j = self.at + 1
        while j < len(self.order) and self.order[j] >= self.own:
            j += 1
        return self.order[self.at + 1:j]

    def _set_upcoming(self, up):
        n = len(self._upcoming())
        if up != self.order[self.at + 1:self.at + 1 + n]:
            self.order = self.order[:self.at + 1] + up + self.order[self.at + 1 + n:]
            self.qver += 1

    def _enqueue(self, songs):                                   # at most QUEUE_MAX wait; the UI says so
        up = self._upcoming()
        songs = songs[:max(0, self.QUEUE_MAX - len(up))]
        self.queue += songs
        self._set_upcoming(up + list(range(len(self.queue) - len(songs), len(self.queue))))

    def _queued(self, c, i, steps):
        """Move, remove, or play one song of the queue. i is no longer in it when it has just begun to play: nothing to do."""
        up = self._upcoming()
        if i not in up:
            return
        k = up.index(i)
        del up[k]
        if c != 'qdrop':
            up.insert(0 if c == 'qplay' else min(max(0, k + steps), len(up)), i)
        self._set_upcoming(up)
        if c == 'qplay':                                         # now; the ones before it stay in the queue
            self.checking = None
            self.at += 1
            self._close()
            self._start()

    def queue_news(self):
        """The lines for a UI that has not heard them yet: the queued songs, the current one if it was queued, the order."""
        self.lock.acquire()
        try:
            up = self._upcoming()
            cur = [i for i in (self.order[self.at:self.at + 1] if self.at >= 0 else []) if i >= self.own]
            return ['qn\t%d\t%d\t%s' % (self.gen, i, self.queue[i][0]) for i in cur + up] + \
                ['up\t%d\t%s' % (self.gen, ' '.join(['%d' % i for i in up]))]
        finally:
            self.lock.release()

    def _forget_played(self):
        """The list starts again: what the driver had queued and heard is not part of it."""
        cur = self.order[self.at:self.at + 1]
        self.order = [i for i in self.order if i < self.own] or cur
        if not self.shuffle:                                     # it may have been turned off behind the album
            self.order.sort()

    def _shuffle(self, on):
        """The album's songs. The suggested ones are mixed already: they stay as they are, behind it."""
        cur, up = self.order[self.at] if 0 <= self.at < len(self.order) else None, self._upcoming()
        self.shuffle = int(on)
        if [i for i in self.order[:self.at + 1] if self._suggested(i)]:
            return
        rest, head = list(range(self.alb)), []
        if cur is not None:
            # the song of the album that a queued one came after
            last = ([i for i in self.order[:self.at + 1] if i < self.alb] or [None])[-1]
            head = [i for i in (last, cur) if i is not None]
            if last == cur:
                del head[0]
        if on:
            rest = [i for i in rest if i not in head]
            random.shuffle(rest)
        elif head and head[0] < self.alb:
            head, rest = rest[:head[0]] + head, rest[head[0] + 1:]
        self.order, self.at = head + up + rest + list(range(self.alb, self.own)), len(head) - 1

    def _close(self):
        if self.track is not None:
            self.track.close()
            self.track = None
        self.resume_at = 0.0

    def _cue(self, i, secs=0.0):
        self.filling = False
        if not 0 <= i < len(self.queue):
            return
        self.checking = None
        up, songs, self.carry = self._upcoming(), self.carry, []
        self._set_upcoming([])
        if i not in self.order:
            up = [x for x in up if x != i]
            self.order.insert(self.at + 1, i)
        self.at = self.order.index(i)
        if self.shuffle:
            self._shuffle(True)                                  # it is the first of all, not somewhere in the middle
        self._set_upcoming(up)
        self._enqueue(songs)
        self._close()
        self.resume_at = secs
        self._start()

    def _open(self):
        """The current song's file, ready at resume_at. False: it cannot be played (note says why)."""
        if self.track is not None:
            return True
        if not 0 <= self.at < len(self.order):
            return False
        path = self.where(self.queue[self.order[self.at]][0])
        try:
            t = Track(path)
        except (BadFile, IOError, OSError):
            self.log('%s: %s' % (os.path.basename(path), sys.exc_info()[1]))
            self.note = 'file'
            return False
        r = self.routes[t.kind]
        if r is None:
            t.close()
            self.note = 'check-needed'
            return False
        # chosen while no file was open, by a length from album.json that may be wrong
        t.seek(self.resume_at if self.resume_at < t.secs else t.secs - self.SEEK_END_S)
        self.track, self.route = t, r
        if self.on != (self.gen, self.order[self.at]):           # else it goes on after a stop
            self.on, self.on_s, self.counted = (self.gen, self.order[self.at]), 0.0, False
        return True

    def _start(self):
        self.note = ''
        if not self._open():
            self._stop(keep_note=True)
            return
        self.lead = self.LEAD_S
        if self.interrupted:                                     # the driver wants us now
            self.interrupted, self.reassert_at = False, self.clock()
        self._new_song()
        if self.state in ('play', 'pause') and self.ours:
            self.state, self.paused_at = 'play', None
        else:
            self.state = 'wait'
            self.claim_at = self.main_at = None

    def _new_song(self):
        if self.checking is None and 0 <= self.at < len(self.order):
            _p, title, artist, _a = self.queue[self.order[self.at]]
            if not hasattr(title, 'isnumeric'):
                title, artist = title.decode('utf-8', 'replace'), artist.decode('utf-8', 'replace')
            self.line = cp_music.song_line(title, artist)

    def _step(self, d, by_itself=False):
        if self.checking is not None or not self.order:
            return False
        was = self.state
        n = self.at + d
        if d > 0 and not by_itself:
            self._passed_over()
        if d > 0 and self._over(n):
            if self.repeat != 1 and by_itself:
                return False
            if self.own:
                self._forget_played()
            n = 0
        if d < 0:                                                # back: the queue comes along, and a queued song is in it again
            up, left = self._upcoming(), self.order[self.at:self.at + 1]
            self._set_upcoming([])
            back = [i for i in left if i >= self.own and n >= 0]
            if n < 0:                                            # from the first song to the album's last; the first of a mix begins again
                n = ([k for k, i in enumerate(self.order) if i < self.alb] or [0 if self.own else len(self.order) - 1])[-1]
            self.at = n
            if back:
                self._set_upcoming(self._upcoming() + up)
            else:
                k = self.at + 1
                self.order[k:k] = up
        else:
            self.at = n
        self._close()
        self._start()
        if was in ('pause', 'stop') and self.state in ('play', 'wait') and not by_itself:
            if was == 'pause':
                self._pause()
            else:
                self._stop()
        return self.track is not None

    def _seek(self, secs, i=None):
        """Another place in the current song. A frame is sent whole or not at all, so the amplifier's decoder stays locked.
        Too late when the song has changed since: then nothing happens."""
        if not secs < 1e6:
            raise ValueError
        if self.checking is not None or not 0 <= self.at < len(self.order) or i not in (None, self.order[self.at]):
            return
        if self.track is not None:
            self.track.seek(min(secs, self.track.secs - self.SEEK_END_S))
        else:
            self.resume_at = max(0.0, secs)

    def _pause(self):
        if self.checking is not None:
            self._stop()
        elif self.state == 'play':
            self.state, self.paused_at = 'pause', self.clock()
        elif self.state == 'wait':
            self._stop()

    def _resume(self):
        if self.state in ('pause', 'stop') and self.checking is None:
            if self.at < 0 and self.order:
                self.at = 0
            self._start()

    def _stop(self, keep_note=False):
        """Silent, the car's own source back; the place in the song is kept."""
        if not keep_note:
            self.note = ''
        if self.checking is not None:
            self.checking = None
            self._close()
        elif self.track is not None:
            at = self.track.pos
            self._close()
            self.resume_at = at
        self.state, self.paused_at, self.reassert_at = 'stop', None, None

    def _check(self, fmt, route):
        self._stop()
        try:
            t = Track(os.path.join(self.data, 'check.' + fmt))
        except (BadFile, IOError, OSError):
            self.log('sound check: %s' % sys.exc_info()[1])
            self.note = 'file'
            return
        self.checking, self.track, self.route = (fmt, route), t, route
        self.lead = 1.0
        self.state, self.claim_at, self.main_at = 'wait', None, None
        self.log('sound check %s %s' % (fmt, route))

    # -- the sound, called by the output's thread
    def pull(self, out):
        self.lock.acquire()
        try:
            while out is self.out and self.track is not None:
                if self.track.kind != out.kind or self.route != out.route:
                    return None                                  # another format or route: tick() starts a new output
                raw = out.route == 'stereo'
                if self.state != 'play' or self.held or self.lead > 0:
                    if self.state == 'play' and not self.held:
                        self.lead -= self.track.step
                    return self.quiet[out.kind][1 if raw else 0]
                try:
                    fr = self.track.frame()
                except (BadFile, IOError, OSError):
                    self.log('skipped: %s' % sys.exc_info()[1])
                    fr = None
                if fr is not None:
                    self._listened()
                    return fr if raw else burst(out.kind, fr)
                if self.filling and self.clock() - self.fill_at < self.FILL_S:
                    return self.quiet[out.kind][1 if raw else 0]         # what comes next is on its way
                if self.checking is not None or not self._ended():
                    self._stop(keep_note=True)
            if out is self.out and self.state == 'play' and self.filling and self.clock() - self.fill_at < self.FILL_S:
                return self.quiet[out.kind][1 if out.route == 'stereo' else 0]           # between "clear" and "play" there is no song
            return None
        finally:
            self.lock.release()

    def _ended(self):
        """The song is over. True: the next one is open."""
        if self.repeat == 2:
            self.track.seek(0)
            return True
        for _i in range(len(self.order)):
            if self._step(1, True):
                self.lead = 0.0                                  # no gap inside an album
                return True
            if self._over(self.at + 1) and self.repeat != 1:
                break
            if self.note == 'check-needed':
                break
        else:
            return False
        if self.note == '' and self.order:                       # the end of the list: next time from its start
            self._forget_played()
            self.at = 0
            self._close()
        return False

    def ended(self, out, why):
        self.lock.acquire()
        try:
            self.dead.append((out, why))
        finally:
            self.lock.release()

    # -- the car
    def on_snd(self, line):
        self.lock.acquire()
        try:
            p = line.split()
            if p[:2] == ['ok', 'main'] and len(p) == 4 and int(p[2], 16) == cp_snd.OURS:
                self.main_at = self.clock()
            elif p[:2] == ['ok', 'main']:
                self.given = True                                # the car's own source is back
            elif p[:1] == ['last'] and len(p) == 2 and p[1] != 'none':
                s = int(p[1], 16)
                if s not in cp_music.TRANSIENT and s not in (0xFF, cp_snd.OURS):
                    if self.auto is not None:
                        if self.auto_src is None or self.auto_src[0] != s:
                            self.auto_src = (s, self.clock())
                    elif self.base is None:
                        self.base = (s, 0)
            elif p[:1] in (['error'], ['refused'], ['gone']):
                self.log('source: %s' % line)
        except ValueError:
            pass
        finally:
            self.lock.release()

    def _car(self, kind, a, b, now):
        """One line of the car's MICOM log (cp_music.Relay._car)."""
        if kind == 'power':
            self._switched(a, now)
            return
        if kind in ('back', 'left'):
            # from its Settings the car goes on BACK to its home screen or its radio, not to the app that opened them. Left
            # without BACK (HOME, a source button) is the driver's wish. Two programs write the two lines, in either order.
            if now < self.sound_until:
                self.left[kind] = now
                if abs(self.left.get('back', -1e9) - self.left.get('left', 1e9)) < self.PAIR_S:
                    self.sound_until, self.left = -1e9, {}
                    if self.come_back is not None:
                        self.come_back()
                elif kind == 'left':
                    self.sound_until = min(self.sound_until, now + self.PAIR_S)
            return
        if kind == 'chose':                                      # asked by voice: the car sends the same for "SiriusXM" over
            self.chose_at = now                                  # SiriusXM as for a cancelled command, but for this line
            self.log('the driver asked the car\'s voice command for a source (%d)' % a)
            if self.fought_at is not None and self.reassert_at is not None and now - self.fought_at < self.REASSERT_S + 0.5:
                self._to_the_car(self.base[0], self.base[1], now)        # its source came first: two programs write this log
            return
        if kind == 'mix':
            if self.ours:
                self.log('the car: channel 0x%02x %s' % (a, b and 'open' or 'closed'))
            if b:
                self.mix_open[a] = now
            else:
                self.mix_open.pop(a, None)
                self.mix_closed_at = now
                # the factory sends the source again 1 to 24 ms later; CarPlay up to 1.7.1 does not, and SiriusXM stayed silent
                if a not in self.MICOM_BACK and self.ours and not self.mix_open and not self.interrupted and self.off_at is None and \
                        not self.share_held and now - self.go_at > 1.0:      # else "go" does it
                    self.reassert_at = now + self.REASSERT_S
                    self.log('channel 0x%02x closed: the source is sent again' % a)
            self.last_event = ('channel 0x%02x %s' % (a, 'opened' if b else 'closed'), now)
            return
        if kind == 'same':                                       # only noted: does the driver's press end like this?
            if self.ours and self.sames < 50:
                self.sames += 1
                self.log('the car was asked for its source %s, which it thinks is on; before it: %s' % (
                    a, '%s, %.1f s ago' % (self.last_event[0], now - self.last_event[1]) if self.last_event[0] else 'nothing'))
            return
        if a == cp_snd.OURS:
            self.seen_ours = True
        if a in (cp_snd.OURS, 0xFF):
            return
        self.last_event = ('source 0x%02x' % a, now)
        if a in cp_music.TRANSIENT:
            if self.ours:
                self.log('the car: 0x%02x interrupts' % a)
            self.interrupted = self.ours
            return
        if not self.ours or self.off_at is not None:
            self.base, self.chose_at = (a, b), None
            return
        if not self.seen_ours and self.claim_at is not None and now - self.claim_at < self.SEEN_S and a not in cp_snd.DISC:
            # older than our own: the app before us gave it back. It is what we give back in our turn
            self.base = (a, b)
            self.snd.put('base 0x%02x %d' % self.base)
            return
        if now < self.wake_until and a not in cp_snd.DISC:
            self.base = (a, b)
        over = (self.interrupted or bool(self.mix_open) or
                (self.mix_closed_at is not None and now - self.mix_closed_at < self.MIX_CLOSED_S))
        chosen, self.chose_at = self.chose_at is not None and now - self.chose_at < self.CHOSE_S, None
        if self.base is not None and a == self.base[0] and (over or now < self.boot_until) and not chosen:
            self.fights = [t for t in self.fights if now - t < 60.0]
            if len(self.fights) < self.FIGHTS:
                self.fights.append(now)
                self.interrupted = False
                self.reassert_at = now + self.REASSERT_S
                self.fought_at = now
                self.log('the car sent its source 0x%02x after it spoke: ours again' % a)
                return
        self._to_the_car(a, b, now)

    def _to_the_car(self, a, b, now):
        """The driver wants a source of the car: it has it, and we stop."""
        self.fought_at = self.chose_at = None
        self.log('the driver chose source 0x%02x' % a)
        over_us = self.base is not None and self.base[0] == a    # its app thinks it was on all along: it draws nothing
        self.base = (a, b)
        self.ours = self.interrupted = False
        self.snd.put('away')
        self._text_off(replay=False)
        if over_us:
            self.snd.put('paint 0x%02x' % a)
        self._stop()
        self.note, self.other_at, self.why = 'other', now, 'car'

    def _text_off(self, replay=True):
        self.cluster.off(replay)

    def _show(self, now):
        """The cluster: also when nothing of ours is on, to know the car's own state."""
        if self.ours and self.off_at is None and self.state in ('play', 'pause'):
            self.cluster.show(None if self.checking is not None else self.line, now)
        secs = None
        if self.track is not None and self.checking is None:
            secs = int(max(0.0, self.track.pos - LATENCY))
        self.cluster.tick(now, 0, secs, quiet=self.held or self.state != 'play' or self.off_at is not None)

    def _end_output(self):
        out, self.out = self.out, None
        if out is None:
            return
        # its thread may wait for our lock in pull(): it must not be held while we wait for the thread
        self.lock.release()
        try:
            out.stop()
        finally:
            self.lock.acquire()

    def tick(self):
        """10 times a second, from one thread."""
        self.lock.acquire()
        try:
            now = self.clock()
            if self.auto is not None:
                self._auto(now)
            elif self.state != 'stop' or self.ours or now - self.other_at < self.OTHER_S or now < self.sound_until:
                if not self.watching:
                    self.base, self.asked_at = self.source.start(), None
                    self.mix_open.clear()
                    self.watching = True
                    self.log('the car\'s source: %s' % ('0x%02x' % self.base[0] if self.base else 'not in its log'))
                for kind, a, b in self.source.poll():
                    self._car(kind, a, b, now)
            else:
                self.watching = False
            for a in [a for a, t in self.mix_open.items() if now - t > self.MIX_MAX_S]:
                del self.mix_open[a]
            held = bool(self.mix_open) or self.interrupted or self.reassert_at is not None or self.off_at is not None or \
                self.share_held
            if held != self.held:
                self.held = held
                self.lead = self.LEAD_S
            if self.share_held and not self.said_held and now - self.share_at >= self.HELD_S:
                self.said_held = True
                self.ask('audio held')
            while self.dead:
                out, why = self.dead.pop(0)
                if out is self.out:
                    self._output_ended(why, now)
            self._show(now)
            if self.off_at is not None:
                if self.out is not None and now - self.off_at > self.OFF_S:
                    self._end_output()
                return
            if self.state == 'pause' and now - self.paused_at > self.PAUSE_MAX_S:
                self._stop()
            if self.state == 'stop':
                if self.auto is None:
                    self._release(now)
            elif self.state == 'wait':
                self._claim(now)
            else:
                if self.reassert_at is not None and now >= self.reassert_at:
                    self.reassert_at = None
                    self.snd.put('main 1')
                if self.out is None and self.track is not None:
                    self._begin()
        finally:
            self.lock.release()

    def _begin(self):
        try:
            self.out = self.output(self.track.kind, self.route, self.pull, self.ended)
            self.out_at = self.clock()
        except (IOError, OSError):
            self.log('player: %s' % sys.exc_info()[1])
            self.note, self.why = 'device', 'device'
            self._stop(keep_note=True)

    def _output_ended(self, why, now):
        out = self.out
        self._end_output()
        if self.state == 'stop' or self.track is None:
            return
        if self.track.kind != out.kind or self.route != out.route:
            self.lock.release()                                  # another format: a moment of digital silence
            try:
                time.sleep(self.GAP_S)
            finally:
                self.lock.acquire()
            self.lead = self.LEAD_S
            return
        self.fails = [t for t in self.fails if now - t < 30.0] + [now]
        self.log('the player ended (%s), %d in 30 s' % (why or 'no reason', len(self.fails)))
        if len(self.fails) >= 3:
            self.fails = []
            self.note, self.why = 'device', 'device'
            self._stop(keep_note=True)

    # -- other apps
    def _may(self, now):
        """True when the sound is ours to take. Asks the launcher; without one that shares it out: always."""
        if self.ask is None or self.grant == 'yes':
            return True
        if self.grant is None and now - self.share_at >= self.SHARE_AGAIN_S:
            self.grant, self.share_at, self.why, self.ask_by = 'asked', now, 'end', self.by
            self.ask('audio want music %s' % self.by)
        elif self.grant == 'asked' and now - self.share_at > self.SHARE_S:
            self.log('no answer from the launcher: the sound is taken')
            self.grant = 'yes'
        return self.grant == 'yes'

    def on_share(self, line):
        """A line of the launcher, without its "audio "."""
        self.lock.acquire()
        try:
            p, now = line.split(), self.clock()
            if p[:2] == ['yes', 'music']:
                if self.grant == 'asked':
                    self.grant = 'yes'
                elif self.grant is None:
                    self.ask('audio done music end')             # too late: not wanted any more
            elif p[:2] == ['no', 'music']:
                if self.grant != 'asked':
                    return
                self.grant = None
                if p[2:] == ['voice']:
                    self.share_at = now
                    return
                if self.ask_by != self.by:                       # asked by itself, then the driver pressed play
                    self.share_at = -1e9
                    return
                self.log('another app has the sound (%s)' % ' '.join(p[2:]))
                self.share_at = -1e9
                if self.auto is not None:
                    self._auto_end('another app was first', True)
                else:
                    self._stop()
                self.as_was = self.by == 'auto'
                self.note = 'app'
            elif self.grant is None:
                pass                                             # lines can cross
            elif p[:1] == ['key']:                               # SEEK, wheel or panel: ours while we have the sound
                if self.grant == 'yes' and p[2:] == ['1'] and p[1] in ('next', 'prev'):
                    self.command(p[1])
            elif p == ['hold']:
                self.share_held, self.said_held, self.share_at = True, False, now
            elif p == ['go']:
                if self.share_held:
                    self.share_held, self.reassert_at, self.go_at = False, now, now
            elif p[:2] == ['stop', 'music']:
                self.log('%s has the sound now' % ' '.join(p[2:]))
                if self.auto is not None:
                    self._auto_end('another app is played')
                self._stop()
                self.off_at = None
                self.note, self.grant, self.why = 'app', 'stopping', 'taken'
        finally:
            self.lock.release()

    def _release(self, now):
        """Silent and the car's source back; then the launcher is told."""
        if self.out is not None:
            self._end_output()
        if self.ours:
            self._text_off()
            self.given, self.give_at = False, now
            self.snd.put('main 0')
            self.ours = False
        if self.grant is not None and (self.given or now - self.give_at > self.GIVE_S):
            self.ask('audio done music %s' % self.why)
            self.grant, self.share_at, self.share_held, self.why = None, -1e9, False, 'end'

    def _claim(self, now):
        if self.grant == 'stopping':                             # the driver was quick: let go first, then ask again
            self._release(now)
            return
        if self.claim_at is None:
            if not self._may(now):
                return
            why = ''
            if self.base is None:
                if self.asked_at is None:
                    self.asked_at = now
                    if self.snd.alive() or self.snd.start():
                        self.snd.put('query')
                    return
                if now - self.asked_at < 2.5:
                    return
                why = 'no-source'
            elif self.base[0] in cp_snd.DISC:
                why = 'disc'
            elif not self.snd.alive() and not self.snd.start():
                why = 'no-source'
            if not why:
                self.snd.put('base 0x%02x %d' % self.base)
                self.main_at = None
                if self.snd.put('main 1'):
                    self.claim_at, self.ours, self.interrupted, self.seen_ours = now, True, False, False
                    return
                why = 'no-source'
            self.log('the source is not taken: %s' % why)
            self.note = why
            self._stop(keep_note=True)
            self.watching = False
        elif self.main_at is not None and now - self.main_at >= self.CLAIM_S:
            self.state = 'play'
            self.log('the sound is ours, the car had 0x%02x' % self.base[0])
        elif self.main_at is None and now - self.claim_at > self.CLAIM_MAX_S:
            self.log('no word that the source was switched')
            self.note = 'no-source'
            self._stop(keep_note=True)

    def close(self):
        """The end: silent first, then the source back (cp_snd does it at its stdin's end, also after a crash)."""
        self.lock.acquire()
        try:
            self._stop()
            self._end_output()
        finally:
            self.lock.release()
        self.snd.close(5.0)


# ------------------------------------------------------------------ the socket
class Client(object):
    def __init__(self, s):
        self.s, self.inp, self.outp = s, b'', b''
        self.asked, self.up = False, None                        # the queue: told after the list, and when it changed
        self.taste = -1                                          # what was listened to: this version was told
        self.jb, self.ends = {}, 0                               # the Jukebox: the lines, and the number of the last end, it was told


class Server(object):
    MAX_OUT = 2 * 1024 * 1024            # a UI that sleeps in the background (SIGSTOP) is dropped, and comes back

    def __init__(self, engine, path=SOCK, store=None):
        self.e, self.path, self.store = engine, path, store
        try:
            os.unlink(path)
        except OSError:
            pass
        self.l = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.l.bind(path)
        os.chmod(path, 0o600 if os.getuid() == 0 else 0o700)
        self.l.listen(4)
        self.l.setblocking(0)
        self.clients = []
        self.last, self.last_at = None, 0

    def step(self, extra, wait=0.1):
        """Serve for at most wait seconds. -> the readable descriptors among extra."""
        cs = self.clients
        r, w, _x = select.select([self.l] + extra + [c.s for c in cs], [c.s for c in cs if c.outp], [], wait)
        if self.l in r:
            try:
                s = self.l.accept()[0]
                s.setblocking(0)
                cs.append(Client(s))
                self.last = None
            except (socket.error, OSError):
                pass
        for c in list(cs):
            try:
                if c.s in r:
                    d = c.s.recv(65536)
                    if not d:
                        raise OSError('gone')
                    lines = (c.inp + d).split(b'\n')
                    c.inp = lines.pop()[-8192:]
                    for x in lines:
                        x = text(x)
                        if x == 'list':
                            c.asked, c.up, c.taste, c.jb = True, None, -1, {}
                            c.ends = self.store.nends if self.store else 0
                        f = x.split('\t')
                        if self.store is not None and self.store.command(f[0], f[1:]):
                            continue
                        for y in self.e.command(x):
                            self._put(c, y)
                    self.last = None
                if c.s in w:
                    c.outp = c.outp[c.s.send(c.outp):]
                if len(c.outp) > self.MAX_OUT:
                    raise OSError('too slow')
            except (socket.error, OSError):
                e = sys.exc_info()[1]
                if getattr(e, 'errno', None) in (errno.EAGAIN, errno.EINTR):
                    continue
                c.s.close()
                cs.remove(c)
        return [x for x in extra if x in r]

    def _put(self, c, line):
        c.outp += data(line) + b'\n'

    def tell(self):
        s, now = self.e.status(), time.time()
        if s != self.last and (self.last is None or now - self.last_at > 0.2):
            self.last, self.last_at = s, now
            for c in self.clients:
                if len(c.outp) < 4096:
                    self._put(c, s)
        news = self.clients and self.e.queue_news()
        for c in self.clients:
            if c.asked and c.up != news and len(c.outp) < 4096:
                c.up = news
                for y in news:
                    self._put(c, y)
            if c.asked and len(c.outp) < 4096:
                lines, c.taste = self.e.taste.news(c.taste)
                for y in lines:
                    self._put(c, y)
        if self.store is None:
            return
        lines = self.store.lines()
        for c in self.clients:
            if c.asked and len(c.outp) < 4096:
                for y in lines:                                  # "js" before "je": the screen has the new state when it hears of the end
                    if c.jb.get(y[:2]) != y:
                        c.jb[y[:2]] = y
                        self._put(c, y)
                for n, y in self.store.ends:
                    if n > c.ends:
                        c.ends = n
                        self._put(c, y)

    def close(self):
        for c in self.clients:
            c.s.close()
        self.l.close()
        try:
            os.unlink(self.path)
        except OSError:
            pass


def wanted(path, what):
    """"Resume Playback" or "Autoplay" in the UI's surround.json: on unless it says 0."""
    try:
        f = open(path)
        try:
            return json.loads(f.read()).get(what, 1) != 0
        finally:
            f.close()
    except (IOError, OSError, ValueError, AttributeError):
        return True


def places(store):
    """Where album folders can be, as in surround.c: the card, sticks, the Jukebox."""
    e, d = os.environ.get('G80_SURROUND_ROOT'), os.environ.get('G80_APP_DIR')
    if e:
        return [e, store.root]
    try:
        m = ['/rw_data/media/%s/Surround' % x for x in os.listdir('/rw_data/media') if x[:1] != '.']
    except (IOError, OSError):
        m = []
    return [os.path.join(d, '../../Surround')] * bool(d) + ['/navi/Surround'] + m + [store.root]


def main():
    stop = [False]
    for s in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
        signal.signal(s, lambda _s, _f: stop.__setitem__(0, True))
    signal.signal(signal.SIGPIPE, signal.SIG_IGN)
    t0 = time.time()

    folder = os.environ.get('G80_DATA_DIR')
    sound = folder and sr_keep.SoundLog(folder) or None

    def log(s):
        sys.stderr.write('%8.1f %s\n' % (time.time() - t0, s))
        sys.stderr.flush()
        if sound is not None:
            sound.add(s)
    box = []
    fake = os.environ.get('G80_SURROUND_SND')                    # tests: a stand-in for cp_snd.py

    class Snd(cp_music.LineProc):
        """Its command needs the bus address of a running UI process: found at each start, not at boot."""
        def start(self):
            cmd = (fake.split(), None) if fake else cp_music.snd_command(script=cp_snd.__file__.replace('.pyc', '.py'))
            if cmd is None:
                self.log('no session bus address')
                return False
            self.cmd, self.env = cmd
            return cp_music.LineProc.start(self)
    snd = Snd('cp_snd', None, None, lambda s: box[0].on_snd(s), log)
    data = os.path.join(os.environ.get('G80_APP_DIR') or os.path.dirname(_HERE), 'data')
    e = Engine(snd, CarLog(os.environ.get('G80_SURROUND_CARLOG') or cp_music.CAR_LOG), data, log=log,
               can=None if fake else lambda: cp_can.CanSocket('can0', [cp_music.CLUSTER_ID]))
    box.append(e)

    class Car(cp_music.LineProc):
        def start(self):
            f = os.environ.get('G80_SURROUND_CAR')               # tests
            cmd = (f.split(), None) if f else sr_car.command()
            if cmd is None:
                return False
            self.cmd, self.env = cmd
            return cp_music.LineProc.start(self)
    e.car = Car('sr_car', None, None, e.on_car, log)
    store = sr_store.Store(log)
    e.where = lambda path: sr_store.where(path, lambda: places(store))
    srv = Server(e, store=store)
    ctl = [3] if os.environ.get('G80_SERVICE') == '1' else []    # the launcher's line

    def ask(line):
        try:
            os.write(3, line.encode('ascii') + b'\n')
        except OSError:
            pass
    if ctl:
        e.come_back = lambda: ask('open')
        if os.environ.get('G80_AUDIO') == '1':
            e.ask = ask
    card, rest = None, b''
    if folder:
        keep = sr_keep.Keep(folder)
        e.autoresume, e.autoplay = [wanted(os.path.join(folder, 'surround.json'), x) for x in ('resume', 'autoplay')]
        e.taste = sr_keep.Taste(folder)
        k = keep.load()
        card = sr_keep.Card(keep, ask if ctl else None, log, sound, e.taste)
        if k is not None:
            # a second start after a crash does not play by itself: the song may be what broke it
            e.restore(k, e.autoresume and os.environ.get('G80_SERVICE_RUN', '1') == '1')
            if k['state'] != 'play' and e.snapshot() is not None:
                x = e.snapshot()
                card.wrote = (x[0], x[1], x[3])                  # nothing new to write
    log('ready')
    try:
        while not stop[0]:
            try:
                ready = srv.step(ctl)
            except select.error:
                continue
            if ready:
                try:
                    d = os.read(3, 4096)
                except OSError:
                    d = b''
                lines = (rest + d).split(b'\n')
                rest = lines.pop()[-200:]
                if not d or b'quit' in lines:
                    break
                for x in lines:
                    if x.startswith(b'audio '):
                        e.on_share(x[6:].decode('ascii', 'replace'))
                    elif card is not None:
                        card.answer(x.decode('ascii', 'replace'), time.time())
            e.tick()
            store.job(e.reading())
            srv.tell()
            if card is not None:
                card.job(e.snapshot(), time.time())
    finally:
        srv.close()
        store.close()
        e.close()
        if e.car is not None:
            e.car.close(1.0)
    return 0


if __name__ == '__main__':
    sys.exit(main())
