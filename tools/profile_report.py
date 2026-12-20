"""Tables from the WIIPOUT3_PROFILE lines that a WII_PROFILE=1 build logs (tools/profile.sh)."""
import re
import sys
from pathlib import Path

# The order of enum ProfileSlot in src/wii/profile.h; the music worker, missed vsyncs and the primitive count follow.
SLOTS = ("game", "draw", "gp0", "gx_texture", "gx_copy", "gx_wait", "present", "picture", "link", "spu",
         "music_read", "sound_out", "reply", "host", "scene", "view", "idle", "worker", "missed")
GROUPS = {
    "Game update": ("game",),
    "Classic draw": ("draw",),
    "Scene copy and view": ("scene", "view"),
    "GX": ("gp0", "gx_texture", "gx_copy", "gx_wait", "present"),
    "Picture and link copies": ("picture", "link"),
    "SPU": ("spu", "sound_out"),
    "Music": ("music_read", "worker"),
    "Other": ("reply", "host"),
}
PAL_FIELD, NTSC_FIELD = 20000, 16683
LINE = re.compile(r"WIIPOUT3_PROFILE (\d+(?: \d+){%d})\s*$" % (len(SLOTS) + 1))


def read(path):
    """One (frame, {slot: us}, primitives) per picture of the race, and whether the race finished."""
    fields, finished = [], False
    for line in path.read_text(errors="replace").splitlines():
        match = LINE.search(line)
        if match:
            values = [int(v) for v in match[1].split()]
            fields.append((values[0], dict(zip(SLOTS, values[1:])), values[-1]))
        finished |= "WIIPOUT3_PROFILE finish" in line
    return fields, finished


def busy(field):
    return sum(us for slot, us in field[1].items() if slot not in ("idle", "missed"))


def group_us(fields, slots):
    return sum(f[1][s] for f in fields for s in slots) / len(fields)


def detail(name, fields):
    worst = sorted(fields, key=busy)[-max(1, len(fields) // 20):]
    peak = worst[-1]
    print(f"\n{name}: us per picture over {len(fields)} fields; slowest 5%; the slowest field (G frame {peak[0]})")
    total = group_us(fields, [s for s in SLOTS if s not in ("idle", "missed")])
    for group, slots in GROUPS.items():
        row = [group_us(part, slots) for part in (fields, worst, [peak])]
        print(f"  {group:24}{row[0]:8.0f} {100 * row[0] / total:5.1f}%{row[1]:8.0f}{row[2]:8.0f}")
        if len(slots) > 1:
            for slot in slots:
                row = [group_us(part, (slot,)) for part in (fields, worst, [peak])]
                print(f"    {slot:22}{row[0]:8.0f} {100 * row[0] / total:5.1f}%{row[1]:8.0f}{row[2]:8.0f}")


def main():
    runs, failed = [], False
    for path in map(Path, sys.argv[1:]):
        fields, finished = read(path) if path.exists() else ([], False)
        if not fields or not finished:
            print(f"{path.stem}: no finished race ({len(fields)} fields)")
            failed = True
        if fields:
            runs.append((path.stem, fields))
    runs.sort(key=lambda run: -sum(map(busy, run[1])) / len(run[1]))
    print(f"\n{'track':16}{'fields':>7}{'mean':>8}{'p50':>8}{'p95':>8}{'p99':>8}{'max':>8}{'>20.0ms':>9}{'>16.7ms':>9}{'prims':>7}{'missed':>7}")
    for name, fields in runs:
        times = sorted(map(busy, fields))
        n = len(times)
        at = [times[min(n - 1, n * p // 100)] for p in (50, 95, 99)]
        late = [100 * sum(t > limit for t in times) / n for limit in (PAL_FIELD, NTSC_FIELD)]
        print(f"{name:16}{n:7}{sum(times) / n:8.0f}{at[0]:8}{at[1]:8}{at[2]:8}{times[-1]:8}{late[0]:8.1f}%{late[1]:8.1f}%"
              f"{sum(f[2] for f in fields) / n:7.0f}"
              f"{sum(f[1]['missed'] for f in fields):7}")
    if runs:
        detail(*runs[0])
    return failed


if __name__ == "__main__":
    sys.exit(main())
