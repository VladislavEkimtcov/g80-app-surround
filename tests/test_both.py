#!/usr/bin/env python3
"""The real screen (host build, headless, real clock) and the real service over their socket, with stand-ins for aplay and the car:
the driver's queue from the dial to the order in which the files are played. test.sh builds the screen first.
G80_TEST_PY=<a Python 2>: the service runs in that one, as on the head unit (2.6)."""
import json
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
from test_surroundd import APLAY, D, DATA, SND, rd, side_by_side  # noqa: E402

UI = os.path.join(D, 'build/host/surround/surround')


class Both(unittest.TestCase):
    def setUp(self):
        self.d = d = tempfile.mkdtemp(dir='/tmp')
        for n, t in (('aplay', APLAY % sys.executable), ('snd.py', SND), ('car.log', 'x MMus[1]: y MW to Micom(6) : 01 10 00 02 10 00\n')):
            with open(os.path.join(d, n), 'w') as f:
                f.write(t)
        os.chmod(d + '/aplay', stat.S_IRWXU)
        os.mkdir(d + '/data')
        self.library(d + '/lib')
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

    def library(self, lib, albums=('One', 'Two'), songs=5, parts=20):        # 158 s a song, played eight times as fast
        for a in albums:
            os.makedirs(lib + '/' + a)
            for i in range(1, songs + 1):
                with open('%s/%s/%02d %s%d.ac3' % (lib, a, i, a, i), 'wb') as f:
                    f.write(rd(DATA + '/check.ac3') * parts)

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

    def now(self, secs=0.6):
        """The title as it is when so much time has passed."""
        end = time.time() + secs
        while time.time() < end:
            try:
                t = [x[6:] for x in self.line.recv(4096).decode().split('\n') if x.startswith('title ')]
            except socket.timeout:
                continue
            self.title = t[-1] if t else self.title
        return self.title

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


class Similar(Both):
    """Suggestions: Three is like One, Two a little; two songs each, 4 s to listen to."""
    test_winding = test_queue = None

    def library(self, lib):
        Both.library(self, lib, ('One', 'Two', 'Three'), 2, 4)
        t = {'One': (['prog-rock', 'space-rock'], ['spatial', 'epic']), 'Three': (['prog-rock', 'art-rock'], ['spatial', 'cinematic']),
             'Two': (['classic-rock'], ['raw'])}
        with open(lib + '/tags.json', 'w') as f:
            json.dump({'albums': dict((a, {'genres': g, 'vibes': v}) for a, (g, v) in t.items())}, f)

    def taste(self):
        """What the service says was listened to: {album: (heard, passed over, last, never)}."""
        s = socket.socket(socket.AF_UNIX)
        s.settimeout(5)
        s.connect(self.d + '/s')
        s.sendall(b'list\n')
        b = b''
        while b'\nhs\t' not in b:                                # the last line of it
            b += s.recv(4096)
        s.close()
        return dict((f[5], tuple(int(v) for v in f[1:5])) for f in [x.split('\t') for x in b.decode().split('\n')] if f[0] == 'h' and len(f) == 6)

    def first(self):
        """The first album of the main menu's Albums is One: it plays."""
        self.key('jog 3', 'push')
        self.expect('albums 0')
        self.key('push', 'push')
        self.expect('now One1 1')

    def test_the_album_is_over(self):
        self.first()
        self.key('right')
        self.expect('now One2 1')
        end = time.time() + 12
        while self.player()[1] < 2 and time.time() < end:
            time.sleep(0.1)
        st, i, at = self.player()
        self.assertEqual((st, i), ('play', 2))                   # nobody touched anything
        self.key('back', 'back')                                 # the title has the song wherever the driver is
        self.assertEqual(self.taste()['One'][:2], (1, 0))        # the second song was listened to, the first was not
        self.assertEqual(self.now()[:5], 'Three', self.title)    # not Two, although it is the next one in the list

    def test_similar_songs_from_now_on(self):
        self.first()
        self.key('menu', 'jog 3', 'push')
        self.expect('more 1 of 4')
        before = self.player()
        self.key('push')
        self.expect('now One1 1')
        after = self.player()
        self.assertEqual((before[0], after[:2]), ('play', ('play', 0)))
        self.assertTrue(before[2] < after[2], (before, after))   # the song was not begun again
        self.key('right')
        self.assertEqual(self.now()[:9], 'now Three', self.title)
        self.assertEqual(self.player()[1], 1)

    def test_never(self):
        self.key('jog 3', 'push', 'jog 1', 'menu', 'jog 3', 'push')          # One, Three, Two
        self.expect('more 1 of 4')
        self.key('jog 9')
        self.expect('more 3 of 4')
        self.key('push', 'menu')
        self.expect('albums 1')
        time.sleep(0.5)
        self.assertEqual(self.taste()['Three'][3], 1)
        self.key('jog -1', 'push', 'push')
        self.expect('now One1 1')
        self.key('right', 'right')                               # behind the album: Two is left
        self.assertEqual(self.now()[:7], 'now Two', self.title)


