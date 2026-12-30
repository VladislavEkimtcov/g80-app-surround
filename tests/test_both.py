#!/usr/bin/env python3
"""The real screen (host build, headless, real clock) and the real service over their socket, with stand-ins for aplay and the car:
the driver's queue from the dial to the order in which the files are played. test.sh builds the screen first.
G80_TEST_PY=<a Python 2>: the service runs in that one, as on the head unit (2.6)."""
import os
import shutil
import signal
import socket
import stat
import subprocess
import sys
import tempfile
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_surroundd import APLAY, D, DATA, SND, rd  # noqa: E402

UI = os.path.join(D, 'build/host/surround/surround')


class Both(unittest.TestCase):
    def setUp(self):
        self.d = d = tempfile.mkdtemp(dir='/tmp')
        for n, t in (('aplay', APLAY % sys.executable), ('snd.py', SND), ('car.log', 'x MMus[1]: y MW to Micom(6) : 01 10 00 02 10 00\n')):
            with open(os.path.join(d, n), 'w') as f:
                f.write(t)
        os.chmod(d + '/aplay', stat.S_IRWXU)
        os.mkdir(d + '/data')
        for a in ('One', 'Two'):
            os.makedirs('%s/lib/%s' % (d, a))
            for i in range(1, 6):
                with open('%s/lib/%s/%02d %s%d.ac3' % (d, a, i, a, i), 'wb') as f:
                    f.write(rd(DATA + '/check.ac3') * 20)                    # 158 s, played eight times as fast
        with open(d + '/data/surround.json', 'w') as f:
            f.write('{"ac3": 2, "dts": 2}')
        self.env = dict(os.environ, PATH=d + ':' + os.environ['PATH'], REC=d + '/rec', G80_SURROUND_SOCK=d + '/s', G80_DATA_DIR=d + '/data',
                        G80_LOG_DIR=d + '/log', G80_SURROUND_SND='%s %s/snd.py %s/snd.log' % (sys.executable, d, d),
                        G80_SURROUND_CARLOG=d + '/car.log', G80_APP_DIR=D, G80_SURROUND_ROOT=d + '/lib', G80_HEADLESS=d + '/ui', G80_PARKED='1')
        for k in ('G80_SCRIPT', 'G80_SURROUND_FAKE'):
            self.env.pop(k, None)
        os.makedirs(d + '/log', exist_ok=True)
        self.err = open(d + '/log/service.err', 'ab')
        self.service()
        self.line, theirs = socket.socketpair()
        # the launcher's line is descriptor 3
        self.ui = subprocess.Popen(['/bin/sh', '-c', 'exec "$0" 3<&%d' % theirs.fileno(), UI], env=self.env, pass_fds=[theirs.fileno()],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        theirs.close()
        self.line.settimeout(0.2)
        self.title = ''
        time.sleep(1)                                            # on, and it has found the service

    def service(self):
        self.p = subprocess.Popen([os.environ.get('G80_TEST_PY') or sys.executable, D + '/surroundd.py'], env=self.env, stderr=self.err)

    def tearDown(self):
        self.line.close()
        for p in (self.ui, self.p):
            if p.poll() is None:
                p.terminate()
            p.wait(10)
        self.ui.stderr.close()
        self.err.close()
        shutil.rmtree(self.d)

    def expect(self, want, secs=10):
        end = time.time() + secs
        while self.title != want and time.time() < end:
            try:
                d = self.line.recv(4096)
            except socket.timeout:
                continue
            self.assertNotEqual(d, b'', 'the screen has ended')
            t = [x[6:] for x in d.decode().split('\n') if x.startswith('title ')]
            self.title = t[-1] if t else self.title
        if self.title != want:
            self.tell()
        self.assertEqual(self.title, want)

    def tell(self):
        """What the service says about itself: a failure on a build machine leaves nothing else behind."""
        for n in sorted(os.listdir(self.d + '/log') if os.path.isdir(self.d + '/log') else []) + ['../snd.log']:
            try:
                with open(self.d + '/log/' + n, errors='replace') as f:
                    print('-- %s\n%s' % (n, f.read()[-4000:]))
            except (IOError, OSError) as e:
                print('-- %s: %s' % (n, e))
        print('-- service %s, screen %s' % (self.p.poll(), self.ui.poll()), flush=True)

    def key(self, *keys):
        for k in keys:
            self.line.sendall(('key %s press%s\n' % (k.partition(' ')[0], k[3:] if k[:4] == 'jog ' else '')).encode())
            time.sleep(0.25)

    def player(self):
        """What the service says of itself: state, entry, seconds."""
        s = socket.socket(socket.AF_UNIX)
        s.settimeout(5)
        s.connect(self.d + '/s')
        b = b''
        while b.count(b'\n') < 1:
            b += s.recv(4096)
        s.close()
        f = b.decode().split('\n')[0].split('\t')
        return f[1], int(f[2]), float(f[3])

    def test_winding(self):
        self.key('jog 3', 'push', 'push')
        self.expect('tracks 0')
        self.key('push')
        self.expect('now One1 1')
        self.key('jog -1')
        self.expect('now One1 0')
        self.key('jog -1')                                       # from "previous" on to the time bar, and back
        self.expect('now One1 -1')
        self.key('jog 1')
        self.expect('now One1 0')
        self.key('jog -1', 'push')
        self.expect('now One1 seek')
        self.key('push')                                         # pause
        time.sleep(0.6)
        st, i, at = self.player()
        self.assertEqual((st, i), ('pause', 0))
        self.key('jog 2')                                        # 10 s on; still paused
        self.assertAlmostEqual(self.player()[2], at, delta=0.05)              # not sent yet: the driver may still be turning
        time.sleep(0.7)
        self.assertEqual(self.player()[:2], ('pause', 0))
        self.assertAlmostEqual(self.player()[2], at + 10, delta=0.3)
        self.key('jog -1')
        time.sleep(0.7)
        self.assertAlmostEqual(self.player()[2], at + 5, delta=0.3)
        self.key('jog -30')                                      # the start
        time.sleep(0.7)
        self.assertEqual(self.player(), ('pause', 0, 0.0))
        self.key('jog 40')                                       # the end: not the next song
        time.sleep(0.7)
        st, i, at = self.player()
        self.assertEqual((st, i), ('pause', 0))
        self.assertTrue(154 < at < 156, at)
        self.key('jog -12', 'back')                              # BACK: done, the place just chosen counts; still in Now Playing
        self.expect('now One1 -1')
        time.sleep(0.4)
        st, i, at2 = self.player()
        self.assertEqual((st, i), ('pause', 0))
        self.assertAlmostEqual(at2, at - 100, delta=0.3)
        self.key('push', 'jog 1', 'push')                        # turn and push at once: plays from there
        time.sleep(0.4)
        st, i, at = self.player()
        self.assertEqual((st, i), ('play', 0))
        self.assertTrue(at2 + 4 < at < at2 + 20, (at2, at))
        self.key('jog 3')                                        # playing goes on from the new place
        time.sleep(0.7)
        st, i, at3 = self.player()
        self.assertEqual((st, i), ('play', 0))
        self.assertTrue(at + 14 < at3 < at + 40, (at, at3))
        self.expect('now One1 seek')
        self.key('jog 40')                                       # the song ends by itself: the dial is free again
        self.expect('now One2 -1')
        self.key('push')
        self.expect('now One2 seek')
        self.key('right')                                        # the dial tilted: the next song
        self.expect('now One3 -1')
        self.key('push')
        self.expect('now One3 seek')
        with open(self.d + '/car.log', 'a') as f:                # the driver takes the radio
            f.write('x MMus[1]: y MW to Micom(6) : 01 10 00 02 B0 00\n')
        self.expect('now One3 -1')
        self.assertEqual(self.player()[:2], ('stop', 2))
        self.key('push')
        self.expect('now One3 seek')
        self.p.send_signal(signal.SIGKILL)                       # nobody there to wind for
        self.p.wait()
        self.expect('now One3 -1')

    def test_queue(self):
        self.key('jog 3', 'push', 'push')                        # Albums, the first album
        self.expect('tracks 0')
        self.key('push')                                         # One1 plays
        self.expect('now One1 1')
        self.key('back', 'jog 2', 'right', 'jog 1', 'right', 'jog 1', 'right')              # One3, One4, One5 are queued
        self.expect('One1 4')
        self.key('back', 'back', 'jog -9', 'jog 2', 'push')      # Search, Now Playing, Queue
        self.expect('queue 3 0')
        self.key('jog 2', 'push', 'jog 1', 'push')               # One5, "Move to Top"
        self.expect('queue 3 button 1 0')
        self.key('back', 'jog 1', 'push', 'jog 4', 'push')       # One3, "Remove"
        self.expect('queue 2 button 4 1')
        # the service is killed: the screen finds the next one, which has the queue from the card
        time.sleep(2.5)
        self.p.send_signal(signal.SIGKILL)
        self.p.wait()
        self.service()
        time.sleep(1.5)
        self.key('back', 'jog -1')
        self.expect('queue 2 0')
        # another album: the queue stays
        self.key('back', 'jog 9', 'jog -5', 'push', 'jog 1', 'push')
        self.expect('tracks 0')
        self.key('push')
        self.expect('now Two1 1')
        self.key('right')
        self.expect('now One5 1')
        self.key('right')
        self.expect('now One4 1')
        self.key('left')                                         # back, and it is in the queue again
        self.expect('now One5 1')
        self.key('jog 9', 'push')
        self.expect('queue 1 0')
        self.key('back', 'right', 'right')
        self.expect('now Two2 5')
        self.key('jog 9', 'push')
        self.expect('queue 0 0')


if __name__ == '__main__':
    unittest.main()
