#!/usr/bin/env python3
"""Turn DVD-Video images of 5.1 music (DTS or AC-3, 48 kHz) into albums for the Surround app.

    surround_pack.py find  LIST.json              names, years, covers and song lengths (iTunes Search API) -> stdout
    surround_pack.py pack  LIST.json OUT [NAME..] OUT/<Artist> - <Album>/{NN Title.ac3, album.json, cover.jpg, thumb.jpg}
    surround_pack.py check OUT                    every song: whole frames, 48 kHz, 5.1, the length in album.json

LIST.json: [{"iso": PATH, "id": iTunes collection id or null, "artist", "album", "year", "genre", "titles": [...], "cover": FILE,
             "chapters": [first, last]}]   (chapters: one album of a disc that holds several)
With an id, names come from there; "titles" (one per chapter) override them. Everything is AC-3 at 448 kbit/s, the most
a DVD-Video may carry, so any car's amplifier that plays DVDs is made for it. AC-3 already on the disc is copied.
One encode per album, cut at frame borders: no gap and no click between songs. macOS or Linux, needs ffmpeg.
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import unicodedata
import urllib.parse
import urllib.request
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))
import dvdiso  # noqa: E402
import surroundd  # noqa: E402

KBPS = 448
FRAME = KBPS * 4


def get(url):
    return urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'Mozilla/5.0'}), timeout=30).read()


def store(cid):
    r = json.loads(get('https://itunes.apple.com/lookup?id=%d&entity=song&country=US' % cid))['results']
    c = [x for x in r if x['wrapperType'] == 'collection'][0]
    t = sorted([x for x in r if x['wrapperType'] == 'track'], key=lambda x: (x['discNumber'], x['trackNumber']))
    clean = lambda s: re.sub(r'\s*[\(\[][^)\]]*(remaster|version|edition|deluxe|expanded|feat\.)[^)\]]*[\)\]]', '', s, flags=re.I).strip()
    return {'artist': c['artistName'], 'album': clean(c['collectionName']), 'year': int(c['releaseDate'][:4]),
            'genre': c.get('primaryGenreName', ''), 'art': c['artworkUrl100'].replace('100x100', '600x600'),
            'tracks': [(clean(x['trackName']), x['trackTimeMillis'] / 1000.0) for x in t]}


def main_title(path, part=None):
    d = dvdiso.Disc(path)
    t = dict(max(d.titles, key=lambda t: sum(c['secs'] for c in t['chapters'])))
    if part:
        t['chapters'] = t['chapters'][part[0] - 1:part[1]]
    return d, t


def audio(data):
    """The first sound stream's payload in these DVD sectors: (kind, bytes)."""
    out, kind = [], None
    for s in range(0, len(data), 2048):
        p = s + 14 + (data[s + 13] & 7)
        while p + 9 < s + 2048 and data[p:p + 3] == b'\0\0\1':
            n = (data[p + 4] << 8 | data[p + 5]) + 6
            if data[p + 3] == 0xBD:
                q = p + 9 + data[p + 8]
                if data[q] in (0x80, 0x88):
                    kind = 'dts' if data[q] == 0x88 else 'ac3'
                    out.append(data[q + 4:p + n])
            p += n
    return kind, b''.join(out)


def safe(s):
    """A file name that is the same bytes on every system: ASCII only (the car's vfat mount and macOS differ on accents)."""
    s = unicodedata.normalize('NFKD', s.replace('ø', 'o').replace('Ø', 'O').replace('ß', 'ss').replace('\u2019', "'").replace('\u2010', '-'))
    s = s.encode('ascii', 'ignore').decode()
    return re.sub(r'\s+', ' ', re.sub(r'[\\/:*?"<>|\x00-\x1f]', '-', s)).strip(' .')[:80]


def names(a):
    m = store(a['id']) if a.get('id') else {'tracks': []}
    for k in ('artist', 'album', 'year', 'genre'):
        if a.get(k) is not None:
            m[k] = a[k]
    return m


def cover(src, out):
    for name, px in (('cover.jpg', 400), ('thumb.jpg', 80)):
        subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', src, '-vf',
                        "crop='min(iw,ih)':'min(iw,ih)',scale=%d:%d:flags=lanczos,format=yuvj420p" % (px, px), '-frames:v', '1', '-q:v', '3',
                        os.path.join(out, name)], check=True)
    flow([out])


def flow(folders):
    """<album>/flow.bin: the cover in the angles of Cover Flow, so that the car only copies pixels (sr_flow.h)."""
    exe = os.path.join(HERE, '..', 'build', 'host', 'surround', 'flowgen')
    if not os.path.exists(exe) or os.path.getmtime(exe) < os.path.getmtime(os.path.join(HERE, '..', 'sr_flow.c')):
        subprocess.run([os.path.join(HERE, '..', 'build.sh'), 'flowgen'], check=True)
    subprocess.run([exe] + folders, check=True, stdout=subprocess.DEVNULL)