class Jukebox(Both):
    """One and Two are on the card. One goes into the car's Jukebox, off the card, and out of the Jukebox again."""
    test_winding = test_queue = None

    def library(self, lib):
        os.mkdir(self.d + '/usr')                                # /usr_data/g80
        os.environ.update(G80_JUKEBOX_ROOT=self.d + '/usr/store', G80_SURROUND_STORE=os.path.join(D, 'build/host/surround/surround-store'))
        Both.library(self, lib, ('One', 'Caf\u00e9'), 3, 4)
        with open(lib + '/One/cover.jpg', 'wb') as f:
            f.write(b'x' * 1000)
        with open(lib + '/tags.json', 'w') as f:
            json.dump({'albums': {'One': {'genres': ['prog-rock'], 'vibes': ['epic'], 'year': 1975}}}, f)
        os.utime(lib + '/One', (1e9, 1e9))
        self.store = self.d + '/usr/store/surround'

    def until(self, what, secs=20):
        end = time.time() + secs
        while not what() and time.time() < end:
            time.sleep(0.05)
        if not what():
            self.tell()
        self.assertTrue(what())

    def ui_again(self):
        self.line.close()
        self.ui.wait(10)
        self.ui.stderr.close()
        self.line, theirs = socket.socketpair()
        self.ui = subprocess.Popen(['/bin/sh', '-c', 'exec "$0" 3<&%d' % theirs.fileno(), UI], env=self.env, pass_fds=[theirs.fileno()],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        theirs.close()
        self.line.settimeout(0.2)
        self.title = ''
        time.sleep(1)

    def test_there_and_back(self):
        self.key('jog 3', 'push', 'jog 1', 'menu', 'jog 4')      # Albums, One: Minimize, Sound, Add, More Like This, Store in Jukebox
        self.expect('menu 4 of 8')
        self.key('push')
        self.until(lambda: os.path.isdir(self.store + '/One'))
        self.assertEqual(sorted(os.listdir(self.store + '/One')), ['01 One1.ac3', '02 One2.ac3', '03 One3.ac3', 'cover.jpg', 'tags.json'])
        self.assertEqual(rd(self.store + '/One/02 One2.ac3'), rd(self.d + '/lib/One/02 One2.ac3'))
        with open(self.store + '/One/tags.json') as f:
            self.assertEqual(json.load(f), {'albums': {'One': {'genres': ['prog-rock'], 'vibes': ['epic'], 'year': 1975, 'genre': 'prog-rock'}}})
        # the first song plays from the card; then the card has lost the album: the list goes on from the Jukebox
        self.key('push', 'push')
        self.expect('now One1 1')
        shutil.rmtree(self.d + '/lib/One')
        self.key('right')
        self.expect('now One2 1')
        time.sleep(0.6)
        self.assertEqual(self.player()[:2], ('play', 1))
        # the screen opened again: the album is there, and it is the song that plays
        self.ui_again()
        self.key('jog 1', 'push')
        self.expect('now One2 1')
        self.key('back', 'jog 2', 'push', 'jog 1', 'menu', 'jog 5')          # Albums, One: ... Now Playing is a line, too
        self.expect('menu 5 of 8')
        self.key('push')                                         # it is nowhere else: asked twice
        self.expect('menu 5 of 8')
        time.sleep(0.5)
        self.assertTrue(os.path.isdir(self.store + '/One'))
        self.key('push')
        self.until(lambda: not os.path.exists(self.store + '/One'))
        self.expect('main 2')                                    # on Albums, without Now Playing above it; the library is read again; its music has stopped
        self.assertEqual(self.player()[0], 'stop')
        self.key('jog 9', 'jog -1')
        self.key('back')

    def test_accents(self):
        """An album whose name is not plain, stored, and played from there."""
        self.key('jog 3', 'push', 'menu', 'jog 4', 'push')
        self.until(lambda: os.path.isdir(self.store + '/Caf\u00e9'))
        shutil.rmtree(self.d + '/lib/Caf\u00e9')
        self.ui_again()
        self.key('jog 3', 'push', 'push', 'push')
        self.expect('now Caf\u00e91 1')
        time.sleep(0.6)
        self.assertEqual(self.player()[0], 'play')

    def test_the_menu_is_open(self):
        """The Jukebox line comes while the menu is open: the selection stays on its line."""
        self.p.send_signal(signal.SIGKILL)
        self.p.wait()
        self.ui_again()
        self.key('jog 3', 'push', 'menu', 'jog 4')               # ... More Like This, Autoplay
        self.expect('menu 4 of 7')
        self.service()
        self.expect('menu 5 of 8')

    def test_cancel(self):
        with open(self.d + '/lib/One/04 Long.ac3', 'wb') as f:   # 100 MB: 1.6 s and more
            f.write(rd(DATA + '/check.ac3') * 290)
        self.key('jog 3', 'push', 'jog 1', 'menu', 'jog 4', 'push')
        self.until(lambda: os.path.isdir(self.store) and [x for x in os.listdir(self.store) if x[:5] == '.tmp-'])
        self.key('menu', 'jog 4', 'push')
        self.until(lambda: os.listdir(self.store) == [])
        self.expect('albums 1')


if __name__ == '__main__':
    side_by_side(sys.modules['__main__'], lambda c: [c.__name__ + '.' + n for n in unittest.TestLoader().getTestCaseNames(c)])
