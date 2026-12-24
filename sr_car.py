# -*- coding: utf-8 -*-
"""Two more things the player asks the car, over meego's session bus. One command per line on stdin; the end of stdin, or
two minutes without a command, ends it.

    sound    show the car's own Sound screen (surround sound, tone, position ...): the event that the factory's radio,
             DAB and Pandora apps send from their menus: EVT_KEY_SOFT_SETTINGS (69) to the UI manager, eAPP_SETTINGS_SOUND
             (221). BACK there returns to the app that was in front                               -> 'ok sound'
    power    is the car on? MICOM's last status, as CarPlay's service asks it: the unit also boots on the battery, when a
             door is opened                                                                       -> 'power on|off|?'

Nothing else is ever called. Head unit Python 2.6; Python 3 for the tests.
"""
import os
import select
import sys

_HERE = os.path.dirname(os.path.abspath(__file__))
for _p in (os.path.join(_HERE, 'vendor'), _HERE):
    if _p not in sys.path:
        sys.path.append(_p)
import cp_tp  # noqa: E402

APP_XMDATA, APP_UISM, DISPLAY_FRONT = 25, 1, 1           # we live in the frame of app 25 (the launcher's shell)
EVT_KEY_SOFT_SETTINGS, SETTINGS_SOUND = 69, 221
JOG = 12                                                 # APP_EVENT_DATA_BASE_T.sIsJogEnabled: the first row has the focus
IDLE_S = 120.0


def sound_event():
    data = bytearray(20)
    data[JOG] = 1
    return (EVT_KEY_SOFT_SETTINGS, APP_XMDATA, APP_UISM, SETTINGS_SOUND, bytes(data))


def power_of(raw):
    """3 bytes; ACC: byte 2 bit 0, ignition: byte 1 bit 1 (measured on the car, CarPlay docs/36)."""
    try:
        b = [int(x) & 0xFF for x in raw]
    except (TypeError, ValueError):
        return '?'
    return '?' if len(b) < 3 else 'on' if (b[2] & 1) or (b[1] & 2) else 'off'


def dbus_caller():
    import dbus
    import dbus.bus
    bus = dbus.bus.BusConnection(os.environ['DBUS_SESSION_BUS_ADDRESS'])

    def call(what):
        if what == 'sound':
            i, a, b, c, data = sound_event()
            ev = dbus.Struct((dbus.Int32(i), dbus.Int32(a), dbus.Int32(b), dbus.Int32(c), dbus.ByteArray(data)),
                             signature='iiiiay')
            bus.call_async('com.lge.car.afw.app1', '/event', 'com.lge.car.afw.iface', 'ReceiveEvent', '(iiiiay)i',
                           (ev, dbus.Int32(DISPLAY_FRONT)), None, None)
            bus.flush()
            return 'ok sound'
        return 'power ' + power_of(bus.call_blocking('com.lge.car.micom', '/SysInfo', 'com.lge.car.micom.sysinfo',
                                                     'LgeDBus_AskSysLastStatus', '', (), timeout=3.0))
    return call


def serve(call=None, idle=IDLE_S):
    def say(s):
        sys.stdout.write(s + '\n')
        sys.stdout.flush()
    try:
        call = call or dbus_caller()
    except Exception:
        say('error bus: %s' % str(sys.exc_info()[1]).replace('\n', ' ')[:120])
        return 2
    say('ok ready')
    buf = b''
    while select.select([0], [], [], idle)[0]:
        d = os.read(0, 4096)
        if not d:
            break
        lines = (buf + d).split(b'\n')
        buf = lines.pop()[:100]
        for x in lines:
            x = x.strip().decode('ascii', 'replace')
            if x not in ('sound', 'power'):
                say('refused %s' % x[:20])
                continue
            try:
                say(call(x))
            except Exception:
                say('power ?' if x == 'power' else 'error %s: %s' % (x, str(sys.exc_info()[1]).replace('\n', ' ')[:120]))
    return 0


def command():
    """(argv, env), as cp_music.snd_command: as meego also when we are root. None: no session bus yet."""
    addr = cp_tp.find_bus_address()
    if not cp_tp.safe_address(addr):
        return None
    python, me = sys.executable or 'python', os.path.abspath(__file__).replace('.pyc', '.py')
    if os.getuid() == 0:
        return ['su', 'meego', '-c', "DBUS_SESSION_BUS_ADDRESS='%s' exec %s %s" % (addr, python, me)], None
    return [python, me], dict(os.environ, DBUS_SESSION_BUS_ADDRESS=addr)


if __name__ == '__main__':
    sys.exit(serve())
