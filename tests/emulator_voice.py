# -*- coding: utf-8 -*-
"""Emulator only (emulator_voice.sh): the car's own voice command over our music, with SiriusXM under it. The voice button is
a uinput key; what the driver then says is AppVR's own message to the real UISM (EVT_VR_COMMAND, app 15). Python 2.6."""
import fcntl
import os
import struct
import subprocess
import sys
import time

if len(sys.argv) > 1:                    # as the car's user, on its session bus: COMMAND VALUE
    import dbus
    import dbus.bus
    b = dbus.bus.BusConnection(os.environ['DBUS_SESSION_BUS_ADDRESS'])
    d = bytearray(0x224)                 # command at 20, length at 28, value at 32
    d[20:24] = struct.pack('<i', int(sys.argv[1]))
    d[28:32] = struct.pack('<i', 1)
    d[32] = int(sys.argv[2])
    ev = dbus.Struct((dbus.Int32(2004), dbus.Int32(15), dbus.Int32(1), dbus.Int32(0), dbus.ByteArray(bytes(d))), signature='iiiiay')
    b.call_blocking('com.lge.car.afw.app1', '/event', 'com.lge.car.afw.iface', 'ReceiveEvent', '(iiiiay)i', (ev, dbus.Int32(1)), timeout=5.0)
    sys.exit(0)

import emulator_guest as G  # noqa: E402
sys.path.insert(0, G.APP + '/lib/vendor')
import cp_music  # noqa: E402

SIRIUS, VOICE = 23, 59
fd = os.open('/dev/uinput', os.O_WRONLY)
fcntl.ioctl(fd, 0x40045564, 1)
for c in range(1, 256):
    fcntl.ioctl(fd, 0x40045565, c)
os.write(fd, struct.pack('80sHHHHi', 'LGE IVI MICOM Buttons (emulated)', 0x19, 0x016E, 2, 1, 0) + '\0' * 1024)
fcntl.ioctl(fd, 0x5501)
time.sleep(3)


def voice():
    for v in (1, 0):
        for e in ((1, VOICE, v), (0, 0, 0)):
            os.write(fd, struct.pack('llHHi', 0, 0, *e))
        time.sleep(0.1)
    time.sleep(3)


def says(command, value):
    k, env = cp_music.snd_command(script=os.path.abspath(__file__))
    k = list(k)
    k[-1] = k[-1].replace(' serve', ' %d %d' % (command, value))
    subprocess.call(k, env=env)


def main():
    song = [os.path.join(d, f) for d, _s, fs in os.walk('/navi/Surround') for f in fs if f.endswith('.ac3')][0]
    log = G.Log()
    voice()
    says(100, SIRIUS)
    if not G.check(G.until(lambda: log.mains()[-1:] == ['b0'], 10), 'SiriusXM is on', log.mains()):
        return
    time.sleep(3)
    v = G.Svc()
    v.send('routes\tac3=stereo\tdts=stereo', 'clear', *['add\t%s\tT\tA\tB' % song] * 8)

    def play():
        v.send('play\t0\t5')
        G.until(v.state('play'), 10)
        r = G.until(lambda: log.mains()[-1:] == ['61'], 10)
        time.sleep(4)
        return r
    G.check(play(), 'our music over it', log.mains())
    n = len(log.mains())
    voice()
    G.until(lambda: len(log.mains()) > n, 45)                    # nobody speaks: the command ends by itself
    time.sleep(3)
    G.check(v.status()[1] == 'play' and log.mains()[-1] == '61', 'a cancelled command: ours comes back', (log.mains()[n:], v.st[1], v.st[8]))
    for what, c, x in (('"SiriusXM" while it lies under us', 100, SIRIUS), ('a channel', 110, 3)):
        n = len(log.mains())
        voice()
        says(c, x)
        G.until(v.state('stop'), 10)
        time.sleep(4)
        G.check(v.status()[1] == 'stop' and v.st[8] == 'other' and log.mains()[-1] == 'b0', what + ': we let go',
                (log.mains()[n:], v.st[1], v.st[8]))
        G.check(play(), 'and play again when asked', log.mains()[n:])
    v.send('stop')
    G.check(G.until(lambda: log.mains()[-1] == 'b0', 10), 'stopped: SiriusXM again', log.mains())
    print(open('/tmp/sr.err').read()[-1500:])


G.run(main)
