# -*- coding: utf-8 -*-
"""Emulator only (emulator_e2e.sh): the service and the screen from a card in /navi, against the car's real MICOM manager,
UISM, ALSA, GStreamer and Xorg. The emulated sound card has no S/PDIF (hw:0,1), so sound goes to plughw:0,0. Python 2.6."""
import array
import math
import os
import re
import signal
import socket
import subprocess
import sys
import time

APP = os.environ.get('SR_APP', '/navi/g80apps/surround')
SOCK = '/tmp/g80surround.sock'
LOG = '/log_data/log/log.log'
bad = [0]
n = [0]


def check(ok, what, extra=''):
    n[0] += 1
    bad[0] += not ok
    print('%s %s %s' % (ok and 'ok  ' or 'FAIL', what, extra))
    sys.stdout.flush()
    return ok


def until(f, secs):
    end = time.time() + secs
    while time.time() < end:
        r = f()
        if r:
            return r
        time.sleep(0.1)
    return f()


class Log(object):
    def __init__(self):
        self.at = os.path.getsize(LOG)

    def mains(self):
        f = open(LOG, 'rb')
        f.seek(self.at)
        d = f.read()
        f.close()
        return [m.group(1).lower() for m in re.finditer(r'MW to Micom\(6\) ?: ?01 10 00 02 ([0-9a-fA-F]{2}) ', d)]


class Svc(object):
    def __init__(self, dev='plughw:0,0'):
        env = dict(os.environ, G80_APP_DIR=APP, G80_SURROUND_DEV=dev)
        if not dev:
            del env['G80_SURROUND_DEV']
        self.err = open('/tmp/sr.err', 'w')
        self.p = subprocess.Popen(['/bin/sh', APP + '/bin/surround-service'], env=env, cwd='/', stderr=self.err,
                                  preexec_fn=lambda: os.setpgid(0, 0))
        self.s, self.st, self.buf = None, [], ''
        until(self.connect, 15)

    def connect(self):
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            s.connect(SOCK)
        except socket.error:
            return False
        s.setblocking(0)
        self.s = s
        return True

    def send(self, *lines):
        self.s.sendall('\n'.join(lines) + '\n')

    def status(self):
        while True:
            try:
                d = self.s.recv(65536)
            except socket.error:
                break
            if not d:
                break
            self.buf += d
        lines = self.buf.split('\n')
        self.buf = lines.pop()
        for x in lines:
            if x.startswith('st\t'):
                self.st = x.split('\t')
        return self.st

    def state(self, want):
        return lambda: (self.status() or ['', ''])[1] == want

    def pos(self):
        return float(self.status()[3])


def procs(word):
    r = []
    for p in os.listdir('/proc'):
        if p.isdigit():
            try:
                c = open('/proc/%s/cmdline' % p).read().replace('\0', ' ')
            except IOError:
                continue
            if word in c and 'emulator_guest' not in c and 'emulator_voice' not in c:
                r.append((int(p), c))
    return r


def decoded(path, kind):
    """The stereo route's own command, into a file: seconds of sound and its loudness."""
    sys.path.insert(0, APP + '/lib')
    sys.path.insert(0, APP + '/lib/vendor')
    import surroundd as sd
    cmd = (sd.DECODE % sd.DECODER[kind]) + 'cat > /tmp/sr.pcm'
    t = time.time()
    p = subprocess.Popen(['/bin/sh', '-c', cmd], stdin=subprocess.PIPE)
    f = open(path, 'rb')
    p.stdin.write(f.read(1800000))
    p.stdin.close()
    f.close()
    p.wait()
    t = time.time() - t
    a = array.array('h', open('/tmp/sr.pcm', 'rb').read())
    os.unlink('/tmp/sr.pcm')
    rms = [math.sqrt(sum([float(x) * x for x in a[c::20]]) / (len(a) / 20 + 1)) for c in (0, 1)]
    return len(a) / 96000.0, rms, t


