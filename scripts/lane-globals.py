#!/usr/bin/env python3
"""lane-globals.py <build folder> [--update]: every writable global a voice's render can reach, from the engine's object
files, against the list a person has looked at (docs/studies/multicore/lane-globals.txt). Fails on one that isn't in it:
upstream gave the voices something new to share (docs/studies/multicore.md, "The guard").

It follows the relocations: the engine is built with a section for each function and each variable, so what a function
refers to is in its section's relocations. From Voice::render() and what it calls through a virtual table or a pointer
(ROOTS), through every function referred to, stopping at those a shared-out voice never calls (CUTS: voice_lanes.cpp's
mayShareOut() and its wraps keep them away, and the overlap check would see one that wasn't). Needs readelf and c++filt.
"""
import glob, os, re, subprocess, sys
from collections import defaultdict

ROOTS = ["_ZN5Voice6renderEP24ModelStackWithSoundFlagsPiibbjbbi", "_ZN6FmCore6renderEPiiP10FmOpParamsiS0_i",
         "_ZN9EngineMkI6renderEPiiP10FmOpParamsiS0_i"]
# Functions a shared-out voice's render doesn't call, by the start of their name as c++filt gives it, and why.
CUTS = {
    "Voice::noteOff(": "a voice with a note-off to act on is refused",
    "Voice::renderPhysical(": "physical models aren't shared out", "PhysicalVoiceMemory::": "the same",
    "VoiceSample::": "sampled voices aren't shared out", "VoiceSamplePlaybackGuide::": "the same", "SampleControls::": "the same",
    "SampleHolder::": "the same", "SampleHolderForVoice::": "the same", "Sample::": "the same", "TimeStretcher::": "the same",
    "SampleLowLevelReader::": "the same", "SamplePlaybackGuide::": "the same", "Cluster::": "the same",
    "VoiceUnisonPartSource::getPitchAndSpeedParams(": "the same",
    "LivePitchShifter::": "live inputs aren't shared out", "LiveInputBuffer::": "the same",
    "AudioEngine::getOrCreateLiveInputBuffer(": "the same",
    "VoiceUnisonPartSource::unassign(": "only its DX7 part, whose DxEngine::dxVoiceUnassigned() is wrapped",
    "Source::ensureDxPatch(": "a sound without its patch isn't shared out",
    "GeneralMemoryAllocator::": "nothing shared out allocates", "allocMaxSpeed": "the same", "delugeDealloc": "the same",
    "freezeWithError": "a fault", "getDxEngine(": "made at the first DX7 note-on",
}

PER_THREAD = " [one for each thread]"

def tool(*args, text=None):
    return subprocess.run(args, input=text, capture_output=True, text=True, check=True).stdout

