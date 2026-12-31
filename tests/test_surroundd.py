#!/usr/bin/env python3
"""Host tests of the player service: the bursts against ffmpeg's own S/PDIF muxer, the source rules with a fake car,
and the whole process with a stand-in aplay whose recording is decoded again."""
import json
import os
import random
import shutil
import socket
import stat
import struct
import subprocess
import sys
import tempfile
import time
import unittest

D = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, D)
import surroundd as sd  # noqa: E402
import sr_car  # noqa: E402
import sr_keep  # noqa: E402
import sr_store  # noqa: E402

DATA = os.path.join(D, 'data')
FF = shutil.which('ffmpeg')


def rd(p):
    with open(p, 'rb') as f:
        return f.read()


class Bursts(unittest.TestCase):
    @unittest.skipUnless(FF, 'no ffmpeg')
    def test_same_as_ffmpeg(self):
        for k in ('ac3', 'dts'):
            t, out = sd.Track(os.path.join(DATA, 'check.' + k)), b''
            while True:
                f = t.frame()
                if f is None:
                    break
                out += sd.burst(k, f)
            ref = subprocess.run([FF, '-v', 'error', '-i', t.f.name, '-c', 'copy', '-f', 'spdif', '-'],
                                 stdout=subprocess.PIPE, check=True).stdout
            self.assertEqual(len(out), t.count * sd.SAMPLES[k] * 4)
            a, b = bytearray(out), bytearray(ref)
            diff = [i for i in range(min(len(a), len(b))) if a[i] != b[i]]
            self.assertEqual((k, diff[:5], len(a)), (k, [], len(b)))
            t.close()

    def test_odd_frame(self):
        b = bytearray(sd.burst('dts', b'\x7f\xfe\x80\x01' + b'\x11' * 2009))
        self.assertEqual(len(b), 2048)
        self.assertEqual(list(b[:12]), [0x72, 0xF8, 0x1F, 0x4E, 0x0B, 0, 0xE8, 0x3E, 0xFE, 0x7F, 0x01, 0x80])
        self.assertEqual(list(b[8 + 2012:8 + 2016]), [0, 0x11, 0, 0])

    def test_refused(self):
        for h in (b'', b'ID3\x04' + b'\0' * 20, b'\x0b\x77\0\0\x40\x40' + b'\0' * 20, b'\x7f\xfe\x80\x01' + b'\0' * 20):
            with tempfile.NamedTemporaryFile() as f:
                f.write(h)
                f.flush()
                self.assertRaises(sd.BadFile, sd.Track, f.name)

    def test_seek_and_damage(self):
        p = os.path.join(DATA, 'check.ac3')
        t = sd.Track(p)
        self.assertAlmostEqual(t.secs, 7.9, delta=0.05)
        t.seek(3.2)
        a = t.frame()
        self.assertEqual(a, rd(p)[100 * 1792:101 * 1792])
        t.seek(1e9)
        self.assertIsNone(t.frame())
        t.close()


class Snd(object):
    def __init__(self, e):
        self.e, self.sent, self.up, self.deaf, self.src = e, [], False, False, None

    def start(self):
        self.up = True
        return True

    def alive(self):
        return self.up

    def put(self, s):
        self.sent.append(s)
        if not self.deaf and s.startswith('main'):
            self.e[0].on_snd('ok main 0x61 0' if s == 'main 1' else 'ok main 0x10 0')
            if s == 'main 1' and self.src is not None:
                self.src.ev.append(('main', 0x61, 0))            # as the car's log shows it
        return True

    def close(self, _w):
        self.sent.append('close')


class Source(object):
    def __init__(self):
        self.base, self.ev = (0x10, 0), []

    def start(self):
        return self.base

    def poll(self):
        e, self.ev = self.ev, []
        return e


class Can(object):
    def __init__(self):
        self.inbox, self.sent = [], []

    def recv(self):
        return self.inbox.pop(0) if self.inbox else None

    def send(self, i, d):
        self.sent.append(d)
        return i == 0x114


class Out(object):
    """An output the test pulls by hand."""
    def __init__(self, kind, route, pull, ended):
        self.kind, self.route, self._pull, self.ended, self.stopped = kind, route, pull, ended, False

    def stop(self):
        self.stopped = True