def main():
    songs = []
    for d, _s, fs in sorted(os.walk('/navi/Surround')):
        songs += [os.path.join(d, f) for f in sorted(fs) if f.endswith('.ac3')]
    check(len(songs) > 1, 'songs on the card', len(songs))
    for k in ('ac3', 'dts'):
        secs, rms, t = decoded(APP + '/data/check.' + k, k)
        check(secs > 7 and min(rms) > 50, 'the car decodes %s to stereo' % k, '%.1f s, rms %d %d, took %.1f s' % (secs, rms[0], rms[1], t))
    log = Log()
    v = Svc()
    if not check(v.s is not None, 'the service answers', open('/tmp/sr.err').read()[-300:]):
        return
    rss = [x.split()[1] for x in open('/proc/%d/status' % v.p.pid) if x.startswith('VmRSS')]
    check(int(rss[0]) < 20000, 'memory of the idle service', rss[0] + ' KB')
    check(not [x for x in os.listdir('/proc/%d/fd' % v.p.pid) if os.readlink('/proc/%d/fd/%s' % (v.p.pid, x)).startswith('/navi')],
          'idle: nothing on the card is open')
    v.send('clear', *['add\t%s\tT%d\tA\tB' % (x, i) for i, x in enumerate(songs)])
    v.send('play\t0')
    check(until(lambda: v.status() and v.status()[8] == 'check-needed', 3), 'an unproven format is not played', v.st)
    check('61' not in log.mains(), 'and the source is not touched', log.mains())
    v.send('routes\tac3=stereo\tdts=stereo', 'play\t0\t20')
    check(until(v.state('play'), 10), 'plays', v.st)
    check(until(lambda: '61' in log.mains(), 60), 'source 0x61 taken', log.mains())
    check(procs('ffdec_ac3') and procs('aplay -q -D plughw'), 'decoder and player run')
    time.sleep(2)
    a, t = v.pos(), time.time()
    time.sleep(8)
    b, t = v.pos(), time.time() - t
    check(20 <= a and abs((b - a) / t - 1) < 0.12, 'the song runs at its speed', '%.1f s in %.1f s' % (b - a, t))
    cpu = [int(x) for x in open('/proc/%d/stat' % v.p.pid).read().split()[13:15]]
    print('     service cpu ticks %s' % cpu)
    v.send('pause')
    until(v.state('pause'), 2)
    time.sleep(1)
    a = v.pos()
    time.sleep(1.5)
    check(v.pos() == a and procs('aplay -q -D plughw'), 'paused: silence goes on')
    v.send('toggle', 'next')
    check(until(lambda: v.status()[2] == '1' and v.status()[1] == 'play', 5), 'next song', v.st)
    v.send('stop')
    check(until(lambda: v.status()[1] == 'stop' and log.mains() and log.mains()[-1] != '61', 60), 'stop gives the source back', log.mains())
    check(until(lambda: not procs('aplay -q -D plughw'), 3), 'no player left')
    v.send('resume')
    check(until(v.state('play'), 10), 'plays again')
    k = len(log.mains())
    until(lambda: len(log.mains()) > k, 60)                      # the log can lag half a minute here
    k = len(log.mains())
    os.killpg(v.p.pid, signal.SIGKILL)                           # as the launcher does when the card is pulled
    v.p.wait()
    check(until(lambda: len(log.mains()) > k and log.mains()[-1] != '61', 60), 'killed: the source goes back', log.mains())
    check(until(lambda: not procs('cp_snd.py') and not procs('aplay -q'), 5), 'killed: nothing left behind',
          procs('cp_snd.py') + procs('aplay -q'))
    # without S/PDIF the real device name must fail cleanly
    v = Svc('')
    v.send('routes\tac3=flag', 'add\t%s\tT\tA\tB' % songs[0], 'play\t0')
    check(until(lambda: v.status() and v.status()[8] == 'device', 20), 'no such output: told and given up', v.st)
    check(until(lambda: log.mains()[-1] != '61', 60), 'and the source is back', log.mains())
    os.kill(v.p.pid, signal.SIGTERM)
    check(until(lambda: v.p.poll() is not None, 8) and v.p.returncode == 0, 'ends by itself', v.p.returncode)
    print(open('/tmp/sr.err').read()[-900:])


def run(f):
    try:
        f()
    finally:
        for p, _c in procs(APP) + procs('cp_snd.py'):
            try:
                os.kill(p, signal.SIGKILL)
            except OSError:
                pass                                            # ended by itself meanwhile
        print('RESULT %d checks, %d failed' % (n[0], bad[0]))


if __name__ == '__main__':
    run(main)