def main():
    build = sys.argv[1]
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    listing = os.path.join(here, "docs/studies/multicore/lane-globals.txt")
    objects = [o for d in ("HostedFirmware", "FirmwareAudioEngine", "FirmwareMemory")
               for o in glob.glob(f"{build}/unit/firmware/CMakeFiles/{d}.dir/**/*.o", recursive=True)]
    if not objects:
        sys.exit(f"lane-globals: no object files in {build}")
    refers = defaultdict(set)   # a section (by its symbol's name) -> the names it refers to
    writable, threads = set(), set()  # what is one for all, and what is one for each thread
    for start in range(0, len(objects), 200):
        out = tool("readelf", "-rW", "-SW", "-sW", *objects[start:start + 200])
        section, sections, unit = None, {}, ""
        aliases = {}
        pending, own, elsewhere = [], set(), set()
        def finish():
            for a, b in pending:
                b = aliases.get(b, b)
                # A name this file has one of for each thread is that one, whatever another file calls by the same name.
                refers[aliases.get(a, a)].add(b + PER_THREAD if b in own else b)
        for line in out.splitlines():
            if line.startswith("File: "):
                finish(); pending = []; sections = {}; aliases = {}; section = None; own = set(); elsewhere = set()
                unit = os.path.basename(line[6:].strip())
                continue
            m = re.match(r"\s*\[\s*(\d+)\] (\S+)\s+(\S+)\s+\S+\s+\S+\s+\S+\s+\S+\s+(\w*)\s", line)
            if m:
                sections[m[1]] = m[2]
                name = m[2]
                if "W" in m[4] and not re.match(r"\.(t?data|t?bss|init_array|fini_array|ctors|dtors)(\.|$)", name):
                    elsewhere.add(m[1])  # a section the engine names itself (PLACE_INTERNAL_FRUNK): by its symbols
                if re.match(r"\.t?(data|bss)(\.|$)", name) and ".rel.ro" not in name:
                    of = strip(name, unit)
                    if name.startswith(".t"):
                        threads.add(of); own.add(of)
                    else:
                        writable.add(of)
                continue
            m = re.match(r"Relocation section '\.rela?(\.\S+)'", line)
            if m:
                section = m[1]
                continue
            if section and re.match(r"^[0-9a-f]{8}\s+[0-9a-f]{8}\s+R_", line):
                f = line.split()
                if len(f) >= 5:
                    pending.append((strip(section), strip(f[4], unit)))
                continue
            m = re.match(r"\s*\d+: [0-9a-f]+\s+\S+ (FUNC|OBJECT|TLS)\s+(\w+)\s+\S+\s+(\S+) (\S+)", line)
            if m and m[3] in elsewhere and m[1] == "OBJECT":
                writable.add(m[4])
                continue
            if m and m[3] in sections:  # a symbol in a section of another name (a constructor's twin, a clone)
                target = strip(sections[m[3]], unit)
                if target != m[4]:
                    aliases[m[4]] = target
        finish()
    writable -= threads - {w for w in writable if any(w + PER_THREAD in r for r in refers.values())}
    names = sorted(set(refers) | {n for r in refers.values() for n in r})
    plain = dict(zip(names, tool("c++filt", text="\n".join(re.sub(r"\.(part|constprop|isra|cold|lto_priv)\b.*", "", n) for n in names)).splitlines()))
    plain.update({n: n for n in names if n.endswith(PER_THREAD)})
    seen, todo, used, via = set(), list(ROOTS), set(), {}
    missing = [r for r in ROOTS if r not in refers]
    if missing:
        sys.exit(f"lane-globals: not in the build, so the walk can't start: {missing}")
    while todo:
        n = todo.pop()
        if n in seen:
            continue
        seen.add(n)
        cut = next((c for c in CUTS if plain.get(n, n).startswith(c)), None)
        if cut:
            used.add(cut); continue
        for r in refers.get(n, ()):
            if r not in seen:
                via.setdefault(r, n); todo.append(r)
    found = sorted({plain.get(n, n) for n in seen if n in writable})
    if "--update" in sys.argv:
        old = read(listing)
        with open(listing, "w") as f:
            f.write(HEADER + "".join(f"{n}\t{old.get(n, 'NOT LOOKED AT')}\n" for n in found))
        print(f"lane-globals: {len(found)} written, {sum(1 for n in found if n not in old)} new: say what each is"); return
    known = read(listing)
    new = [n for n in found if n not in known or known[n].startswith("NOT LOOKED")]
    lanes = sum(1 for n in seen if n.endswith(PER_THREAD) or n in threads)
    print(f"lane-globals: {len(seen)} functions and variables reached; {lanes} variables are one for each thread; {len(found)} are "
          f"shared and writable, {len(new)} of them not looked at")
    for n in new:
        raw = next(k for k in seen if plain.get(k, k) == n)
        path = []
        while raw in via:
            raw = via[raw]; path.append(plain.get(raw, raw).split("(")[0])
        print(f"  NEW: {n}\n       reached by {' <- '.join(path)}")
    for c in CUTS:
        if c not in used: print(f"  (cut not needed: {c})")
    for n in known:
        if n not in found: print(f"  (gone: {n})")
    sys.exit(1 if new else 0)

HEADER = """# The writable globals a voice's render can reach (scripts/lane-globals.py), and why voices rendered at the same time may.
# What is one for each thread isn't here. "read": voices only read it, and nothing writes it while they render.
"""
def read(path):
    try:
        return dict(l.rstrip("\n").split("\t", 1) for l in open(path) if "\t" in l and not l.startswith("#"))
    except FileNotFoundError:
        return {}
def strip(name, unit=""):
    s = re.sub(r"^\.(text|rodata|t?data|t?bss)(\.(unlikely|hot|startup|exit))?\.?", "", name)
    return s or f"{unit}:{name}"
main()
