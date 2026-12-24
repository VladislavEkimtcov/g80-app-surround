# -*- coding: utf-8 -*-
"""Emulator only: xtap.py WINDOW [X Y]...: put a window on top and tap it (XTest). Python 2.6."""
import ctypes
import sys
import time
x, t = ctypes.CDLL('libX11.so.6'), ctypes.CDLL('libXtst.so.6')
x.XOpenDisplay.restype = ctypes.c_void_p
d = ctypes.c_void_p(x.XOpenDisplay(None))
w = ctypes.c_ulong(int(sys.argv[1], 0))
p = [int(v) for v in sys.argv[2:]]


def top():
    x.XRaiseWindow(d, w)
    x.XSync(d, 0)


top()
time.sleep(0.5)
for i in range(0, len(p), 2):
    top()
    t.XTestFakeMotionEvent(d, 0, p[i], p[i + 1], 0)
    t.XTestFakeButtonEvent(d, 1, 1, 0)
    x.XSync(d, 0)
    time.sleep(0.12)
    t.XTestFakeButtonEvent(d, 1, 0, 0)
    x.XSync(d, 0)
    time.sleep(1.5)
top()
