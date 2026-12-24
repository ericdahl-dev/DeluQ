#!/usr/bin/env python3
"""samples.py DEMO.XML OUT.XML [copies]: DEMO with its synths' clips stopped and its kit, playing, copied under other names: a song that is all samples.
Made from factory content, so its output never goes in the repo."""
import re, sys
t = open(sys.argv[1], encoding="utf-8").read(); copies = int(sys.argv[3]) if len(sys.argv) > 3 else 4
kit = re.search(r"^\t\t<kit\n.*?^\t\t</kit>\n", t, re.S | re.M).group(0)
name = re.search(r'presetName="([^"]+)"', kit).group(1)
t = t.replace(kit, kit + "".join(kit.replace(f'presetName="{name}"', f'presetName="{name} C{k}"') for k in range(1, copies)))
def clip(m):
    c = m.group(0); n = re.search(r'instrumentPresetName="([^"]+)"', c).group(1)
    if n != name: return c.replace('isPlaying="1"', 'isPlaying="0"')
    if 'isPlaying="1"' not in c: return c
    return c + "".join(c.replace(f'instrumentPresetName="{n}"', f'instrumentPresetName="{n} C{k}"') for k in range(1, copies))
t = re.sub(r"^\t\t<instrumentClip\n.*?^\t\t</instrumentClip>\n", clip, t, flags=re.S | re.M)
open(sys.argv[2], "w", encoding="utf-8").write(t)