def pack(a, root):
    m = names(a)
    disc, t = main_title(a['iso'], a.get('chapters'))
    n = len(t['chapters'])
    titles = a.get('titles') or [x[0] for x in m['tracks'][:n]]
    if len(titles) != n:
        raise SystemExit('%s: %d chapters, %d titles' % (a['iso'], n, len(titles)))
    out = os.path.join(root, safe('%s - %s' % (m['artist'], m['album'])))
    os.makedirs(out, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        es, ends, kind = os.path.join(tmp, 'in'), [], None
        with open(es, 'wb') as f:
            for c in t['chapters']:
                for d in disc.chapter_bytes(t, c):
                    k, b = audio(d)
                    kind = k or kind
                    f.write(b)
                ends.append(f.tell())
        with open(es, 'rb') as f:
            size = surroundd.SIZE[kind](f.read(16))
        enc = os.path.join(tmp, 'out.ac3')
        if kind == 'ac3':
            enc, frame = es, size
        else:
            frame = FRAME
            subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'dts', '-i', es, '-c:a', 'ac3', '-b:a', '%dk' % KBPS, '-ar', '48000',
                            '-channel_layout', '5.1(side)', '-f', 'ac3', enc], check=True)
        songs, at = [], 0
        with open(enc, 'rb') as f:
            for i, e in enumerate(ends):
                stop = int(round(e / float(size) * surroundd.SAMPLES[kind] / 1536.0)) if i + 1 < n else os.path.getsize(enc) // frame
                name = '%02d %s.ac3' % (i + 1, safe(titles[i]))
                f.seek(at * frame)
                with open(os.path.join(out, name), 'wb') as g:
                    g.write(f.read((stop - at) * frame))
                songs.append({'title': titles[i], 'file': name, 'secs': round((stop - at) * .032, 1)})
                at = stop
        art = a.get('cover')
        if m.get('art') and not art:
            art = os.path.join(tmp, 'art.jpg')
            with open(art, 'wb') as g:
                g.write(get(m['art']))
        if art:
            cover(art, out)
    with open(os.path.join(out, 'album.json'), 'w', encoding='utf-8') as g:
        json.dump({'artist': m['artist'], 'album': m['album'], 'year': m.get('year', 0), 'genre': m.get('genre', ''), 'tracks': songs},
                  g, ensure_ascii=False, indent=1)
    worst = max([abs(s['secs'] - x[1]) for s, x in zip(songs, m['tracks'])] or [0]) if not a.get('titles') else 0
    print('%s: %d songs, %.0f min, %.0f MB, largest difference from the published lengths %.0f s' % (
        os.path.basename(out), n, sum(s['secs'] for s in songs) / 60, sum(os.path.getsize(os.path.join(out, s['file'])) for s in songs) / 1e6,
        worst), flush=True)


def check(root):
    bad = songs = 0
    for d in sorted(os.listdir(root)):
        p = os.path.join(root, d)
        if d.startswith('.') or not os.path.isdir(p):
            continue
        with open(os.path.join(p, 'album.json'), encoding='utf-8') as f:
            j = json.load(f)
        for s in j['tracks']:
            songs += 1
            try:
                t = surroundd.Track(os.path.join(p, s['file']))
                while t.frame() is not None:
                    pass
                whole = os.path.getsize(t.f.name) == t.count * t.size
                t.close()
                lay = subprocess.run(['ffprobe', '-v', 'error', '-show_entries', 'stream=channel_layout,sample_rate', '-of', 'csv=p=0', t.f.name],
                                     stdout=subprocess.PIPE).stdout.decode().strip()
                if not whole or abs(t.secs - s['secs']) > .1 or not lay.startswith('48000,5.1'):
                    raise surroundd.BadFile('%s %.1f s %s' % (whole, t.secs, lay))
            except (OSError, surroundd.BadFile) as e:
                bad += 1
                print('BAD %s/%s: %s' % (d, s['file'], e))
        for c in ('cover.jpg', 'thumb.jpg', 'flow.bin'):
            if not os.path.exists(os.path.join(p, c)):
                print('no %s: %s' % (c, d))
    print('%d songs, %d bad' % (songs, bad))
    return bad


def main():
    if len(sys.argv) > 2 and sys.argv[1] == 'check':
        return 1 if check(sys.argv[2]) else 0
    if len(sys.argv) < 3 or sys.argv[1] not in ('find', 'pack'):
        sys.stderr.write(__doc__)
        return 2
    with open(sys.argv[2], encoding='utf-8') as f:
        todo = json.load(f)
    if sys.argv[1] == 'find':
        for a in todo:
            m, (_d, t) = names(a), main_title(a['iso'], a.get('chapters'))
            print('\n%s | %s | %s | %s | %d songs, %d chapters' % (m['artist'], m['album'], m.get('year'), m.get('genre'), len(m['tracks']), len(t['chapters'])))
            for i, c in enumerate(t['chapters']):
                x = m['tracks'][i] if i < len(m['tracks']) else ('-', 0)
                print('  %2d %6.1f %6.1f %s %s' % (i + 1, c['secs'], x[1], '  ' if abs(c['secs'] - x[1]) < 12 else '??', x[0]))
        return 0
    todo = [a for a in todo if not sys.argv[4:] or any(w in a['iso'] for w in sys.argv[4:])]
    with ThreadPoolExecutor(3) as ex:
        list(ex.map(lambda a: pack(a, sys.argv[3]), todo))
    return 0


if __name__ == '__main__':
    sys.exit(main())
