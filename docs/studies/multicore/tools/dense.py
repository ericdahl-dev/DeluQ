#!/usr/bin/env python3
"""dense.py DEMO.XML OUT.XML [copies]: DEMO with its synths (and their playing clips) copied under other names, and reverb and delay up on them all.
A test load for the multi-core study: made from factory content, so its output never goes in the repo."""
import re, sys
src, out, copies = sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 3
t = open(src, encoding="utf-8").read()
def up(clip):  # reverb and delay on
    clip = re.sub(r"<reverbAmount>0x[0-9A-F]+<", "<reverbAmount>0x10000000<", clip)
    return re.sub(r"<delayFeedback>0x[0-9A-F]+<", "<delayFeedback>0x00000000<", clip)
head, rest = t.split("\t<instruments>\n", 1)
instruments, rest = rest.split("\t</instruments>\n", 1)
before, rest = rest.split("\t<sessionClips>\n", 1)
clips, tail = rest.split("\t</sessionClips>\n", 1)
sounds = re.findall(r"^\t\t<sound\n.*?^\t\t</sound>\n", instruments, re.S | re.M)
clip_list = re.findall(r"^\t\t<instrumentClip\n.*?^\t\t</instrumentClip>\n", clips, re.S | re.M)
assert len(sounds) == 4 and "".join(clip_list) == clips, (len(sounds), len(clip_list))
names = [re.search(r'presetName="([^"]+)"', s).group(1) for s in sounds]
new_sounds, new_clips = [], []
for c in clip_list:
    n = re.search(r'instrumentPresetName="([^"]+)"', c).group(1)
    c = up(c) if n in names else c
    new_clips.append(c)
    if n in names and 'isPlaying="1"' in c:
        for k in range(1, copies):
            new_clips.append(c.replace(f'instrumentPresetName="{n}"', f'instrumentPresetName="{n} C{k}"'))
for k in range(1, copies):
    for s, n in zip(sounds, names):
        new_sounds.append(s.replace(f'presetName="{n}"', f'presetName="{n} C{k}"'))
open(out, "w", encoding="utf-8").write(head + "\t<instruments>\n" + instruments + "".join(new_sounds) + "\t</instruments>\n" + before
    + "\t<sessionClips>\n" + "".join(new_clips) + "\t</sessionClips>\n" + tail)
print(names, len(clip_list), "->", len(new_clips))
