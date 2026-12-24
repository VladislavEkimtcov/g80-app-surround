#!/usr/bin/env python3
"""Cover Flow's pictures for the albums that are on a card already.

    flow_card.py CARD [sums.json]     CARD/Surround/*/flow.bin, where missing or of another cover (2 MB each)

They are made on the computer, copied, and read back from the card and compared after a sync. sums.json (album -> file -> SHA-256), when given, gets the new files.
The card is not ejected here: do that after the last check."""
import hashlib
import json
import os
import shutil
import sys
import tempfile

import surround_pack

SIZE = 'flow.bin'


def sha(p):
    h = hashlib.sha256()
    with open(p, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def main():
    root = os.path.join(sys.argv[1], 'Surround')
    names = sorted(n for n in os.listdir(root) if os.path.exists(os.path.join(root, n, 'cover.jpg')))
    with tempfile.TemporaryDirectory() as t:
        for i, n in enumerate(names):
            os.mkdir(os.path.join(t, str(i)))
            shutil.copyfile(os.path.join(root, n, 'cover.jpg'), os.path.join(t, str(i), 'cover.jpg'))
        surround_pack.flow([os.path.join(t, str(i)) for i in range(len(names))])
        want = {n: sha(os.path.join(t, str(i), SIZE)) for i, n in enumerate(names)}
        todo = [(i, n) for i, n in enumerate(names)
                if not os.path.exists(os.path.join(root, n, SIZE)) or sha(os.path.join(root, n, SIZE)) != want[n]]
        need = len(todo) * 2100000
        if shutil.disk_usage(root).free < need + 50000000:
            raise SystemExit('not enough room on the card: %d MB needed' % (need // 1000000))
        for i, n in todo:
            shutil.copyfile(os.path.join(t, str(i), SIZE), os.path.join(root, n, SIZE))
        os.sync()
        bad = [n for n in names if sha(os.path.join(root, n, SIZE)) != want[n]]
    if len(sys.argv) > 2 and not bad:
        with open(sys.argv[2]) as f:
            sums = json.load(f)
        for n in names:
            sums.setdefault(n, {})[SIZE] = want[n]
        with open(sys.argv[2] + '.new', 'w') as f:
            json.dump(sums, f)
        os.rename(sys.argv[2] + '.new', sys.argv[2])
    print('%d albums, %d written, %d wrong%s' % (len(names), len(todo), len(bad), ''.join('\n  ' + n for n in bad)))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
