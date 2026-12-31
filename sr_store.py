# -*- coding: utf-8 -*-
"""Albums in the car's Jukebox (its internal disk), so that they play without being on the card: the work that waits, and the one program
that does it (sr_store.c). A folder there is one album, as on the card: <root>/<folder>/. Nothing here waits: job() is called from the service's
loop. The driver asks for each album; nothing is copied or removed by itself. Work that waits is forgotten when the car is switched off, and a copy
that was cut leaves nothing (the next start cleans up).

The factory's "Format Jukebox" and "Factory Reset" delete all of it: it is a copy, not a safe. Head unit Python 2.6; Python 3 for the tests.
"""
import json
import os
import subprocess
import sys
import threading

ROOT, ID = '/usr_data/g80/store', 'surround'
RESERVE = 2 * 1024 * 1024 * 1024         # g80_jukebox leaves so much free
BIN = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'bin', 'surround-store')
PY2 = str is bytes


def raw(s):
    """Text of the UI -> the bytes that name a file (surroundd.text)."""
    return s if PY2 else os.fsencode(s)


def text(b):
    return b if PY2 else os.fsdecode(b)


def where(path, roots):
    """The song's file: as the list has it, or the same song in another place: the album went to the Jukebox and off the card, or back."""
    if os.path.exists(path):
        return path
    for r in roots():
        p = os.path.join(r, *path.split('/')[-2:])
        if os.path.exists(p):
            return p
    return path


def tags_text(folder, genre, year, genres, vibes):
    """The tags.json that goes with the album: what the card's own said about it."""
    e = {}
    for k, v in (('genres', genres), ('vibes', vibes)):
        if v:
            e[k] = v.split(',')
    if genre:
        e['genre'] = genre
    if year.isdigit() and int(year):
        e['year'] = int(year)
    return e and json.dumps({'albums': {folder: e}}) or ''


