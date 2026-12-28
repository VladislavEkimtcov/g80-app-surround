# -*- coding: utf-8 -*-
"""What the player keeps on the card, so that the music goes on where it was when the car is started again.

    resume.list0/1  the list, its order, the routes: written only when they change, into the file that is not in use. Not
                    "new file, then rename": after a power cut the card's FAT had the new name with 0 bytes (emulator,
                    2026-12-23)
    resume.place    two records of 512 bytes, written in turn, in place: every 10 s while music plays, and when it is
                    paused, stopped or another song starts. The power may go at any moment: a record that was cut fails
                    its checksum, and the one before it counts. No file grows, so the card's file table is left alone

    sound_log.txt   what the sound did and why, newest at the end, over several starts of the car: the unit's own memory
                    forgets it when the power goes. A fixed size, written in place, together with the place

A record: number, checksum of the list it belongs to, place in the order, seconds, state. State 'play' in the newest one
means that the car was switched off with our music on. Head unit Python 2.6; Python 3 for the tests.
"""
import os
import sys
import threading
import time
import zlib

LISTS, PLACE, SOUND = ('resume.list0', 'resume.list1'), 'resume.place', 'sound_log.txt'
SLOT = 512


def _b(s):
    return s if isinstance(s, bytes) else s.encode('utf-8')


def _s(b):
    return b if str is bytes else b.decode('utf-8', 'replace')


def _crc(b):
    return zlib.crc32(b) & 0xFFFFFFFF


def queue_bytes(queue, order, routes, shuffle, repeat, own=None):
    """own: so many entries are the album's, the others the driver queued. 0.6.0 and older read the file, too, without that."""
    rows = ['surround-resume 1', 'routes\t%s\t%s' % (routes.get('ac3') or '-', routes.get('dts') or '-'),
            'mode\t%d\t%d\t%d' % (shuffle, repeat, len(queue) if own is None else own), 'order\t%s' % ' '.join(['%d' % i for i in order])]
    return b'\n'.join([_b(r) for r in rows] + [b'q\t' + b'\t'.join([_b(x) for x in q]) for q in queue]) + b'\nend\n'


def parse_queue(data):
    """-> dict, or None when it is damaged in any way."""
    r = data.split(b'\n')
    if len(r) < 6 or r[0] != b'surround-resume 1' or r[-2:] != [b'end', b'']:
        return None
    try:
        routes, mode, order = [x.split(b'\t') for x in r[1:4]]
        q = [[_s(y) for y in x.split(b'\t')[1:]] for x in r[4:-2]]
        o = [int(x) for x in order[1].split()]
        if sorted(o) != list(range(len(q))) or [x for x in q if len(x) != 4]:
            return None
        names = [_s(x) if x in (b'flag', b'raw', b'stereo') else None for x in routes[1:3]]
        return {'id': _crc(data), 'queue': q, 'order': o, 'routes': {'ac3': names[0], 'dts': names[1]},
                'shuffle': int(mode[1]), 'repeat': int(mode[2]) % 3,
                'own': min(max(0, int(mode[3])), len(q)) if len(mode) > 3 else len(q)}
    except (ValueError, IndexError):
        return None


def record(n, qid, at, secs, state):
    s = _b('SRP1 %d %d %d %.1f %s ' % (n, qid, at, secs, state))
    return (s + _b('%d' % _crc(s))).ljust(SLOT - 1) + b'\n'


def parse_places(data):
    """The whole records, the newest first: (n, qid, at, secs, state)."""
    out = []
    for i in (0, SLOT):
        s, _x, c = data[i:i + SLOT].rstrip().rpartition(b' ')
        try:
            if s[:5] == b'SRP1 ' and int(c) == _crc(s + b' '):
                p = s.split()
                out.append((int(p[1]), int(p[2]), int(p[3]), float(p[4]), _s(p[5])))
        except (ValueError, IndexError):
            pass
    return sorted(out, reverse=True)


def _read(path, most):
    try:
        f = open(path, 'rb')
        try:
            return f.read(most)
        finally:
            f.close()
    except (IOError, OSError):
        return b''