class Car(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.now = 100.0
        box = []
        self.snd, self.src, self.outs = Snd(box), Source(), []
        self.snd.src = self.src

        def out(*a):
            self.outs.append(Out(*a))
            return self.outs[-1]
        self.e = sd.Engine(self.snd, self.src, DATA, out, lambda: self.now)
        box.append(self.e)
        self.files = []
        for i, k in enumerate(('ac3', 'ac3', 'dts')):
            p = os.path.join(self.d, '%d.%s' % (i, k))
            n = {'ac3': 1792, 'dts': len(rd(os.path.join(DATA, 'silence.dts')))}[k]
            with open(p, 'wb') as f:
                f.write(rd(os.path.join(DATA, 'check.' + k))[:n * 60])
            self.files.append(p)
            self.e.command('add\t%s\tSong %d\tArtist\tAlbum' % (p, i))
        self.e.command('routes\tac3=flag\tdts=flag')

    def tearDown(self):
        self.e._close()
        shutil.rmtree(self.d)

    def run_for(self, s):
        for _i in range(int(round(s * 10))):
            self.now += 0.1
            self.e.tick()

    def st(self):
        return self.e.status().split('\t')

    def pull(self, n=1):
        r = None
        for _i in range(n):
            o = self.outs[-1]
            r = self.e.pull(o)
            if r is None:
                self.e.ended(o, '')
                return None
        return r

    def test_play_stop(self):
        self.e.command('play\t0')
        self.assertEqual(self.st()[1], 'wait')
        self.assertEqual(self.snd.sent, [])
        self.run_for(0.2)
        self.assertEqual(self.snd.sent, ['base 0x10 0', 'main 1'])
        self.assertEqual(self.outs, [])                          # no sound before the source is ours
        self.run_for(0.5)
        self.assertEqual((self.st()[1], len(self.outs), self.outs[0].route), ('play', 1, 'flag'))
        quiet = self.e.quiet['ac3'][0]
        self.assertEqual(self.pull(), quiet)                     # coded silence first
        self.pull(30)
        self.assertNotEqual(self.pull(), quiet)
        self.e.command('stop')
        self.run_for(0.1)
        self.assertTrue(self.outs[0].stopped)
        self.assertEqual(self.snd.sent[-1], 'main 0')
        self.assertGreater(float(self.st()[3]), 0.3)             # the place is kept

    def test_unproven_format_is_never_played(self):
        self.e.command('routes\tac3=\tdts=flag')
        self.e.command('play\t0')
        self.run_for(2)
        self.assertEqual((self.st()[1], self.st()[8], self.outs, self.snd.sent), ('stop', 'check-needed', [], []))

    def test_disc_and_unknown_source(self):
        self.src.base = (0x20, 0)
        self.e.command('play\t0')
        self.run_for(1)
        self.assertEqual((self.st()[1], self.st()[8], self.outs), ('stop', 'disc', []))
        self.assertNotIn('main 1', self.snd.sent)
        self.src.base = None
        self.e.command('play\t0')
        self.run_for(4)
        self.assertEqual((self.st()[8], self.outs), ('no-source', []))
        self.assertNotIn('main 1', self.snd.sent)
        self.src.base = (0x10, 0)
        self.snd.deaf = True
        self.e.command('play\t0')
        self.run_for(7)
        self.assertEqual((self.st()[8], self.outs, self.snd.sent[-1]), ('no-source', [], 'main 0'))

    def go(self, i=0):
        self.e.command('play\t%d' % i)
        self.run_for(0.8)
        self.pull(20)

    def test_driver_chooses_radio(self):
        self.go()
        self.src.ev = [('main', 0xB0, 0)]
        self.run_for(0.2)
        self.assertEqual((self.st()[1], self.st()[8]), ('stop', 'other'))
        self.assertTrue(self.outs[0].stopped)
        self.assertIn('away', self.snd.sent)
        self.assertNotIn('main 0', self.snd.sent)

    def test_voice_mix_and_reassert(self):
        self.go()
        self.src.ev = [('mix', 0x00, 1)]
        self.run_for(0.2)
        at = self.e.track.at
        self.assertEqual(self.pull(5), self.e.quiet['ac3'][0])
        self.assertEqual(self.e.track.at, at)
        self.src.ev = [('mix', 0x00, 0), ('main', 0x10, 0)]      # UISM puts its own source back
        self.run_for(0.2)
        n = self.snd.sent.count('main 1')
        self.run_for(0.6)
        self.assertEqual(self.snd.sent.count('main 1'), n + 1)
        self.pull(20)
        self.assertGreater(self.e.track.at, at)
        self.assertEqual(self.st()[1], 'play')

    def test_chosen_by_voice(self):
        """The car's own lines (UISM in the emulator, 2026-12-24): "Sirius XM" while SiriusXM lies under us looks like a
        cancelled command, but for the line that names the command."""
        def says(*ev):
            self.go()
            n = self.snd.sent.count('main 1')
            self.src.ev = [('mix', 0x01, 1)]
            self.run_for(3)
            self.src.ev = list(ev)
            self.run_for(2)
            return self.st()[1], self.st()[8], self.snd.sent.count('main 1') - n
        self.assertEqual(says(('mix', 0x01, 0), ('main', 0x10, 0)), ('play', '-', 1))
        self.assertEqual(says(('chose', 100, 0), ('mix', 0x01, 0), ('main', 0x10, 0)), ('stop', 'other', 0))
        self.assertIn('away', self.snd.sent)
        self.assertEqual(says(('mix', 0x01, 0), ('main', 0x10, 0), ('chose', 100, 0)), ('stop', 'other', 0))
        self.assertEqual(says(('chose', 110, 0), ('mix', 0x01, 0), ('main', 0xB0, 0)), ('stop', 'other', 0))
        self.assertEqual(self.e.base[0], 0xB0)
        self.assertEqual(says(('mix', 0x01, 0), ('main', 0xB0, 0)), ('play', '-', 1))         # the old choice is used up

    def test_source_again_after_a_channel(self):
        self.go()
        n = self.snd.sent.count('main 1')

        def closes(ch, *more):
            self.src.ev = [('mix', ch, 1)]
            self.run_for(1)
            self.assertEqual(self.pull(5), self.e.quiet['ac3'][0])
            self.src.ev = [('mix', ch, 0)] + list(more)
            self.run_for(0.3)
            self.assertEqual(self.pull(5), self.e.quiet['ac3'][0])
            self.run_for(1.5)
            return self.snd.sent.count('main 1') - n
        for i, ch in enumerate((0x2A, 0x01, 0x08)):              # CarPlay's directions, Siri, an announcement: nobody else sends it
            self.assertEqual(closes(ch), i + 1)
        self.assertEqual(closes(0x00), 3)                        # MICOM brings it back itself
        self.assertEqual(closes(0x70), 3)
        self.assertEqual(closes(0x01, ('main', 0x10, 0)), 4)     # the factory sent its own: once, not twice
        self.assertEqual(len(self.e.fights), 1)                  # and our own sending is no fight
        self.src.ev = [('mix', 0x01, 1), ('mix', 0x00, 1), ('mix', 0x01, 0)]
        self.run_for(1.5)
        self.assertEqual(self.snd.sent.count('main 1') - n, 4)   # another one is still open
        self.src.ev = [('mix', 0x00, 0)]
        self.run_for(1.5)
        self.assertEqual((self.st()[1], self.st()[8]), ('play', '-'))
        self.e.command('stop')
        self.run_for(0.3)
        self.src.ev = [('mix', 0x2A, 1), ('mix', 0x2A, 0)]
        self.run_for(1.5)
        self.assertEqual(self.snd.sent.count('main 1') - n, 4)   # not ours any more
        self.assertEqual(self.snd.sent[-1], 'main 0')

    def test_same_source_is_only_logged(self):
        self.go()
        said = []
        self.e.log_out = said.append
        sent = list(self.snd.sent)
        self.src.ev = [('mix', 0x01, 1), ('mix', 0x01, 0)]
        self.run_for(1)
        self.src.ev = [('same', '31', 0)] * 60
        self.run_for(1)
        same = [x for x in said if 'asked for its source' in x]
        self.assertEqual(len(same), 50)
        self.assertIn('31, which it thinks is on; before it: channel 0x01 closed, 1.', same[0])
        self.assertEqual((self.st()[1], [x for x in self.snd.sent if x not in sent]), ('play', []))

    def test_songs_formats_end(self):
        self.go()
        self.pull(60)
        self.assertEqual(self.st()[2], '1')                      # the next song, same output, no gap
        self.assertEqual(len(self.outs), 1)
        while self.pull() is not None:
            pass
        self.assertEqual(self.st()[2], '2')
        self.run_for(0.3)
        self.assertEqual((len(self.outs), self.outs[1].kind), (2, 'dts'))
        while self.pull() is not None:
            pass
        self.run_for(0.3)
        self.assertEqual((self.st()[1], self.st()[2], self.st()[8]), ('stop', '0', '-'))
        self.assertEqual(self.snd.sent[-1], 'main 0')

    def test_repeat_shuffle_skip(self):
        self.e.command('repeat\t1')
        self.go(2)
        self.pull(80)
        self.assertEqual(self.st()[2], '0')
        self.e.command('shuffle\t1')
        self.assertEqual(self.st()[2], '0')
        self.assertEqual(sorted(self.e.order), [0, 1, 2])
        self.e.command('shuffle\t0')
        self.e.command('next')
        self.assertEqual(self.st()[2], '1')
        self.e.command('pause')
        self.e.command('next')
        self.assertEqual((self.st()[1], self.st()[2]), ('pause', '2'))
        self.run_for(301)
        self.assertEqual((self.st()[1], self.snd.sent[-1]), ('stop', 'main 0'))

    # -- the driver's queue. The album is 0 1 2; what is queued gets 3, 4, ...
    def queue(self, *names):
        for n in names:
            p = os.path.join(self.d, n + '.ac3')
            if not os.path.exists(p):
                shutil.copy(self.files[0], p)
            self.e.command('queue\t%s\t%s\tArtist\tAlbum' % (p, n))

    def heard(self, most=20):
        """The names of what plays from here on, to the end."""
        out, last = [], None
        for _i in range(200 * most):
            if self.e.track is not None and self.e.track is not last:
                last = self.e.track
                out.append(self.e.queue[self.e.order[self.e.at]][1])
            if self.st()[1] == 'stop' or len(out) == most:
                break
            if self.st()[1] == 'wait' or self.pull() is None:
                self.run_for(0.3)
        return out

    def up(self):
        g = [x.split('\t') for x in self.e.queue_news()]
        self.assertEqual((g[-1][0], int(g[-1][1])), ('up', self.e.gen))
        names = dict([(x[2], os.path.basename(x[3])[:-4]) for x in g[:-1]])
        return [names[i] for i in g[-1][2].split()]

    def test_queue_plays_next_then_the_album(self):
        self.go()
        self.queue('A', 'B')
        self.assertEqual((self.up(), self.st()[2]), (['A', 'B'], '0'))
        self.assertEqual(self.heard(), ['Song 0', 'A', 'B', 'Song 1', 'Song 2'])
        self.assertEqual((self.st()[1], self.st()[2], self.up(), self.e.order), ('stop', '0', [], [0, 1, 2]))

    def test_queue_managed(self):
        self.go()
        self.queue('A', 'B', 'C', 'D')
        self.e.command('qmove\t5\t-1')
        self.assertEqual(self.up(), ['A', 'C', 'B', 'D'])
        self.e.command('qmove\t3\t1')
        self.assertEqual(self.up(), ['C', 'A', 'B', 'D'])
        self.e.command('qmove\t6\t-99')
        self.e.command('qmove\t6\t-1')                           # it is the first already
        self.assertEqual(self.up(), ['D', 'C', 'A', 'B'])
        self.e.command('qdrop\t5')
        self.assertEqual(self.up(), ['D', 'A', 'B'])
        for c in ('qdrop\t5', 'qdrop\t1', 'qplay\t0', 'qmove\t99\t1', 'qmove\t3', 'qplay\tx'):      # not in the queue, or no sense
            self.e.command(c)
        self.assertEqual((self.up(), self.st()[2]), (['D', 'A', 'B'], '0'))
        self.e.command('qplay\t4')                                # now; the others stay
        self.assertEqual((self.st()[1], self.st()[2], self.up()), ('play', '4', ['D', 'A']))
        self.e.command('qclear')
        self.assertEqual((self.up(), self.heard()), ([], ['B', 'Song 1', 'Song 2']))

    def test_queue_next_and_prev(self):
        self.go()
        self.queue('A', 'B')
        self.e.command('next')
        self.e.command('next')
        self.assertEqual((self.st()[2], self.up()), ('4', []))
        self.e.command('prev')                                   # back: the song is in the queue again
        self.assertEqual((self.st()[2], self.up()), ('3', ['B']))
        self.e.command('prev')
        self.assertEqual((self.st()[2], self.up()), ('0', ['A', 'B']))
        self.e.command('prev')                                   # from the first to the last: the queue comes along
        self.assertEqual((self.st()[2], self.up()), ('2', ['A', 'B']))
        for i in ('3', '4', '0'):
            self.e.command('next')
            self.assertEqual(self.st()[2], i)
        self.e.command('next')
        self.queue('C')
        self.e.command('prev')
        self.assertEqual((self.st()[2], self.up()), ('0', ['C']))
        self.assertEqual(self.heard(), ['Song 0', 'C', 'Song 1', 'Song 2'])

    def test_queue_stays_with_another_album(self):
        self.go()
        self.queue('A', 'B')
        self.e.command('next')
        self.e.command('clear\t7')
        self.assertIsNone(self.e.snapshot())
        for p in self.files[:2]:
            self.e.command('add\t%s\tNew\tArtist\tAlbum' % p)
        self.e.command('shuffle\t0')
        self.e.command('play\t1')
        self.assertEqual((self.e.gen, self.st()[2], self.up()), (7, '1', ['B']))
        self.assertEqual(self.e.command('list')[0].split('\t')[2:], ['3', '7', '2', '2', ''])
        self.assertEqual(self.heard(), ['New', 'B'])

    def test_another_album_keeps_the_output(self):
        """Between "clear" and "play" there is no song: the output waits, it is not opened again."""
        self.go()
        self.pull(30)
        n = len(self.outs) if hasattr(self, 'outs') else None
        out = self.e.out
        self.e.command('clear\t7')
        self.assertEqual(self.pull(), self.e.quiet['ac3'][0])
        self.e.command('add\t%s\tNew\tArtist\tAlbum' % self.files[0])
        self.e.command('play\t0')
        self.run_for(1)
        self.assertTrue(self.e.out is out and n == (len(self.outs) if hasattr(self, 'outs') else None))
        self.e.command('clear\t8')                               # and nothing follows
        self.run_for(self.e.FILL_S + 1)
        self.assertIsNone(self.e.pull(out))

    def test_queue_alone(self):
        self.e.command('clear')
        self.e.command('play\t0')                                # nothing there
        self.queue('A', 'B', 'C')
        self.assertEqual((self.st()[1], self.st()[2], self.up()), ('stop', '-1', ['A', 'B', 'C']))
        k = sr_keep.parse_queue(self.e.snapshot()[0])
        self.assertEqual((self.e.snapshot()[1], k['own'], len(k['queue'])), (-1, 0, 3))
        self.e.command('toggle')
        self.run_for(1)
        self.assertEqual((self.st()[1], self.up()), ('play', ['B', 'C']))
        self.assertEqual(self.heard(), ['A', 'B', 'C'])
        self.assertEqual((self.st()[1], self.up(), self.e.order), ('stop', [], [2]))         # the last one is still shown

    def test_queue_emptied_is_kept_empty(self):
        self.e.command('clear')
        self.e.command('play\t0')
        self.queue('A')
        self.assertIsNotNone(self.e.snapshot())
        self.e.command('qdrop\t0')
        k = sr_keep.parse_queue(self.e.snapshot()[0])
        k.update(at=self.e.snapshot()[1], secs=0.0, state='stop')
        self.e.restore(k, True)
        self.assertEqual((self.up(), self.st()[1]), ([], 'stop'))

    def test_queue_and_shuffle_repeat(self):
        self.go(1)
        self.queue('A', 'B')
        self.e.command('shuffle\t1')
        self.assertEqual((self.st()[2], self.up(), sorted(self.e.order)), ('1', ['A', 'B'], [0, 1, 2, 3, 4]))
        self.e.command('next')
        self.e.command('shuffle\t0')                             # after a queued song the album goes on where it was left
        self.assertEqual((self.e.order, self.st()[2], self.up()), ([0, 1, 3, 4, 2], '3', ['B']))
        self.e.command('shuffle\t1')
        self.e.command('shuffle\t0')
        self.assertEqual((self.e.order, self.st()[2]), ([0, 1, 3, 4, 2], '3'))
        self.e.command('repeat\t1')
        self.assertEqual(self.heard(7), ['A', 'B', 'Song 2', 'Song 0', 'Song 1', 'Song 2', 'Song 0'])

    def test_shuffle_plays_all(self):
        for _i in range(20):
            self.e.command('shuffle\t1')
            self.e.command('play\t2')
            self.assertEqual((self.e.at, sorted(self.e.order), self.st()[2]), (0, [0, 1, 2], '2'))

    def test_queue_any_order_of_presses(self):
        """2000 random commands: no song of the album is lost or doubled, and what waits in the queue leaves it only by being played,
        removed or cleared."""
        rnd, n = random.Random(5), 0
        self.go()
        for _i in range(2000):
            up, c = self.e._upcoming(), rnd.choice(['queue'] * 4 + ['next', 'next', 'prev', 'prev', 'qmove', 'qdrop', 'qplay', 'shuffle', 'repeat', 'end',
                                                                     'new' if rnd.random() < 0.2 else 'next'])
            i = rnd.choice(up) if up else 3
            names = sorted([self.e.queue[k][1] for k in up])
            if c == 'queue':
                n += 1
                self.e.command('queue\t%s\tq%d\tA\tB' % (self.files[0], n))
                if len(up) < self.e.QUEUE_MAX:
                    names = sorted(names + ['q%d' % n])
            elif c == 'new':
                self.e.command('clear')
                for p in self.files:
                    self.e.command('add\t%s\tS\tA\tB' % p)
                self.e.command('play\t%d' % rnd.randrange(3))
            elif c == 'end':
                self.e._ended()
            else:
                self.e.command('%s\t%d%s' % (c, rnd.randrange(3) if c in ('shuffle', 'repeat') else i, c == 'qmove' and '\t%d' % rnd.randrange(-4, 5) or ''))
            o, now = self.e.order, sorted([self.e.queue[k][1] for k in self.e._upcoming()])
            self.assertEqual(([k for k in sorted(o) if k < self.e.own], len(set(o))), ([0, 1, 2], len(o)), c)
            self.assertTrue(0 <= self.e.at < len(o), c)
            gone = [x for x in names if x not in now]
            if c in ('next', 'end', 'qdrop', 'qplay'):
                self.assertTrue(len(gone) <= 1, (c, gone))
            else:
                self.assertEqual(gone, [], c)
            k = sr_keep.parse_queue(self.e.snapshot()[0])
            self.assertEqual([k['queue'][x][1] for x in k['order']], [self.e.queue[x][1] for x in o])

    def test_queue_is_told(self):
        """Over the socket: a UI hears of the queue when it comes, and once for each change."""
        srv = sd.Server(self.e, os.path.join(self.d, 's'))
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            s.connect(srv.path)
            s.setblocking(False)

            def talk(line):
                s.sendall(line.encode() + b'\n')
                got = b''
                for _i in range(8):
                    srv.step([], 0.01)
                    srv.tell()
                    try:
                        got += s.recv(65536)
                    except BlockingIOError:
                        pass
                return [x for x in got.decode().split('\n') if x[:2] in ('q\t', 'qn', 'up')]
            self.assertEqual(talk('list'), ['q\t3\t3\t0\t3\t3\t', 'up\t0\t'])
            self.go()
            self.assertEqual(talk('queue\t/x.ac3\tT\tA\tB'), ['qn\t0\t3\t/x.ac3', 'up\t0\t3'])
            self.assertEqual(talk('repeat\t0'), [])
            self.assertEqual(talk('queue\t/y.ac3\tT\tA\tB')[-1], 'up\t0\t3 4')
            self.assertEqual(talk('qmove\t4\t-1')[-1], 'up\t0\t4 3')
            self.assertEqual(talk('qclear'), ['up\t0\t'])
        finally:
            s.close()
            srv.close()

    def test_queue_has_an_end(self):
        self.go()
        self.queue(*['A'] * 130)
        self.assertEqual((len(self.up()), len(self.e.queue)), (100, 103))

    def test_queue_missing_and_unproven(self):
        self.go()
        self.queue('A', 'B')
        os.unlink(os.path.join(self.d, 'A.ac3'))
        self.assertEqual(self.heard(), ['Song 0', 'B', 'Song 1', 'Song 2'])
        self.go()
        self.e.command('routes\tdts=')
        self.e.command('queue\t%s\tD\tArtist\tAlbum' % self.files[2])
        self.assertEqual(self.heard(), ['Song 0'])
        self.assertEqual(self.st()[8], 'check-needed')

    def test_queue_after_the_start(self):
        self.go()
        self.queue('A', 'X', 'B', 'C')
        self.e.command('qdrop\t4')
        self.e.command('next')
        b, at, _secs, state = self.e.snapshot()
        k = sr_keep.parse_queue(b)
        k.update(at=at, secs=0.0, state=state)
        self.assertEqual(([q[1] for q in k['queue']], k['order'], k['own'], at), (['Song 0', 'Song 1', 'Song 2', 'A', 'B', 'C'], [0, 3, 4, 5, 1, 2], 3, 1))
        self.e.command('clear')
        self.e.restore(k, False)
        self.assertEqual((self.st()[2], self.up()), ('3', ['B', 'C']))
        for mode, want in ((b'mode\t0\t0\n', (6, 6)), (b'mode\t0\t0\t3\n', (3, 3))):       # as 0.6.0 and 0.9.0 wrote it
            old = b.replace(b'mode\t0\t0\t3\t3\t\n', mode)
            self.assertNotEqual(old, b)
            o = sr_keep.parse_queue(old)
            self.assertEqual((o['own'], o['base'], o['name']), want + ('',))

    # -- suggested songs. The album is 0 1 2, the suggested ones are 3, 4, ...
    def album(self, *auto):
        """An album with suggested songs, as the UI sends it. Without an album: a mix."""
        self.e.command('clear\t%d\t%s' % (self.e.gen + 1, '' if auto[:1] != ('mix',) else 'Late Night'))
        for i, p in enumerate(self.files if auto[:1] != ('mix',) else []):
            self.e.command('add\t%s\tSong %d\tArtist\tAlbum' % (p, i))
        self.auto(*[x for x in auto if x != 'mix'])
        self.e.command('play\t0')
        self.run_for(1)

    def auto(self, *names):
        for n in names:
            p = os.path.join(self.d, n, '01 %s.ac3' % n)
            if not os.path.exists(p):
                os.mkdir(os.path.dirname(p))
                shutil.copy(self.files[0], p)
            self.e.command('auto\t%s\t%s\tArtist\t%s' % (p, n, n))

    def test_autoplay(self):
        self.album('S', 'T')
        self.assertEqual((self.e.alb, self.e.own, self.st()[13:]), (3, 5, ['1', str(self.e.gen)]))
        self.queue('Q')
        self.assertEqual((self.up(), self.st()[13]), (['Q'], '5'))
        self.assertEqual(self.heard(), ['Song 0', 'Q', 'Song 1', 'Song 2', 'S', 'T'])
        self.assertEqual((self.st()[1], self.st()[2], self.st()[8], self.e.order), ('stop', '0', '-', [0, 1, 2, 3, 4]))

    def test_autoplay_off(self):
        self.e.command('autoplay\t0')
        self.album('S', 'T')
        self.assertEqual(self.heard(), ['Song 0', 'Song 1', 'Song 2'])
        self.assertEqual((self.st()[1], self.st()[2]), ('stop', '0'))
        self.album('S', 'T')
        self.e.command('next')
        self.e.command('next')
        self.assertEqual((self.st()[2], self.st()[13]), ('2', '-1'))
        self.e.command('autoplay\t1')                            # turned on in the last song: at once
        self.assertEqual(self.st()[13], '3')
        self.e.command('next')
        self.queue('Q')
        self.e.command('autoplay\t0')                            # turned off in a suggested song: what the driver queued still plays
        self.assertEqual(self.heard(), ['S', 'Q'])
        self.assertEqual((self.st()[1], self.st()[2]), ('stop', '0'))

    def test_autoplay_and_prev(self):
        self.album('S', 'T')
        self.e.command('prev')                                   # the album's last, not the last suggestion
        self.assertEqual(self.st()[2], '2')
        for want in ('3', '4', '0'):                             # and behind the last suggestion the album again
            self.e.command('next')
            self.assertEqual(self.st()[2], want)
        self.e.command('prev')
        self.e.command('next')
        self.e.command('prev')
        self.assertEqual(self.st()[2], '2')

    def test_autoplay_repeat_and_shuffle(self):
        self.album('S', 'T')
        self.e.command('repeat\t1')                              # all: the album, not what is like it
        self.assertEqual(self.heard(5), ['Song 0', 'Song 1', 'Song 2', 'Song 0', 'Song 1'])
        self.e.command('next')
        self.assertEqual((self.st()[2], self.st()[13]), ('2', '0'))
        self.e.command('repeat\t2')
        self.assertEqual(self.st()[13], '-1')
        self.e.command('repeat\t0')
        self.e.command('next')
        self.e.command('repeat\t1')                              # it has left the album: to the end first
        self.assertEqual(self.st()[13], '4')
        self.e.command('next')
        self.assertEqual(self.st()[13], '0')
        self.e.command('repeat\t0')
        for _i in range(20):
            self.e.command('shuffle\t1')
            self.album('S', 'T')
            self.assertEqual((sorted(self.e.order[:3]), self.e.order[0], self.e.order[3:]), ([0, 1, 2], 0, [3, 4]))
        for _i in range(3):
            self.e.command('next')
        self.e.command('shuffle\t0')                             # among the suggested ones: nothing moves
        self.assertEqual((self.st()[2], self.st()[13]), ('3', '4'))
        self.e.command('next')
        self.e.command('next')                                   # the album again, in its order
        self.assertEqual((self.st()[2], self.e.order), ('0', [0, 1, 2, 3, 4]))

    def test_mix(self):
        self.e.command('autoplay\t0')                            # a mix does not ask for that
        self.album('mix', 'S', 'T', 'U')
        self.assertEqual((self.e.alb, self.e.own, self.e.name), (0, 3, 'Late Night'))
        self.assertEqual(self.e.command('list')[0].split('\t')[2:], ['3', str(self.e.gen), '3', '0', 'Late Night'])
        self.e.command('prev')
        self.assertEqual(self.st()[2], '0')
        self.e.command('shuffle\t1')
        self.e.command('shuffle\t0')
        self.assertEqual(self.heard(), ['S', 'T', 'U'])
        b, _at, _secs, _st = self.e.snapshot()
        k = sr_keep.parse_queue(b)
        self.assertEqual((k['own'], k['base'], k['name']), (3, 0, 'Late Night'))

    def test_keep(self):
        """Similar songs behind the one that is on: it plays on without a break."""
        self.album('S')
        self.queue('Q')
        self.e.command('next')
        self.e.command('next')
        self.pull(20)
        track, out, pos = self.e.track, len(self.outs), self.st()[3]
        self.queue('R')
        g = self.e.gen + 1
        self.e.command('keep\t%d\tLike Album' % g)
        self.assertIsNone(self.e.snapshot())
        while self.pull() != self.e.quiet['ac3'][0]:             # the song ends just now: a moment of silence, not the end
            pass
        self.auto('T', 'U')
        self.e.command('filled')
        self.assertEqual((self.e.track, self.st()[2], self.st()[14], self.e.name, self.up()), (track, '0', str(g), 'Like Album', ['R']))
        self.assertEqual(self.heard(), ['Song 1', 'R', 'T', 'U'])
        self.assertEqual(len(self.outs), out)
        self.assertEqual([q[1] for q in self.e.queue], ['Song 1', 'T', 'U', 'R'])
        self.assertTrue(pos)
        self.e.command('keep\t%d\tX' % (g + 1))                  # and nobody sends the rest: the song ends, that is all
        self.e.command('toggle')
        self.run_for(3)
        self.assertEqual(self.heard(), ['Song 1'])

    def test_autoplay_after_the_start(self):
        self.album('S', 'T')
        self.queue('Q')
        for _i in range(4):
            self.e.command('next')
        b, at, _secs, state = self.e.snapshot()
        k = sr_keep.parse_queue(b)
        k.update(at=at, secs=0.0, state=state)
        self.assertEqual((k['own'], k['base'], k['order'], at), (5, 3, [0, 5, 1, 2, 3, 4], 4))
        self.e.command('stop')
        self.e.command('clear')
        self.e.restore(k, False)
        self.e.command('toggle')
        self.run_for(1)
        self.assertEqual(self.heard(), ['S', 'T'])

    def test_autoplay_any_order_of_presses(self):
        """2000 random commands: nothing is lost or doubled, the suggested songs keep their order, and what the screen calls the next song is it."""
        rnd = random.Random(7)
        self.album('S', 'T', 'U')
        for k in range(2000):
            c = rnd.choice(['next'] * 5 + ['prev'] * 2 + ['end'] * 5 + ['queue', 'qdrop', 'shuffle', 'repeat', 'autoplay', 'autoplay', 'keep', 'new', 'new'])
            following, at = self.e._next(), self.e.order[self.e.at]
            if c == 'end':
                went = self.e._ended()
                now = self.e.order[self.e.at]
                if self.e.repeat == 2:
                    self.assertEqual((went, now), (True, at))
                else:
                    self.assertEqual((went, now), (True, following) if following >= 0 else (False, self.e.order[0]))
            elif c == 'queue':
                self.queue('Q')
            elif c == 'keep':
                self.e.command('keep\t%d\tK' % (self.e.gen + 1))
                self.auto('S', 'T')
                self.e.command('filled')
                self.assertEqual((self.e.at, self.e.alb, self.e.own), (0, 0, 3))
            elif c == 'new':
                self.e.command('clear\t%d' % (self.e.gen + 1))
                n = rnd.randrange(3)                             # none: a mix
                for p in self.files[:n]:
                    self.e.command('add\t%s\tS\tA\tB' % p)
                self.auto('S', 'T', 'U')
                self.e.command('play\t%d' % rnd.randrange(n or 1))
            else:
                self.e.command('%s\t%d' % (c, rnd.randrange({'repeat': 3}.get(c, 2)) if c != 'qdrop' else (self.e._upcoming() or [0])[0]))
            o = self.e.order
            self.assertEqual(([i for i in sorted(o) if i < self.e.own], len(set(o))), (list(range(self.e.own)), len(o)), c)
            self.assertTrue(0 <= self.e.at < len(o), c)
            some = [i for i in o if self.e.alb <= i < self.e.own]
            self.assertEqual(some, sorted(some), c)
            self.assertEqual(sr_keep.parse_queue(self.e.snapshot()[0])['base'], self.e.alb)

    def test_what_was_listened_to(self):
        t = self.e.taste = sr_keep.Taste(self.d)
        self.album('S', 'T', 'U', 'V')
        me = os.path.basename(self.d).encode()                   # the album's folder

        def of(k):
            return t.albums.get(k, [0] * 5)[:4]
        self.pull(20)
        self.assertEqual((t.seq, t.albums), (0, {}))
        self.e.command('stop')                                   # stopped and gone on: still the same song, noted once
        self.e.command('toggle')
        self.run_for(1)
        self.pull(70)
        self.assertEqual((self.st()[2], t.seq, of(me)), ('1', 1, [1, 0, 1, 0]))
        self.e.command('next')                                   # within the album that says nothing
        self.e.command('next')
        self.assertEqual((self.st()[2], of(b'S')), ('3', [0] * 4))
        self.e.command('next')                                   # at once: it was not even heard
        self.assertEqual((self.st()[2], of(b'S')), ('4', [0] * 4))
        self.e.track.count *= 100                                # a long song
        self.e.track.f = open(self.files[0], 'rb')
        self.e.PASSED_S = (0.5, 45.0)
        self.pull(40)
        self.e.command('next')
        self.assertEqual((self.st()[2], of(b'T')), ('5', [0, 1, 0, 0]))
        self.pull(55)
        self.assertEqual((of(b'U'), len(t.songs)), ([1, 0, 2, 0], 2))
        self.e.command('never\t%s\t1' % self.files[0])
        self.assertEqual(of(me), [1, 0, 1, 1])
        lines, ver = t.news(-1)
        self.assertEqual((sorted(lines)[:2], len(lines), lines[-1][:5]), ([b'h\t0\t1\t0\t0\tT', b'h\t1\t0\t1\t1\t' + me], 4, b'hs\t2\t'))
        self.e.command('never\t%s\t0' % self.files[0])
        lines, ver = t.news(ver)
        self.assertEqual((lines[0], len(lines), t.news(ver)), (b'h\t1\t0\t1\t0\t' + me, 2, ([], ver)))

    def test_winding(self):
        """Now Playing's time bar: whole frames from the chosen place, playing goes on, paused stays paused, never the next song."""
        n = 1000
        one = rd(os.path.join(DATA, 'check.ac3'))[:1792]
        with open(self.files[0], 'wb') as f:                     # 32 s; each frame says which one it is
            for i in range(n):
                f.write(one[:100] + struct.pack('>I', i) + one[104:])

        def which(b):
            self.assertEqual((len(b), bytearray(b[:4])), (6144, bytearray(b'\x72\xF8\x1F\x4E')))
            a = bytearray(b[8:8 + 1792])
            a[::2], a[1::2] = a[1::2], a[::2]                    # back to the file's bytes
            self.assertEqual(a[:100] + a[104:], bytearray(one[:100] + one[104:]))
            return struct.unpack('>I', bytes(a[100:104]))[0]
        self.go()
        self.assertEqual(self.st()[11:13], ['0', '0'])
        at = which(self.pull())
        self.assertEqual(which(self.pull()), at + 1)
        self.e.command('seek\t16.01\t0\t71')                     # between two frames: the one that is running there
        self.assertEqual((which(self.pull()), which(self.pull()), self.st()[1], self.st()[11]), (500, 501, 'play', '71'))
        self.e.command('seek\t0\t0\t72')
        self.assertEqual((which(self.pull()), len(self.outs)), (0, 1))                   # the same output: no gap
        self.e.command('seek\t8\t1\t73')                         # meant for a song that is over: told, not done
        self.assertEqual((which(self.pull()), self.st()[11]), (1, '73'))
        self.e.command('pause')
        quiet = self.e.quiet['ac3'][0]
        self.e.command('seek\t8\t0\t74')
        self.run_for(1)
        self.assertEqual((self.pull(20), self.st()[1], self.st()[3]), (quiet, 'pause', '8.0'))
        self.e.command('toggle')
        while self.pull() == quiet:
            pass
        self.assertEqual((self.e.track.at, self.st()[1]), (251, 'play'))
        for far in ('32', '1e5'):                                # the end: 3 s of it are left
            self.e.command('seek\t%s\t0\t75' % far)
            self.assertEqual((which(self.pull()), self.st()[2]), (906, '0'))
        for bad in ('nan', 'inf', 'x', ''):
            self.e.command('seek\t%s\t0\t76' % bad)
            self.assertEqual(self.e.track.at, 907)
        self.src.ev = [('mix', 0x01, 1)]                         # the car speaks: silent, and the place can be chosen all the same
        self.run_for(0.2)
        self.assertEqual(self.st()[12], '1')
        self.e.command('seek\t4\t0\t77')
        self.assertEqual((self.pull(3), self.e.track.at), (quiet, 125))
        self.src.ev = [('mix', 0x01, 0)]
        self.run_for(2)
        while self.pull() == quiet:
            pass
        self.assertEqual((self.e.track.at, self.st()[12]), (126, '0'))
        self.e.command('stop')                                   # no file is open: play goes on there
        self.e.command('seek\t20\t0\t78')
        self.assertEqual((self.st()[1], self.st()[3]), ('stop', '20.0'))
        self.e.command('toggle')
        self.assertEqual(self.e.track.at, 625)
        self.e.command('stop')
        self.e.command('seek\t500\t0\t79')                       # album.json said it was longer
        self.e.command('toggle')
        self.assertEqual((self.e.at, self.e.track.at), (0, 906))

    def test_missing_file_is_skipped(self):
        os.unlink(self.files[1])
        self.go()
        while self.pull() is not None:
            pass
        self.assertEqual(self.st()[2], '2')
        self.e.command('play\t1')
        self.assertEqual((self.st()[1], self.st()[8]), ('stop', 'file'))

    def test_player_dies(self):
        self.go()
        for _i in range(3):
            self.e.ended(self.outs[-1], 'broken pipe')
            self.run_for(0.3)
        self.assertEqual((self.st()[1], self.st()[8], self.snd.sent[-1]), ('stop', 'device', 'main 0'))

    def test_check(self):
        self.e.command('routes\tac3=\tdts=')
        self.e.command('check\tac3\tflag')
        self.run_for(0.8)
        self.assertEqual((self.st()[1], self.outs[0].kind, self.outs[0].route), ('check', 'ac3', 'flag'))
        while self.pull() is not None:
            pass
        self.run_for(0.2)
        self.assertEqual((self.st()[1], self.snd.sent[-1]), ('stop', 'main 0'))

    def test_bad_commands(self):
        for c in ('', 'play', 'play\tx', 'play\t99', 'seek\t', 'check\tmp3\tflag', 'check\tac3\trm', 'add\tx', 'zz\t\t'):
            self.assertEqual(self.e.command(c), [])
        self.assertEqual(self.st()[1], 'stop')


    # -- going on by itself
    class Helper(object):
        """sr_car.py: answers at once."""
        def __init__(self, e, power):
            self.e, self.power, self.sent, self.up = e, power, [], True

        def alive(self):
            return self.up

        start = alive

        def put(self, s):
            self.sent.append(s)
            if s == 'power':
                self.e.on_car('power ' + self.power)

    def saved(self, state='play', at=1, secs=0.5):
        q = sr_keep.queue_bytes([[p, 'S', 'A', 'B'] for p in self.files], [2, 0, 1], {'ac3': 'raw', 'dts': 'flag'}, 1, 0)
        k = sr_keep.parse_queue(q)
        k.update(at=at, secs=secs, state=state)
        self.e.command('clear')
        self.e.routes = {'ac3': None, 'dts': None}
        self.e.car = self.Helper(self.e, 'on')
        return k

    def test_goes_on_after_the_start(self):
        self.e.restore(self.saved(), True)
        self.assertIsNone(self.e.snapshot())
        self.run_for(1)
        self.assertEqual((self.st()[1], self.outs, 'main 1' in self.snd.sent), ('stop', [], False))
        self.src.ev = [('main', 0xB0, 0)]                        # the car sets its radio
        self.run_for(2.5)
        self.assertEqual(self.outs, [])
        self.run_for(1.5)
        self.assertEqual((self.st()[1], self.st()[2], self.outs[0].route), ('play', '0', 'raw'))
        self.assertEqual(self.snd.sent[-3:-1], ['base 0xb0 0', 'main 1'])
        self.assertGreaterEqual(self.e.track.pos, 0.48)
        self.src.ev = [('main', 0xB0, 0)]                        # its start sets the radio once more: not the driver
        self.run_for(1)
        self.assertEqual((self.st()[1], self.snd.sent[-1]), ('play', 'main 1'))
        self.src.ev = [('main', 0x10, 0)]                        # another source is the driver
        self.run_for(0.2)
        self.assertEqual((self.st()[1], self.st()[8]), ('stop', 'other'))

    def test_goes_on_when_the_car_has_no_source(self):
        # the power went while we played: the unit goes back to the Jukebox, finds it empty, sets 0x00 and stays there
        for start, ev in (((0, 0), []), ((0xB0, 0), [('main', 0x61, 0), ('main', 0, 0)]), ((0xB0, 0), [('main', 0xB0, 0), ('main', 0, 0)])):
            self.outs[:], self.src.base = [], start
            self.e.restore(self.saved(), True)
            self.run_for(1)
            self.src.ev = list(ev)
            self.run_for(17)
            self.assertEqual((self.st()[1], self.outs), ('stop', []))
            self.run_for(4)
            self.assertEqual(self.st()[1], 'play')
            self.assertEqual(self.snd.sent[-3:-1], ['base 0x00 0', 'main 1'])
            self.e.command('stop')
            self.run_for(2)
            self.assertIn('main 0', self.snd.sent[-3:])
        # it says nothing at first, then it has one: that one
        self.outs[:], self.src.base = [], (0, 0)
        self.e.restore(self.saved(), True)
        self.src.ev = [('main', 0, 0)]
        self.run_for(10)
        self.src.ev = [('main', 0x10, 0)]
        self.run_for(4)
        self.assertEqual((self.st()[1], self.snd.sent[-3:-1]), ('play', ['base 0x10 0', 'main 1']))

    def test_waits_for_the_ignition(self):
        self.e.restore(self.saved(), True)
        self.e.car.power = 'off'
        self.src.ev = [('main', 0xB0, 0)]
        self.run_for(400)                                        # on the battery
        self.assertEqual((self.st()[1], self.outs), ('stop', []))
        self.e.car.power = 'on'
        self.run_for(6)
        self.assertEqual(self.st()[1], 'play')

    def test_does_not_go_on(self):
        for k, go in ((self.saved('stop'), True), (self.saved('pause'), True), (self.saved(), False)):
            self.e.restore(k, go)
            self.src.ev = [('main', 0xB0, 0)]
            self.run_for(10)
            self.assertEqual((self.st()[1], self.outs), ('stop', []))
            self.assertAlmostEqual(float(self.st()[3]), 0.5)     # but the place is there
        self.e.restore(self.saved(), True)                       # a disc
        self.src.ev = [('main', 0x20, 0)]
        self.run_for(10)
        self.assertEqual((self.st()[1], self.outs), ('stop', []))
        self.e.restore(self.saved(), True)                       # the driver is faster
        self.e.command('stop')
        self.src.ev = [('main', 0xB0, 0)]
        self.run_for(10)
        self.assertEqual((self.st()[1], self.outs), ('stop', []))
        self.e.restore(self.saved(), True)                       # a car that says nothing: again at the next start
        self.src.base = None
        self.e.car.up = False
        self.run_for(200)
        self.assertEqual((self.e.auto, self.outs, self.e.snapshot()), (None, [], None))

    def test_cluster(self):
        """The cluster shows our input, the time and the song; the car's own radio, a call, a pause and the end."""
        can = self.e.cluster.can = Can()
        xm, state = b'\xb1\xe0' + b'\xff' * 6, sd.cp_music.state_frame
        can.inbox = [(0x114, xm)]
        self.run_for(1)
        self.assertEqual(can.sent, [])                           # not ours yet
        self.go()
        self.run_for(1)
        self.assertEqual(can.sent, [state(secs=0)])
        self.assertEqual(len([x for x in self.snd.sent if x.startswith('text')]), 1)
        self.e.track.close()
        self.e.track = sd.Track(os.path.join(DATA, 'check.ac3'))      # 7.9 s
        self.e.track.seek(5.5)
        self.run_for(1)
        self.assertEqual(can.sent[1:], [state(secs=5)])
        can.inbox = [(0x114, xm)]
        self.run_for(2)
        self.assertEqual(can.sent[2:], [state(secs=5)])          # the radio underneath wrote: ours again
        can.inbox = [(0x114, b'\x72' + b'\xff' * 7)]
        self.src.ev = [('mix', 2, 1)]
        self.e.track.seek(6.5)
        self.run_for(5)
        self.assertEqual(len(can.sent), 3)                       # a call stays there
        can.inbox = [(0x114, b'\x73' + b'\xff' * 7)]
        self.src.ev = [('mix', 2, 0)]
        self.run_for(3)
        self.assertEqual(can.sent[3:], [state(secs=6)])
        self.e.command('pause')
        self.run_for(5)
        self.assertEqual(len(can.sent), 4)
        self.e.command('stop')
        self.run_for(1)
        self.assertEqual((can.sent[-1], self.snd.sent[-1], self.e.cluster.on), (xm, 'main 0', False))

    def test_cluster_driver_picks_the_source_below(self):
        """"SiriusXM" over SiriusXM: its app was never off and draws nothing by itself."""
        self.src.base = (0xB0, 0)
        self.go()
        self.src.ev = [('chose', 100, 0), ('main', 0xB0, 0)]
        self.run_for(1)
        self.assertEqual((self.st()[1], self.snd.sent[-1]), ('stop', 'paint 0xb0'))

    def test_car_off_and_on(self):
        self.go()
        self.src.ev = [('power', 0, 0)]
        self.run_for(0.2)
        at = self.e.track.at
        self.assertEqual(self.pull(5), self.e.quiet['ac3'][0])
        self.assertEqual((self.e.track.at, self.e.snapshot()), (at, None))
        self.run_for(6)
        self.assertTrue(self.outs[0].stopped)
        self.src.ev = [('power', 1, 0), ('main', 0xB0, 0)]
        self.run_for(3)
        self.assertEqual((self.st()[1], len(self.outs)), ('play', 2))
        self.assertEqual(['main', 'text'], [x.split()[0] for x in self.snd.sent[-2:]])   # and the cluster has the song again
        self.pull(20)
        self.assertGreater(self.e.track.at, at)

    def test_what_is_kept(self):
        self.go(1)
        s = self.e.snapshot()
        self.assertEqual((s[1], s[3], sr_keep.parse_queue(s[0])['routes']), (1, 'play', {'ac3': 'flag', 'dts': 'flag'}))
        self.e.command('autoresume\t0')
        self.assertEqual(self.e.snapshot()[3], 'stop')
        self.e.command('autoresume\t1')
        self.src.ev = [('main', 0xB0, 0)]                        # another source: the driver ...
        self.run_for(0.2)
        self.assertIsNone(self.e.snapshot())
        self.run_for(9)
        self.assertEqual(self.e.snapshot()[3], 'stop')
        self.go(1)
        self.src.ev = [('main', 0xB0, 0)]                        # ... unless the car is switched off with it
        self.run_for(0.2)
        self.src.ev = [('power', 0, 0)]
        self.run_for(30)
        self.assertIsNone(self.e.snapshot())
        self.go(1)
        self.assertEqual(self.e.snapshot()[3], 'play')

    def test_sound_screen(self):
        self.e.car = self.Helper(self.e, 'on')
        self.e.command('car\tready')
        self.assertEqual(self.e.car.sent, [])
        self.e.command('car\tsound')
        self.assertEqual(self.e.car.sent, ['sound'])
        came = []
        self.e.come_back = lambda: came.append(1)
        self.src.ev = [('back', 0, 0), ('left', 0, 0)]           # BACK: to us again
        self.run_for(0.3)
        self.assertEqual(came, [1])
        self.src.ev = [('back', 0, 0), ('left', 0, 0)]           # later ones are not our business
        self.run_for(0.3)
        self.e.command('car\tsound')
        self.src.ev = [('left', 0, 0)]                           # HOME stays HOME
        self.run_for(4)
        self.src.ev = [('back', 0, 0), ('left', 0, 0)]
        self.run_for(0.3)
        self.assertEqual(came, [1])
        self.e.command('car\tsound')
        self.src.ev = [('left', 0, 0)]                           # the lines of two programs, the other way round
        self.run_for(0.6)
        self.src.ev = [('back', 0, 0)]
        self.run_for(0.3)
        self.assertEqual(came, [1, 1])


class Shared(Car):
    """With a launcher that shares out the sound. All of Car again, with one that always says yes; then the rest."""

    def setUp(self):
        Car.setUp(self)
        self.asked, self.answer = [], {'audio want music driver': 'yes music', 'audio want music auto': 'yes music'}

        def ask(line):
            self.asked.append(line)
            if line in self.answer:
                self.later.append(self.answer[line])
        self.later = []
        self.e.ask = ask

    def run_for(self, s):
        for _i in range(int(round(s * 10))):
            Car.run_for(self, 0.1)
            while self.later:
                self.e.on_share(self.later.pop(0))

    def test_play_stop(self):                                    # one tick later than without a launcher
        self.test_asks_first()

    def test_asks_first(self):
        self.answer = {}
        self.e.command('play\t0')
        self.run_for(3)
        self.assertEqual((self.st()[1], self.snd.sent, self.asked), ('wait', [], ['audio want music driver']))
        self.e.on_share('yes music')
        self.run_for(0.8)
        self.assertEqual((self.st()[1], self.snd.sent[:2]), ('play', ['base 0x10 0', 'main 1']))
        self.e.command('pause')
        self.run_for(1)
        self.e.command('resume')
        self.e.command('next')
        self.run_for(1)
        self.assertEqual(self.asked, ['audio want music driver'])
        self.e.command('stop')
        self.run_for(0.3)
        self.assertEqual((self.snd.sent[-1], self.asked[1:]), ('main 0', ['audio done music end']))

    def test_no_answer(self):
        self.answer = {}
        self.e.command('play\t0')
        self.run_for(5)
        self.assertEqual(self.st()[1], 'wait')
        self.run_for(2)
        self.assertEqual(self.st()[1], 'play')

    def test_not_wanted_any_more(self):
        self.answer = {}
        self.e.command('play\t0')
        self.run_for(0.5)
        self.e.command('stop')
        self.run_for(0.2)
        self.assertEqual(self.asked, ['audio want music driver', 'audio done music end'])
        self.e.on_share('yes music')                             # it was on its way
        self.run_for(0.2)
        self.assertEqual((self.asked[2:], self.snd.sent), (['audio done music end'], []))

    def test_somebody_speaks(self):
        self.answer = {'audio want music driver': 'no music voice'}
        self.e.command('play\t0')
        self.run_for(3)
        self.assertEqual(self.st()[1], 'wait')
        self.assertTrue(2 <= len(self.asked) <= 4, self.asked)
        self.answer = {'audio want music driver': 'yes music'}
        self.run_for(3)
        self.assertEqual(self.st()[1], 'play')

    def test_seek_key(self):
        self.e.on_share('key next 1')                            # nothing of ours is on
        self.assertEqual((self.st()[1], self.asked), ('stop', []))
        self.go()
        at = self.e.at
        self.e.on_share('key next 1')
        self.e.on_share('key next 0')
        self.run_for(1)
        self.assertEqual((self.e.at, self.st()[1]), (at + 1, 'play'))
        self.e.on_share('key prev 1')
        self.e.on_share('key prev 0')
        self.run_for(1)
        self.assertEqual((self.e.at, self.st()[1]), (at, 'play'))
        self.e.on_share('hold')                                  # somebody speaks: the next song waits for the end
        self.e.on_share('key next 1')
        self.run_for(1)
        self.assertEqual((self.e.at, self.e.share_held), (at + 1, True))
        self.e.on_share('go')
        self.e.on_share('stop music carplay')
        self.e.on_share('key prev 1')
        self.e.on_share('key nonsense 1')
        self.e.on_share('key')
        self.assertEqual((self.e.at, self.st()[1]), (at + 1, 'stop'))

    def test_hold_and_go(self):
        self.go()
        self.e.on_share('hold')
        self.run_for(0.1)
        at = self.e.track.at
        self.assertEqual(self.pull(3), self.e.quiet['ac3'][0])
        self.assertNotIn('audio held', self.asked)               # what was written before is still heard
        self.run_for(0.5)
        self.assertEqual(self.asked[-1], 'audio held')
        self.src.ev = [('mix', 0x2A, 1)]
        self.run_for(3)
        self.assertEqual(self.pull(20), self.e.quiet['ac3'][0])
        self.assertEqual((self.e.track.at, self.outs[0].stopped), (at, False))
        n = self.snd.sent.count('main 1')
        self.src.ev = [('mix', 0x2A, 0)]
        self.run_for(0.1)
        self.e.on_share('go')
        self.run_for(2)
        self.assertEqual(self.snd.sent.count('main 1'), n + 1)   # once, though both "go" and the car's log ask for it
        self.pull(20)
        self.assertGreater(self.e.track.at, at)
        self.e.on_share('hold')                                  # the closing line comes after "go"
        self.src.ev = [('mix', 0x01, 1)]
        self.run_for(1)
        self.e.on_share('go')
        self.src.ev = [('mix', 0x01, 0)]
        self.run_for(2)
        self.assertEqual(self.snd.sent.count('main 1'), n + 2)
        self.assertEqual(self.asked.count('audio held'), 2)

    def test_stop_gives_back_first(self):
        self.go()
        self.pull(30)
        self.snd.deaf = True                                     # cp_snd's answer takes its time
        self.e.on_share('stop music carplay')
        self.run_for(0.3)
        self.assertEqual((self.st()[1], self.st()[8], self.snd.sent[-1], self.outs[0].stopped), ('stop', 'app', 'main 0', True))
        self.assertNotIn('audio done music taken', self.asked)
        self.e.on_snd('ok main 0x10 0')
        self.run_for(0.1)
        self.assertEqual(self.asked[-1], 'audio done music taken')
        self.assertGreater(float(self.st()[3]), 0.3)
        self.assertEqual(self.e.snapshot()[3], 'stop')           # the driver replaced it: also at the next start
        self.snd.deaf = False
        self.go()                                                # and back
        self.assertEqual((self.st()[1], self.asked[-1]), ('play', 'audio want music driver'))

    def test_quick_driver(self):
        self.go()
        self.e.on_share('stop music carplay')
        self.e.command('play\t1')                                # before we have let go
        self.run_for(1.5)
        self.assertEqual(self.asked[-2:], ['audio done music taken', 'audio want music driver'])
        self.assertEqual(self.st()[1], 'play')
        self.assertEqual([x for x in self.snd.sent if x.startswith('main')][-2:], ['main 0', 'main 1'])

    def test_no_word_from_cp_snd(self):
        self.go()
        self.snd.deaf = True
        self.e.command('stop')
        self.run_for(0.9)
        self.assertNotIn('audio done music end', self.asked)
        self.run_for(0.4)
        self.assertIn('audio done music end', self.asked)

    def test_driver_chose_says_car(self):
        self.go()
        self.src.ev = [('main', 0xB0, 0)]
        self.run_for(1.5)
        self.assertEqual((self.asked[-1], self.st()[8]), ('audio done music car', 'other'))

    def test_source_of_the_app_before(self):
        """Its "main 0" can be read after ours was taken: not the driver's choice."""
        self.snd.src = None
        self.e.command('play\t0')
        self.run_for(0.3)
        self.src.ev = [('main', 0xB0, 0), ('main', 0x61, 0)]
        self.run_for(1)
        self.assertEqual((self.st()[1], self.e.base), ('play', (0xB0, 0)))
        self.assertIn('base 0xb0 0', self.snd.sent)
        self.src.ev = [('main', 0x10, 0)]                        # after ours it is
        self.run_for(0.2)
        self.assertEqual((self.st()[1], self.st()[8]), ('stop', 'other'))

    def start_again(self):
        self.go()
        x = self.e.snapshot()
        e = self.e
        self.tearDown()
        self.setUp()
        del e
        k = dict(queue=[list(q) for q in self.e.queue], order=[0, 1, 2], routes={'ac3': 'flag', 'dts': 'flag'}, shuffle=0, repeat=0, own=3,
                 at=0, secs=0.5, state=x[3])
        self.e.queue = []
        self.e.restore(k, True)

    def test_going_on_asks_at_once(self):
        self.start_again()
        self.run_for(0.2)
        self.assertEqual((self.asked, self.snd.sent[:1]), (['audio want music auto'], ['query']))
        self.src.ev = [('main', 0x10, 0)]
        self.run_for(5)
        self.assertEqual(self.st()[1], 'play')
        self.assertEqual(self.asked, ['audio want music auto'])

    def test_refused_at_the_start(self):
        self.start_again()
        self.answer = {'audio want music auto': 'no music busy'}
        self.src.ev = [('main', 0x10, 0)]
        self.run_for(6)
        self.assertEqual((self.st()[1], self.st()[8]), ('stop', 'app'))
        self.assertNotIn('main 1', self.snd.sent)
        self.assertIsNone(self.e.snapshot())                     # another try at the next start
        self.assertEqual(self.asked, ['audio want music auto'])

    def test_driver_while_asking_by_itself(self):
        self.start_again()
        self.answer = {'audio want music driver': 'yes music'}
        self.src.ev = [('main', 0x10, 0)]
        self.run_for(0.3)
        self.e.command('play\t1')
        self.run_for(0.2)
        self.assertEqual(self.e.grant, 'asked')                  # the answer to "auto" is still on its way
        self.e.on_share('no music busy')
        self.run_for(0.1)
        self.e.on_snd('last 0x10')
        self.run_for(3)
        self.assertEqual((self.st()[1], self.asked[-1]), ('play', 'audio want music driver'))

    def test_disc_at_the_start(self):
        self.start_again()
        self.src.ev = [('main', 0x20, 0)]
        self.run_for(6)
        self.assertEqual((self.st()[1], self.asked), ('stop', ['audio want music auto', 'audio done music end']))

    def test_another_app_while_the_car_is_off(self):
        self.go()
        self.src.ev = [('power', 0, 0)]
        self.run_for(1)
        self.e.on_share('stop music carplay')
        self.run_for(0.5)
        self.assertEqual((self.st()[1], self.asked[-1]), ('stop', 'audio done music taken'))

    def test_player_fails(self):
        self.go()
        for _i in range(3):
            self.e.ended(self.outs[-1], 'busy')
            self.run_for(0.3)
        self.run_for(1.5)
        self.assertEqual((self.st()[8], self.asked[-1]), ('device', 'audio done music device'))


class Kept(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.k = sr_keep.Keep(self.d)
        self.q = sr_keep.queue_bytes([['/a b.ac3', 'T\u00eft', 'A', 'B'], ['/c.dts', '', '', '']], [1, 0], {'ac3': 'flag', 'dts': None}, 0, 1)

    def tearDown(self):
        shutil.rmtree(self.d)

    def test_place(self):
        self.assertIsNone(self.k.load())
        for i in range(5):
            self.k.write((self.q, i % 2, 10.0 * i, 'play'))
        g = sr_keep.Keep(self.d).load()
        self.assertEqual((g['at'], g['secs'], g['state'], g['order'], g['repeat']), (0, 40.0, 'play', [1, 0], 1))
        self.assertEqual((g['queue'][0][1], g['routes']), ('T\u00eft', {'ac3': 'flag', 'dts': None}))
        p = os.path.join(self.d, sr_keep.PLACE)
        b = rd(p)
        self.assertEqual(len(b), 1024)
        for cut in (0, 7, 20, 300, 511):                         # the power went while the newest record was written
            for junk in (b'\0', b'\n', b'7'):
                i = 512 * (5 % 2)
                with open(p, 'wb') as f:
                    f.write(b[:i + cut] + junk * (512 - cut) + b[i + 512:])
                r = sr_keep.Keep(self.d).load()
                self.assertIn((r['at'], r['secs']), ((1, 30.0), (0, 40.0)))
        with open(p, 'wb') as f:
            f.write(b)
        # another list: it goes into the other file; cut anywhere, the old one counts
        q2 = self.q.replace(b'T\xc3\xaft', b'Two')
        k = sr_keep.Keep(self.d)
        k.load()
        k.write((q2, 1, 3.0, 'play'))
        g = sr_keep.Keep(self.d).load()
        self.assertEqual((g['queue'][0][1], g['at'], g['secs']), ('Two', 1, 3.0))
        new = [x for x in k.lists if b'Two' in rd(x)][0]
        for left in (b'', q2[:50]):
            with open(new, 'wb') as f:
                f.write(left)
            g = sr_keep.Keep(self.d).load()
            self.assertEqual((g['queue'][0][1], g['secs'], g['state']), ('T\u00eft', 40.0, 'play'))
        for x in k.lists:
            with open(x, 'ab') as f:
                f.write(b'x')
        self.assertIsNone(sr_keep.Keep(self.d).load())

    def test_card(self):
        said, log = [], []
        c = sr_keep.Card(self.k, said.append, log.append)
        t = 100.0
        c.job(None, t)
        c.job((self.q, 0, 1.0, 'play'), t)
        c.job((self.q, 0, 1.1, 'play'), t + 0.1)
        self.assertEqual(said, ['rw'])
        c.answer('rw-ok', t + 0.2)
        self.assertEqual((said, self.k.n), (['rw', 'ro'], 1))
        for i in range(600):                                     # a minute: every 10 s
            c.job((self.q, 0, i / 10.0, 'play'), t + 0.2 + i / 10.0)
            if said[-1] == 'rw':
                c.answer('rw-ok', t + 0.2 + i / 10.0)
        self.assertEqual(self.k.n, 6)
        c.job((self.q, 1, 0.0, 'play'), t + 62.5)                # the next song: soon
        c.answer('rw-fail read-only', t + 62.6)
        for i in range(290):
            c.job((self.q, 1, 0.0, 'pause'), t + 62.7 + i / 10.0)
        self.assertEqual((said[-1], len(log)), ('rw', 1))
        c.job((self.q, 1, 0.0, 'pause'), t + 95)
        c.answer('rw-ok', t + 95)
        n = len(said)
        for i in range(900):                                     # paused: written once
            c.job((self.q, 1, 0.0, 'pause'), t + 96 + i)
        self.assertEqual((len(said), sr_keep.Keep(self.d).load()['state']), (n, 'pause'))
        c.answer('rw-ok', t + 2000)                              # nobody asked: given back
        self.assertEqual(said[-1], 'ro')


    def test_taste(self):
        t = sr_keep.Taste(self.d)
        for i in range(300):
            t.heard('/m/Surround/T\u00eft %d/%02d x.ac3' % (i % 3, i), False)
        t.passed('/m/Surround/T\u00eft 1/01 x.ac3')
        t.passed('/m/Surround/T\u00eft 1/01 x.ac3')
        t.never('/m/Surround/T\u00eft 2/01 x.ac3', True)
        t.heard('no folder', True)
        self.assertTrue(t.new)
        t.write()
        self.assertFalse(t.new)
        t = sr_keep.Taste(self.d)
        self.assertEqual((t.n, t.seq, len(t.songs), t.new), (1, 300, t.SONGS, False))
        self.assertEqual([t.albums['T\u00eft %d' .encode() % i][:4] for i in range(3)], [[100, 0, 298, 0], [100, 2, 299, 0], [100, 0, 300, 1]])
        t.heard('/m/Surround/T\u00eft 1/01 x.ac3', True)          # the driver's own choice
        self.assertEqual(t.albums['T\u00eft 1'.encode()][:4], [101, 1, 301, 0])
        t.write()
        new = os.path.join(self.d, t.FILES[t.n % 2])
        b = rd(new)
        for cut in (0, 1, 30, len(b) // 2, len(b) - 3):          # the power went while the newest was written: the one before it counts
            with open(new, 'wb') as f:
                f.write(b[:cut])
            self.assertEqual((sr_keep.Taste(self.d).n, sr_keep.Taste(self.d).seq), (1, 300))
        for i in range(2 * t.ALBUMS):                            # it does not grow for ever; "never" is not forgotten
            t.heard('/m/x%d/1.ac3' % i, True)
        self.assertEqual((len(t.albums), t.albums['T\u00eft 2'.encode()][3]), (t.ALBUMS, 1))
        # paused, and only the taste is new: it gets to the card
        said = []
        c = sr_keep.Card(self.k, said.append, lambda s: None, None, t)
        for i in range(300):
            c.job((self.q, 0, 1.0, 'pause'), 100.0 + i / 10.0)
            if said[-1] == 'rw':
                c.answer('rw-ok', 100.0 + i / 10.0)
        self.assertEqual((said, sr_keep.Taste(self.d).seq), (['rw', 'ro'], t.seq))

    def test_sound_log(self):
        now = [1.8e9]
        g = sr_keep.SoundLog(self.d, lambda: now[0])
        p = os.path.join(self.d, sr_keep.SOUND)
        g.add('the driver chose\nsource 0xb0')
        g.write()
        self.assertEqual((len(rd(p)), g.new), (g.SIZE, False))
        g = sr_keep.SoundLog(self.d, lambda: now[0])             # the next start of the car: the old lines stay
        for i in range(2000):
            g.add('line %d T\u00eft' % i)
            now[0] += 1
            self.assertLess(len(g.text), g.SIZE)
            if i == 3:
                g.write()
                self.assertIn(b'the driver chose source 0xb0\n', rd(p))
        g.add('x' * 5000)
        g.write()
        r = rd(p).rstrip().split(b'\n')
        self.assertEqual(len(rd(p)), g.SIZE)
        self.assertGreater(len(rd(p).rstrip()), g.SIZE // 2)
        self.assertEqual((len(r[-1]), r[-2][20:29]), (200, b'line 1999'))
        self.assertEqual(r[0][:2], b'20')
        # paused: the card is asked for only when there is something new, and not more often than every 10 s
        said = []
        c = sr_keep.Card(self.k, said.append, lambda s: None, g)
        c.job((self.q, 0, 1.0, 'pause'), 100.0)
        c.answer('rw-ok', 100.0)
        for i in range(600):
            c.job((self.q, 0, 1.0, 'pause'), 100.0 + i / 10.0)
        self.assertEqual(said, ['rw', 'ro'])
        for i in range(600):
            g.add('channel')
            c.job((self.q, 0, 1.0, 'pause'), 160.0 + i / 10.0)
            if said[-1] == 'rw':
                c.answer('rw-ok', 160.0 + i / 10.0)
        self.assertIn(said.count('rw'), (7, 8))


class CarTalk(unittest.TestCase):
    def test_event(self):
        e = sr_car.sound_event()                                 # as AppRadio::launchSettingSound builds it
        self.assertEqual(e[:4], (69, 25, 1, 221))
        self.assertEqual((len(e[4]), bytearray(e[4])[12]), (20, 1))
        self.assertEqual([sr_car.power_of(x) for x in ((3, 0x23, 0x0B), (0, 0, 0), (0, 2, 0), (1,), None)], ['on', 'off', 'on', '?', '?'])

    def test_power_lines(self):
        with tempfile.NamedTemporaryFile() as f:
            c = sd.CarLog(f.name)
            self.assertIsNone(c.start())
            a = b'Dec 11 18:19:13 localhost AppStandBy[352]:  High      :: NotifyFromUIStateManagerCommon ::'
            f.write(a + b' EVT_ACC_CHANGED => EVT_POWER_STATE_NORMAL_OFF / EVT_POWER_STATE_LOGIC_OFF\n' +
                    a + b'  EVT_POWER_STATE_NORMAL_ON / EVT_POWER_STATE_LOGIC_ON\n' +
                    a + b'  EVT_POWER_STATE_NORMAL_OFF / EVT_POWER_STATE_LOGIC_OFF\n' +
                    b'Dec 23 22:02:47 localhost UIStateManagerDaemon[402]:  High      :: OnHandleBackKey [1]\n' +
                    b'Dec 24 09:06:57 localhost AppHomeMenu[607]:  High      :: NotifyFromUIStateManagerGeneric :: EVT_REQUEST_PRE_FG (9:6:57)\n' +
                    b'Dec 24 09:06:57 localhost AppSettings[938]:  High      :: #### EVT_REQUEST_BG START display = 1\n' +
                    b'Dec 24 09:06:57 localhost AppSettings[938]:  High      :: #### EVT_REQUEST_BG END display = 1\n' +
                    b'Nov 23 13:47:57 localhost UIStateManagerDaemon[326]:  High      :: QAudioStateManager::MainAudioPathChange --> ucAvModeState[31], m_ucCurrentMicomAVMode[0], Mute[0] TIME[13:47:55.158]\n' +
                    b'Nov 23 13:48:20 localhost UIStateManagerDaemon[326]:  High      :: QAudioStateManager::MainAudioPathChange --> ucAvModeState[31], m_ucCurrentMicomAVMode[31], Mute[0] TIME[13:48:00.756]\n' +
                    b'Dec 24 07:35:43 localhost UIStateManagerDaemon[378]:  High      :: OnHandleVehicleVRCommand C[100]\n' +
                    b'Dec 11 18:19:37 localhost MMus[350]:  High      :: [00.750295] [350] MW to Micom(6) : 01 10 00 02 b0 00 \n')
            f.flush()
            self.assertEqual(c.poll(), [('power', 1, 0), ('power', 0, 0), ('back', 0, 0), ('left', 0, 0), ('same', '31', 0), ('chose', 100, 0), ('main', 0xB0, 0)])
            self.assertEqual(c.start(), (0xB0, 0))


APLAY = '''#!%s
import os, sys, time
f = open(os.environ['REC'], 'ab'); t = time.time(); n = 0
while True:
    d = os.read(0, 3840)
    if not d: break
    f.write(d); f.flush(); n += len(d)
    w = t + n / 192000.0 / 8 - time.time()       # eight times as fast as the real one
    if w > 0: time.sleep(w)
'''
SND = '''
import sys
for l in iter(sys.stdin.readline, ''):
    if l.startswith('main'): print('ok main 0x%s 0' % ('61' if l.split()[1] == '1' else '10')); sys.stdout.flush()
    open(sys.argv[1], 'a').write(l)
open(sys.argv[1], 'a').write('END\\n')
'''


@unittest.skipUnless(FF, 'no ffmpeg')
class Process(unittest.TestCase):
    def test_whole(self):
        d = tempfile.mkdtemp(dir='/tmp')
        try:
            with open(d + '/aplay', 'w') as f:
                f.write(APLAY % sys.executable)
            os.chmod(d + '/aplay', stat.S_IRWXU)
            with open(d + '/snd.py', 'w') as f:
                f.write(SND)
            with open(d + '/car.log', 'w') as f:
                f.write('x MMus[1]: y MW to Micom(6) : 01 10 00 02 10 00\n')
            env = dict(os.environ, PATH=d + ':' + os.environ['PATH'], REC=d + '/rec', G80_SURROUND_SOCK=d + '/s',
                       G80_SURROUND_SND='%s %s/snd.py %s/snd.log' % (sys.executable, d, d),
                       G80_SURROUND_CARLOG=d + '/car.log', G80_APP_DIR=D)
            p = subprocess.Popen([sys.executable, D + '/surroundd.py'], env=env, stderr=subprocess.PIPE)
            for _i in range(100):
                if os.path.exists(d + '/s'):
                    break
                time.sleep(0.05)
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.connect(d + '/s')
            s.sendall(('routes\tac3=raw\nadd\t%s/check.ac3\tT\u00eft\tA\tB\nlist\nplay\t0\n' % DATA).encode('utf-8'))
            s.settimeout(10)
            got = b''
            while got.count(b'st\tstop') < 2 and (b'st\tplay' not in got or b'st\tstop' not in got.split(b'st\tplay')[-1]):
                got += s.recv(65536)
            self.assertIn('qi\t0\t%s/check.ac3\tT\u00eft\tA\tB\n' % DATA, got.decode('utf-8'))
            p.terminate()
            err = p.communicate(timeout=10)[1].decode()
            self.assertEqual(p.returncode, 0, err)
            time.sleep(0.2)
            log = rd(d + '/snd.log').decode().split('\n')
            self.assertEqual(log[0:2], ['base 0x10 0', 'main 1'])
            self.assertIn('main 0', log)
            self.assertIn('END', log)
            # what reached "S/PDIF", decoded: the six speakers in their order
            raw = subprocess.run([FF, '-v', 'error', '-f', 's16le', '-ar', '48000', '-ac', '2', '-i', d + '/rec', '-f', 'null', '-'],
                                 stderr=subprocess.PIPE).stderr
            self.assertEqual(raw, b'')
            rec = rd(d + '/rec')
            self.assertEqual(len(rec) % 6144, 0)
            es = b''
            for i in range(0, len(rec), 6144):
                self.assertEqual(rec[i:i + 6], b'\x72\xf8\x1f\x4e\x01\x00')
                es += b''.join(rec[j + 1:j + 2] + rec[j:j + 1] for j in range(i + 8, i + 8 + 1792, 2))
            whole = rd(DATA + '/check.ac3')
            self.assertEqual(es[-len(whole):], whole)
            self.assertGreaterEqual(len(es) - len(whole), 12 * 1792)     # the lead-in of coded silence
        finally:
            shutil.rmtree(d)


@unittest.skipUnless(FF, 'no ffmpeg')
class Restart(unittest.TestCase):
    """The power goes while music plays (SIGKILL); the next start goes on by itself."""

    def test_whole(self):
        d = tempfile.mkdtemp(dir='/tmp')
        try:
            for n, t in (('aplay', APLAY % sys.executable), ('snd.py', SND.replace("    open(sys", """    if l.startswith('query'): print('last 0x10'); sys.stdout.flush()
    open(sys""", 1)), ('car.py', "import sys\nfor l in iter(sys.stdin.readline, ''): print('power on'); sys.stdout.flush()\n"),
                         ('car.log', 'x MMus[1]: y MW to Micom(6) : 01 10 00 02 10 00\n')):
                with open(os.path.join(d, n), 'w') as f:
                    f.write(t)
            os.chmod(d + '/aplay', stat.S_IRWXU)
            os.mkdir(d + '/data')
            song = d + '/long.ac3'
            with open(song, 'wb') as f:
                f.write(rd(DATA + '/check.ac3') * 40)
            env = dict(os.environ, PATH=d + ':' + os.environ['PATH'], REC=d + '/rec', G80_SURROUND_SOCK=d + '/s', G80_DATA_DIR=d + '/data',
                       G80_SURROUND_SND='%s %s/snd.py %s/snd.log' % (sys.executable, d, d), G80_SURROUND_CAR='%s %s/car.py' % (sys.executable, d),
                       G80_SURROUND_CARLOG=d + '/car.log', G80_APP_DIR=D)

            def start(**more):
                p = subprocess.Popen([sys.executable, D + '/surroundd.py'], env=dict(env, **more), stderr=subprocess.PIPE)
                for _i in range(100):
                    try:
                        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                        s.connect(d + '/s')
                        break
                    except OSError:
                        time.sleep(0.05)
                s.settimeout(15)
                return p, s

            def until(s, what):
                got = b''
                while what not in got:
                    got += s.recv(65536)
                return [x for x in got.decode().split('\n') if what.decode() in x][0].split('\t')
            p, s = start()
            s.sendall(('routes\tac3=raw\nadd\t%s\tT\tA\tB\nplay\t0\t100\n' % song).encode())
            until(s, b'st\tplay')
            for _i in range(100):
                if os.path.exists(d + '/data/resume.place') and sr_keep.Keep(d + '/data').load():
                    break
                time.sleep(0.05)
            p.kill()
            p.communicate()
            s.close()
            time.sleep(0.3)
            p, s = start()
            st = until(s, b'st\tplay')
            self.assertGreater(float(st[3]), 98.0)
            p.kill()
            p.communicate()
            s.close()
            time.sleep(0.3)
            p, s = start(G80_SERVICE_RUN='2')                    # after a crash: the place, but no music
            time.sleep(5)
            st = until(s, b'st\t')
            self.assertEqual(st[1], 'stop')
            self.assertGreater(float(st[3]), 98.0)
            p.terminate()
            err = p.communicate(timeout=10)[1].decode()
            self.assertEqual(p.returncode, 0, err)
            self.assertEqual(sr_keep.Keep(d + '/data').load()['state'], 'stop')
            t = rd(d + '/data/' + sr_keep.SOUND)                 # three starts, and what the sound did
            self.assertEqual((len(t), t.count(b' ready\n')), (32768, 3), t.rstrip().decode())
            self.assertIn(b'going on by itself: over source 0x10', t)
        finally:
            shutil.rmtree(d)


def side_by_side(module, parts):
    """The tests of a file in several processes: they mostly wait. With names or on a small computer as unittest does it."""
    names = [n for c in list(vars(module).values()) if isinstance(c, type) and issubclass(c, unittest.TestCase) and c.__module__ == module.__name__
             for n in parts(c)]
    if sys.argv[1:] or (os.cpu_count() or 1) < 8:
        unittest.main(module)
    ps = [(n, subprocess.Popen([sys.executable, '-W', 'ignore', module.__file__, n], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)) for n in names]
    bad = 0
    for n, p in ps:
        t = p.communicate()[0].decode('utf-8', 'replace')
        bad += p.returncode != 0
        print('%s: %s' % (n, t if p.returncode else t.strip().split('\n')[-3]))
    sys.exit(bad)


STORE = os.path.join(D, 'build/host/surround/surround-store')


class Names(unittest.TestCase):
    def test_bytes_come_through(self):
        """The unit's file names are not UTF-8: from the UI's line to the file and to the card's list, and back."""
        line = b'add\t/navi/Surround/Caf\xe9/01.ac3\tT\tA\tB'
        t = sd.text(line)
        self.assertEqual(sd.data(t), line)
        self.assertEqual(sr_store.raw(t), line)
        q = sr_keep.queue_bytes([t.split('\t')[1:]], [0], {}, 0, 0)
        self.assertEqual(sr_keep._b(sr_keep.parse_queue(q)['queue'][0][0]), b'/navi/Surround/Caf\xe9/01.ac3')


class Jukebox(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp()
        os.makedirs(self.d + '/usr/store/surround/.tmp-Half-1')
        self.card = self.d + '/card/Surround'
        for a in ('A', 'B', 'C'):
            os.makedirs('%s/%s' % (self.card, a))
            with open('%s/%s/01.ac3' % (self.card, a), 'wb') as f:
                f.write(b'x' * 900000)
        self.s = self.new()

    def tearDown(self):
        self.s.close()
        shutil.rmtree(self.d)

    def new(self, binary=STORE):
        return sr_store.Store(root=self.d + '/usr/store', binary=binary)

    def ask(self, a, added='1000000000'):
        self.assertTrue(self.s.command('store', [self.card + '/' + a, a, added, 'Rock', '1975', 'prog-rock,art-rock', '']))

    def run_all(self, secs=20, playing=False):
        end = time.time() + secs
        while (self.s.now or self.s.wait) and time.time() < end:
            self.s.job(playing)
            time.sleep(0.01)
        self.assertEqual((self.s.now, self.s.wait), (None, []))

    @unittest.skipUnless(os.path.exists(STORE), 'build.sh host first')
    def test_work(self):
        self.ask('A')
        self.ask('B')
        self.ask('A')                                            # asked for already
        self.ask('C')
        self.s.command('nostore', ['B'])
        self.assertEqual(self.s.lines()[1:], ['jw\tA\tC', 'js'])
        self.run_all()
        self.assertEqual(sorted(os.listdir(self.d + '/usr/store/surround')), ['A', 'C'])          # and the half one is gone
        self.assertEqual(self.s.lines()[1:], ['jw', 'js\tA\tC'])
        self.assertEqual([e for _n, e in self.s.ends], ['je\tstore\tA\t0', 'je\tstore\tC\t0'])
        self.assertEqual(int(os.stat(self.d + '/usr/store/surround/A').st_mtime), 1000000000)
        self.assertEqual(json.loads(rd(self.d + '/usr/store/surround/A/tags.json').decode()),
                         {'albums': {'A': {'genre': 'Rock', 'year': 1975, 'genres': ['prog-rock', 'art-rock']}}})
        self.ask('A')                                            # it is there
        self.assertEqual(self.s.wait, [])
        self.s.command('unstore', ['A'])
        self.s.command('unstore', ['B'])                         # it is not
        self.run_all()
        self.assertEqual(os.listdir(self.d + '/usr/store/surround'), ['C'])
        self.assertTrue(os.path.exists(self.card + '/A/01.ac3'))

    @unittest.skipUnless(os.path.exists(STORE), 'build.sh host first')
    def test_the_card_goes(self):
        self.ask('A')
        shutil.rmtree(self.card)
        self.run_all()
        self.assertEqual(self.s.ends[-1][1], 'je\tstore\tA\t-2')
        self.assertEqual(os.listdir(self.d + '/usr/store/surround'), [])

    @unittest.skipUnless(os.path.exists(STORE), 'build.sh host first')
    def test_the_service_ends(self):
        with open(self.card + '/A/02.ac3', 'wb') as f:
            f.write(b'x' * 60000000)
        self.ask('A')
        end = time.time() + 10
        while not self.s.done[0] and time.time() < end:
            self.s.job(True)
            time.sleep(0.01)
        p = self.s.p
        t = time.time()
        self.s.close()
        self.assertTrue(time.time() - t < 2.5)
        self.assertNotEqual(p.poll(), None)
        self.assertEqual(os.listdir(self.d + '/usr/store/surround'), [])

    def test_not_there(self):
        """No Jukebox folder of ours, or an old package without the program: no line of it on the screen."""
        for s in (self.new('/nowhere'), sr_store.Store(root=self.d + '/none/store', binary=STORE)):
            self.assertEqual(s.lines(), [])
            self.assertTrue(s.command('store', ['/x', 'x', '0', '', '0', '', '']))
            s.job(False)
            self.assertEqual(s.wait and s.wait[0][0], s.wait and 'clean')

    def test_where(self):
        roots = lambda: [self.card, self.d + '/usr/store/surround']      # noqa: E731
        os.makedirs(self.d + '/usr/store/surround/D')
        with open(self.d + '/usr/store/surround/D/01.ac3', 'wb') as f:
            f.write(b'x')
        self.assertEqual(sr_store.where(self.card + '/A/01.ac3', roots), self.card + '/A/01.ac3')
        self.assertEqual(sr_store.where(self.card + '/D/01.ac3', roots), self.d + '/usr/store/surround/D/01.ac3')
        self.assertEqual(sr_store.where('/usr_data/g80/store/surround/A/01.ac3', roots), self.card + '/A/01.ac3')
        self.assertEqual(sr_store.where('/x/N/01.ac3', roots), '/x/N/01.ac3')


if __name__ == '__main__':
    side_by_side(sys.modules['__main__'], lambda c: [c.__name__])
