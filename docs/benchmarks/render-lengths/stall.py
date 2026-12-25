"""How long the engine's thread can be held up before a period is late, by the audio routine's own rules (as notes.py) with renders that take
time. The sound card takes 32 frames every 726 us; a period is late if it isn't written when its turn comes. Also what the ring holds as each render
starts, which is the engine's "fewest queued". Left out: the engine renders less at once when it reckons it has no time (sizeFor())"""
import sys
P = 32 / 44100 * 1e6
def size(free, whole):
    n = min(6 + 2 * (free - 6), 128) if free > 6 else free
    if whole: return min((free + (n - free + 16) // 32 * 32 + 3) & ~3, 128)
    return (n + 2) & ~3 if n >= 3 else n
def run(whole, fixed, frame, stall_at, stall, offset=0, seconds=0.06):
    """fixed + frame * n: a render of n frames, in us. offset: how far past a period's edge a song tick left the writing.
    Returns whether a period was late, and the fewest frames queued as a render started after the stall."""
    now, written, pend, fewest, held = 0.0, 128 + offset - 32, 0, 128, False
    taken = lambda t: 32 * int(t / P + 1e-9)
    def hold(t, d):  # work of d us from t, the stall in it if its time comes
        nonlocal held
        if not held and t + d >= stall_at: held = True; return max(t, stall_at) + stall + max(0, d - max(0, stall_at - t))
        return t + d
    late = False
    def put(t):  # what fits goes out; late if a period's turn came before it was all there
        nonlocal written, pend, late
        o = min(pend, taken(t) + 128 - written); written += o; pend -= o
    while now < seconds * 1e6:
        if taken(now) + 0 > written - 0: late = True; break
        put(now); free = taken(now) + 128 - written
        if pend or free <= 0:
            now = hold(now, (int(now / P + 1e-9) + 1) * P - now); continue
        if held: fewest = min(fewest, 128 - free)
        n = size(free, whole); now = hold(now, fixed + frame * n)
        if taken(now) > written: late = True; break
        pend = n
    return late, fewest
def least(whole, fixed, frame, offset):
    worst = 1e9
    for k in range(80):
        lo, hi, at = 0.0, 4000.0, 20 * P + k * P / 20
        while hi - lo > 2:
            m = (lo + hi) / 2
            if run(whole, fixed, frame, at, m, offset)[0]: hi = m
            else: lo = m
        worst = min(worst, hi)
    return worst
if __name__ == "__main__":
    print("song (a render's cost) | rule | held up this long at the worst moment, a period is late | fewest queued after 2000 us held up")
    for name, fixed, frame in (("DEMO", 48, 2.8), ("dense", 125, 6.4)):
        for whole in (False, True):
            ds = (0,) if whole else (0, 4, 8, 12, 16, 20, 24, 28)
            f = [run(whole, fixed, frame, 20 * P + k * P / 20, 2000, d)[1] for d in ds for k in range(80)]
            print(f"{name} ({fixed} us + {frame} us a frame) | {'whole periods' if whole else 'upstream'} | {min(least(whole, fixed, frame, d) for d in ds):.0f} us | {min(f)}")
