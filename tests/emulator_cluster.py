# -*- coding: utf-8 -*-
"""Emulator only (emulator_cluster.sh): the service that the launcher started plays songs from the card, and can0 is heard as the instrument
cluster hears it: the Jukebox input with track and time, the next song, then the car's own input again. Python 2.6, about 1 min."""
import os
import signal
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import emulator_guest as G  # noqa: E402
sys.path.insert(0, G.APP + '/lib/vendor')
import cp_can  # noqa: E402

check, until = G.check, G.until


class Service(G.Svc):
    """The launcher's own: it starts the service of every app on the card, and again when it dies."""

    def __init__(self):
        self.s, self.st, self.buf = None, [], ''
        until(self.connect, 30)


def service():
    return [p for p, c in G.procs(G.APP + '/lib/surroundd.py') if c.startswith('python')]


class Bus(object):
    """What the cluster is told: 0x114 as (seconds since the start, hex)."""

    def __init__(self):
        self.can, self.t0, self.all = cp_can.CanSocket('can0', [0x114]), time.time(), []

    def read(self):
        f = self.can.recv()
        while f is not None:
            self.all.append((time.time() - self.t0, ''.join(['%02X' % x for x in bytearray(f[1])])))
            f = self.can.recv()
        return [x for _t, x in self.all]

    def ours(self, n=0):
        return [x for x in self.read()[n:] if x.startswith('07')]

    def cars(self, n=0):
        return [x for x in self.read()[n:] if not x.startswith('07')]


def texts():
    f = open(G.LOG, 'rb')
    f.seek(log.at)
    d = f.read()
    f.close()
    return [x.split('04 e2 ', 1)[1][3:] for x in d.lower().split('\n') if 'mw to micom' in x and '04 e2 ' in x]


def main():
    global log
    songs = sorted([os.path.join('/navi/Surround/cluster', x) for x in os.listdir('/navi/Surround/cluster') if x.endswith('.ac3')])
    log, bus = G.Log(), Bus()
    v = Service()
    if not check(v.s is not None and len(service()) == 1, 'the launcher\'s service answers', service()):
        return
    v.send('qclear', 'clear', *['add\t%s\tA song with a very long title number %d\tSomebody\tB' % (x, i + 1) for i, x in enumerate(songs)])
    v.send('routes\tac3=stereo\tdts=stereo', 'play\t0\t20')
    check(until(v.state('play'), 10), 'plays', v.st)
    check(until(lambda: len(bus.ours()) > 4, 15), 'the cluster hears the Jukebox input, and its time runs', bus.ours()[:5])
    check(len(set(bus.ours())) > 3, 'each second another time')
    until(lambda: len(set(texts())) > 3, 40)                     # the log can lag half a minute here
    check(len(set(texts())) > 3, 'MICOM gets the title, and it moves', len(set(texts())))
    a = bus.ours()[-1]
    n = len(bus.all)
    v.send('next')
    check(until(lambda: v.status()[2] == '1' and v.status()[1] == 'play', 5), 'next song', v.st)
    time.sleep(3)
    check(len(bus.ours(n)) > 1 and bus.ours(n)[-1] != a, 'the cluster follows', (a, bus.ours(n)[-2:]))
    n = len(bus.all)
    v.send('stop')
    check(until(lambda: bus.cars(n), 8), 'stopped: the car\'s own input is on the cluster again', bus.cars(n)[:3])
    time.sleep(2)
    check(not bus.read()[-1].startswith('07'), 'and stays there', bus.read()[-2:])
    v.send('resume')
    check(until(v.state('play'), 10), 'plays again')
    n = len(bus.all)
    check(until(lambda: bus.ours(n), 10), 'the Jukebox input again', bus.ours(n)[:2])
    n = len(bus.all)
    os.kill(service()[0], signal.SIGKILL)
    check(until(lambda: bus.cars(n), 10), 'killed: the car\'s own input again', bus.cars(n)[:3])


if __name__ == '__main__':
    main()
    print('RESULT %d checks, %d failed' % (G.n[0], G.bad[0]))
    sys.exit(G.bad[0] and 1 or 0)