class Store(object):
    def __init__(self, log=None, root=None, binary=None):
        self.root = os.path.join(root or os.environ.get('G80_JUKEBOX_ROOT') or ROOT, ID)
        self.bin = binary or os.environ.get('G80_SURROUND_STORE') or BIN
        self.log = log or (lambda s: None)
        # the installer makes /usr_data/g80, for us to write in
        self.usable = os.path.exists(self.bin) and os.path.isdir(os.path.dirname(os.path.dirname(self.root)))
        self.lock = threading.Lock()
        # (what, name, the program's other arguments); first what a power cut has left behind
        self.wait = os.path.isdir(self.root) and [('clean', '', ())] or []
        self.now, self.p, self.slow = None, None, None
        self.done = (0, 0)
        self.code = None
        self.gave_up = False
        self.ends = []                   # (number, line for the UIs)
        self.nends = 0
        self.names, self.free = [], 0
        self.look()

    def look(self):
        """What is there."""
        try:
            self.names = sorted([x for x in os.listdir(self.root) if x[:1] != '.' and os.path.isdir(os.path.join(self.root, x))])
        except (OSError, IOError):
            self.names = []
        d = self.root
        while d != '/' and not os.path.isdir(d):
            d = os.path.dirname(d)
        try:
            v = os.statvfs(d)
            self.free = max(0, v.f_bavail * v.f_frsize - RESERVE)
        except (OSError, AttributeError):
            self.free = 0

    # -- commands of the UI
    def command(self, c, a):
        """-> False when it is not one of ours."""
        if c == 'store' and len(a) == 7:
            folder, name, added = a[0], a[1], a[2]
            if self.usable and name not in self._waiting('store') and name not in self.names:
                self.wait.append(('store', name, (folder, name, added, tags_text(name, *a[3:]))))
        elif c == 'unstore' and len(a) == 1:
            if self.usable and a[0] in self.names and a[0] not in self._waiting('drop'):
                self.wait.append(('drop', a[0], (a[0],)))
        elif c == 'nostore' and len(a) == 1:
            self.wait = [w for w in self.wait if w[:2] != ('store', a[0])]
            if self.now is not None and self.now[:2] == ('store', a[0]):
                self._give_up()
        else:
            return False
        return True

    def _waiting(self, what):
        return [n for w, n, _a in self.wait + (self.now and [self.now] or []) if w == what]

    def _give_up(self):
        self.gave_up = True
        try:
            self.p.stdin.close()                                 # it takes its half copy away and says "r"
        except (IOError, OSError, AttributeError):
            pass

    # -- the program
    def _start(self, playing):
        what, name, args = self.now = self.wait.pop(0)
        self.done, self.code, self.gave_up, self.slow = (0, 0), None, False, None
        env = dict(os.environ, G80_JUKEBOX_ROOT=os.path.dirname(self.root))
        try:
            null = open(os.devnull, 'wb')
            try:
                self.p = subprocess.Popen([self.bin, what] + [raw(x) for x in args], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                          stderr=null, close_fds=True, env=env, cwd='/')
            finally:
                null.close()
        except (IOError, OSError):
            self.log('jukebox: %s' % sys.exc_info()[1])
            self.p = None
            return
        import fcntl
        for f in (self.p.stdin, self.p.stdout):                  # no other child may keep its stdin open (Python 2.6)
            fcntl.fcntl(f, fcntl.F_SETFD, fcntl.fcntl(f, fcntl.F_GETFD) | fcntl.FD_CLOEXEC)
        self.t = threading.Thread(target=self._read, args=(self.p,))
        self.t.daemon = True
        self.t.start()
        if what != 'clean':
            self.log('jukebox: %s %s' % (what, name))
        self._pace(playing)

    def _read(self, p):
        for line in iter(p.stdout.readline, b''):
            f = line.split()
            try:
                if f[:1] == [b'p'] and p is self.p:
                    self.done = (int(f[1]), int(f[2]))
                elif f[:1] == [b'r'] and p is self.p:
                    self.code = int(f[1])
            except (ValueError, IndexError):
                pass

    def _pace(self, playing):
        if playing != self.slow and not self.gave_up and self.now[0] == 'store':
            self.slow = playing
            try:
                self.p.stdin.write(playing and b's' or b'f')
                self.p.stdin.flush()
            except (IOError, OSError, ValueError):
                pass

    def job(self, playing):
        """playing: songs are being read from the card."""
        if not self.usable:
            return
        if self.now is None:
            if self.wait:
                self._start(playing)
            return
        if self.p is not None and self.p.poll() is None:
            self._pace(playing)
            return
        (what, name, _a), code = self.now, self.code
        if self.p is not None:
            if self.t.is_alive():
                return                                           # its last line is still on the way
            code = self.code
            for f in (self.p.stdin, self.p.stdout):
                try:
                    f.close()
                except (IOError, OSError):
                    pass
        self.now = self.p = None
        self.look()
        if what == 'clean':
            return
        code = -7 if code is None else code                      # G80_JB_EIO
        if self.gave_up and code:
            code = -5                                            # G80_JB_ECANCEL
        self.log('jukebox: %s %s: %s' % (what, name, code and 'error %d' % code or 'done'))
        self.nends += 1
        self.ends = (self.ends + [(self.nends, 'je\t%s\t%s\t%d' % (what, name, code))])[-8:]

    def lines(self):
        """The state, for a UI that has not heard it: what is at work, percent, room in MB; the albums that wait; the albums that are there."""
        if not self.usable:
            return []
        w = self.now is not None and self.now[0] != 'clean' and self.now or ('-', '-', ())
        return ['jb\t%s\t%s\t%d\t%d' % (w[0], w[1], self.done[1] and self.done[0] * 100 // self.done[1], self.free // 1000000),
                'jw' + ''.join(['\t' + n for x, n, _a in self.wait if x == 'store']),
                'js' + ''.join(['\t' + n for n in self.names])]

    def close(self, wait=1.0):
        """The service ends: at once, for the card is wanted back."""
        p, self.wait = self.p, []
        if p is None:
            return
        self._give_up()
        t = threading.Timer(wait, p.kill)
        t.start()
        p.wait()
        t.cancel()