class Keep(object):
    """write(): called by the service while its card may be written."""

    def __init__(self, folder):
        self.folder = folder
        self.lists, self.p = [os.path.join(folder, x) for x in LISTS], os.path.join(folder, PLACE)
        self.n, self.qid, self.cur = 0, None, 0

    def load(self):
        """-> the saved list with 'at', 'secs', 'state', or None."""
        got = [parse_queue(_read(x, 4 * 1024 * 1024)) for x in self.lists]
        places = parse_places(_read(self.p, 2 * SLOT))
        if places:
            self.n = places[0][0]
        for _n, qid, at, secs, state in places:
            for i, g in enumerate(got):
                if g is not None and g['id'] == qid and -1 <= at < len(g['order']):
                    self.qid, self.cur = qid, i
                    g.update(at=at, secs=secs, state=state)
                    return g
        return None

    def write(self, snap):
        """snap: (queue bytes, place in the order, seconds, state)."""
        data, at, secs, state = snap
        qid, cur = _crc(data), self.cur
        if qid != self.qid:
            cur = 1 - cur
            f = open(self.lists[cur], 'wb')
            try:
                f.write(data)
                f.flush()
                os.fsync(f.fileno())
            finally:
                f.close()
        fd = os.open(self.p, os.O_RDWR | os.O_CREAT, 0o644)
        try:
            if os.fstat(fd).st_size != 2 * SLOT:
                os.ftruncate(fd, 0)
                os.write(fd, b'\n' * (2 * SLOT))
            os.lseek(fd, SLOT * ((self.n + 1) % 2), 0)
            os.write(fd, record(self.n + 1, qid, at, secs, state))
            os.fsync(fd)
        finally:
            os.close(fd)
        if qid != self.qid:
            d = os.open(self.folder, os.O_RDONLY)                # the names of new files
            try:
                os.fsync(d)
            except OSError:
                pass
            finally:
                os.close(d)
        self.n, self.qid, self.cur = self.n + 1, qid, cur        # from here on the other list is not needed


class SoundLog(object):
    """The last SIZE bytes of log lines, with the unit's clock."""
    SIZE = 32768
    LINE = 200

    def __init__(self, folder, clock=time.time):
        self.path, self.clock = os.path.join(folder, SOUND), clock
        self.lock = threading.Lock()
        self.text = _read(self.path, self.SIZE).strip(b'\0\n \r')
        self.text += self.text and b'\n'
        self.new = False

    def add(self, line):
        t = _b('%s %s' % (time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(self.clock())), line)).replace(b'\n', b' ')[:self.LINE]
        self.lock.acquire()
        try:
            s = self.text + t + b'\n'
            if len(s) >= self.SIZE:                              # a quarter goes at once, whole lines
                s = s[len(s) - self.SIZE * 3 // 4:].partition(b'\n')[2]
            self.text, self.new = s, True
        finally:
            self.lock.release()

    def write(self):
        self.lock.acquire()
        try:
            s, self.new = self.text, False
        finally:
            self.lock.release()
        fd = os.open(self.path, os.O_RDWR | os.O_CREAT, 0o644)
        try:
            os.write(fd, s.ljust(self.SIZE - 1, b' ') + b'\n')
            os.fsync(fd)
        finally:
            os.close(fd)


class Card(object):
    """The launcher lends the card for writing: "rw", "rw-ok", we write, "ro" (g80svc/1). Without a launcher (tests) it is
    simply written. Nothing here waits: job() is called from the service's loop."""
    EVERY_S = 10.0
    SOON_S = 2.0                         # after a change of the song or the state, but not for each of ten quick skips
    AGAIN_S = 30.0                       # after a refusal

    def __init__(self, keep, send, log, sound=None):
        self.keep, self.send, self.log, self.sound = keep, send, log, sound
        self.wrote = None                # what the card has: (qid source, at, state)
        self.at = self.no_before = -1e9
        self.asked = None
        self.snap = None
        self.bad = False

    def job(self, snap, now):
        """snap: Engine.snapshot() or None (nothing to keep)."""
        if snap is None:
            return
        self.snap = snap
        key = (snap[0], snap[1], snap[3])
        due = now - self.at >= (self.EVERY_S if key == self.wrote else self.SOON_S)
        if not due or now < self.no_before or (key == self.wrote and snap[3] != 'play' and not (self.sound and self.sound.new)):
            return
        if self.asked is not None and now - self.asked < 6.0:
            return
        self.asked = now
        if self.send is None:
            self.lent(now)
        else:
            self.send('rw')

    def answer(self, line, now):
        if line == 'rw-ok':
            if self.asked is not None:
                self.lent(now)
            else:
                self.send('ro')
        elif line[:7] == 'rw-fail':
            self.refused(line, now)

    def refused(self, why, now):
        self.asked, self.no_before = None, now + self.AGAIN_S
        if not self.bad:
            self.bad = True
            self.log('the place is not kept: %s' % why)

    def lent(self, now):
        s, self.asked = self.snap, None
        try:
            self.keep.write(s)
            self.wrote, self.at, self.bad = (s[0], s[1], s[3]), now, False
            if self.sound is not None and self.sound.new:
                self.sound.write()
        except (IOError, OSError):
            self.refused(str(sys.exc_info()[1]), now)
        if self.send is not None:
            self.send('ro')
