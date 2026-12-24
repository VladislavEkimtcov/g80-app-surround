"""On the unit, as root: a spoken direction: the channel opened for some seconds and closed. channel.py SECONDS [old]
As CarPlay gives one now, on the map's channel 0x00; old = as up to 1.7.1, on 0x2A."""
import os
import subprocess
import sys
import time
sys.path[:0] = ['/navi/g80apps/surround/lib/vendor']
import cp_music
import cp_snd
cmd, env = cp_music.snd_command(script=os.path.join(os.path.dirname(os.path.abspath(__file__)), 'old_snd.py') if sys.argv[2:] == ['old']
                               else cp_snd.__file__.replace('.pyc', '.py'))
p = subprocess.Popen(cmd, env=env, stdin=subprocess.PIPE)
p.stdin.write('say 1\n'); p.stdin.flush()
time.sleep(float(sys.argv[1]))
p.stdin.write('say 0\n'); p.stdin.flush()
time.sleep(0.5)
p.stdin.close()
p.wait()
