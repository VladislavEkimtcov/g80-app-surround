"""Read an unencrypted DVD-Video image (.iso) without mounting it: titles, chapters, audio streams, sectors.

Only what a music disc needs: ISO 9660 directory, VTS_nn_0.IFO (audio attributes, the title's part table, program chains,
cell addresses). Few small reads, so it is quick over a network share. No copy protection is touched: a scrambled
sector raises an error.
"""
import os
import struct

SEC = 2048
CODING = {0: 'ac3', 2: 'mpeg1', 3: 'mpeg2', 4: 'lpcm', 6: 'dts'}


def _u16(b, o):
    return struct.unpack('>H', b[o:o + 2])[0]


def _u32(b, o):
    return struct.unpack('>I', b[o:o + 4])[0]


def _bcd(x):
    return (x >> 4) * 10 + (x & 15)


def _time(b):
    """dvd_time_t -> seconds."""
    fps = {1: 25.0, 3: 30000 / 1001.0}.get(b[3] >> 6, 30000 / 1001.0)
    return _bcd(b[0]) * 3600 + _bcd(b[1]) * 60 + _bcd(b[2]) + _bcd(b[3] & 0x3F) / fps


class Disc(object):
    def __init__(self, path):
        self.f = open(path, 'rb', buffering=0)
        self.path = path
        v = self.read(16, 1)
        if v[1:6] != b'CD001':
            raise ValueError('not an ISO 9660 image: %s' % path)
        self.files = {}
        self._walk(struct.unpack('<I', v[158:162])[0], struct.unpack('<I', v[166:170])[0], '')
        self.titles = []
        for n in range(1, 100):
            k = 'VIDEO_TS/VTS_%02d_0.IFO' % n
            if k not in self.files:
                break
            self._vts(n, k)

    def read(self, lba, n):
        out, want, off = [], n * SEC, lba * SEC
        while want:
            self.f.seek(off)
            b = self.f.read(min(want, 1 << 20))
            if not b:
                raise IOError('%s ends early at sector %d' % (os.path.basename(self.path), off // SEC))
            out.append(b)
            want -= len(b)
            off += len(b)
        return b''.join(out)

    def _walk(self, lba, size, pre):
        b = self.read(lba, (size + SEC - 1) // SEC)
        i = 0
        while i < size:
            n = b[i]
            if n == 0:
                i = (i // SEC + 1) * SEC
                continue
            e, z = struct.unpack('<I', b[i + 2:i + 6])[0], struct.unpack('<I', b[i + 10:i + 14])[0]
            nm = b[i + 33:i + 33 + b[i + 32]]
            if nm not in (b'\0', b'\1'):
                nm = nm.decode('latin1').split(';')[0].upper()
                if b[i + 25] & 2:
                    self._walk(e, z, pre + nm + '/')
                else:
                    self.files[pre + nm] = (e, z)
            i += n

    def _vts(self, n, key):
        lba, size = self.files[key]
        b = self.read(lba, (size + SEC - 1) // SEC)
        if b[:12] != b'DVDVIDEO-VTS':
            return
        audio = []
        for i in range(_u16(b, 0x202)):
            a = b[0x204 + 8 * i:0x20C + 8 * i]
            audio.append({'codec': CODING.get(a[0] >> 5, '?'), 'channels': (a[1] & 7) + 1,
                          'rate': 96000 if (a[1] >> 4) & 3 else 48000})
        vob = self.files.get('VIDEO_TS/VTS_%02d_1.VOB' % n)
        ptt, pgci = _u32(b, 0xC8) * SEC, _u32(b, 0xCC) * SEC
        pgcs = []
        for i in range(_u16(b, pgci)):
            pgcs.append(self._pgc(b, pgci + _u32(b, pgci + 8 + 8 * i + 4)))
        nt, end = _u16(b, ptt), _u32(b, ptt + 4) + 1
        starts = [_u32(b, ptt + 8 + 4 * i) for i in range(nt)] + [end]
        for t in range(nt):
            chapters = []
            for o in range(ptt + starts[t], ptt + starts[t + 1], 4):
                pgcn, pgn = _u16(b, o), _u16(b, o + 2)
                if 1 <= pgcn <= len(pgcs) and 1 <= pgn <= len(pgcs[pgcn - 1]):
                    chapters.append(pgcs[pgcn - 1][pgn - 1])
            if chapters and vob:
                self.titles.append({'vts': n, 'title': t + 1, 'audio': audio, 'vob': vob[0], 'chapters': chapters})

    def _pgc(self, b, o):
        """[{'secs': s, 'cells': [(first, last sector)]}] for each program."""
        npg, nc = b[o + 2], b[o + 3]
        pm, cp = _u16(b, o + 0xE6), _u16(b, o + 0xE8)
        first = [b[o + pm + i] for i in range(npg)] + [nc + 1]
        out = []
        for i in range(npg):
            secs, cells = 0.0, []
            for c in range(first[i], first[i + 1]):
                e = b[o + cp + 24 * (c - 1):o + cp + 24 * c]
                secs += _time(e[4:8])
                cells.append((_u32(e, 8), _u32(e, 20)))
            out.append({'secs': secs, 'cells': cells})
        return out

    def chapter_bytes(self, title, chapter, piece=1024):
        """The chapter's sectors (an MPEG program stream), piece by piece."""
        for a, z in chapter['cells']:
            at = a
            while at <= z:
                n = min(piece, z - at + 1)
                d = self.read(title['vob'] + at, n)
                for s in range(0, len(d), SEC):
                    if d[s:s + 4] == b'\0\0\1\xba' and d[s + 14:s + 17] == b'\0\0\1' and d[s + 17] in (0xBD, 0xC0, 0xE0) \
                            and d[s + 20] >> 4 & 3:
                        raise IOError('%s is copy protected' % self.path)
                yield d
                at += n
