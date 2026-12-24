"""cp_snd.py as CarPlay up to 1.7.1 had it: directions on 0x2A, and nobody sends the source again after them."""
import sys
sys.path[:0] = ['/navi/g80apps/surround/lib/vendor']
import cp_snd
cp_snd.SAY_CH = cp_snd.CHANNEL['say'] = 0x2A
sys.exit(cp_snd.serve())
