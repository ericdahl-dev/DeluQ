"""Render lengths and how late notes are heard, by the audio routine's own rules (audio_engine.cpp: routine(), getRenderSize()) on a ring whose room
comes 32 frames at a time. Every render is taken to be instant; the song ticks at random places. 44100 frames a second."""
import random, bisect
def size(free, whole, allowed):
    n = min(6 + 2 * (free - 6), 128) if free > 6 else free
    if whole: n = min(free + (n - free + 16) // 32 * 32, 128)
    if n > free and allowed < n: n = max(free, int(max(allowed, 0)))
    if whole: return min((free + (n - free) // 32 * 32 + 3) & ~3, 128)
    return (n + 2) & ~3 if n >= 3 else n
def renders(whole, load, periods, tick, seed=3):
    R = random.Random(seed); out = []; free = 32; pend = pos = 0; nxt = tick() if tick else 1 << 60
    for t in range(periods):
        k = 0
        while k < 2:
            o = min(pend, free); pend -= o; free -= o
            if pend or free <= 10 * k: break
            n = size(free, whole, (108 - free - 12.8 * load) / (.6 * load)); n = min(n, nxt - pos) if nxt > pos else n; ticks = nxt == pos
            if ticks: nxt += tick(); n = min(n, nxt - pos)
            out.append((t * 32, pos, n, 128 - free, ticks)); pos += n; pend = n; k += 1
        free += 32
    return out
R = random.Random(7)
print("whole periods | notes at once | mean render | song note heard after its place: mean, worst | live note heard after it is played: mean, 99 %, worst (ms)")
for whole in (False, True):
    r = renders(whole, .4, 200000, lambda: R.randint(1500, 6000)); T = [x[0] for x in r]
    for once in (False, True):
        song = [0 if once else r[i][2] for i in range(len(r)) if r[i][4]]
        live = []
        for _ in range(100000):
            a = R.uniform(0, 199000 * 32); i = bisect.bisect_right(T, a) + (0 if once else 1); live.append(T[i] - a + r[i][3])
        live.sort(); ms = lambda f: f / 44.1
        print(f"{'yes' if whole else 'no':13} | {'yes' if once else 'no':13} | {sum(x[2] for x in r)/len(r):11.1f} | {ms(sum(song)/len(song)):.2f}, {ms(max(song)):.2f} | {ms(sum(live)/len(live)):.2f}, {ms(live[int(.99*len(live))]):.2f}, {ms(live[-1]):.2f}")
