#!/usr/bin/env python3
"""Lists the functions corncob-profile.z64's samples were most in, for the link to put first: hot-sections.txt.

    ports/n64/tools/hot_sections.py LOG ELF > ports/n64/hot-sections.txt

LOG is the emulator's log of the profile ROM's run, ELF that ROM's ELF (ports/n64/build/corncob-profile.elf), and N64_INST
names the toolchain, for its nm and c++filt. The VR4300's instruction cache holds 16 KB, each address in one place, so
code 16 KB apart competes for it. Each part of the frame (the simulation, the scene, drawing, the cockpit) runs on its
own, so each part's hottest functions go together, as many as fill the cache, hottest first: the code a part spends most
of its time in then never pushes itself out. The link takes each function by its section's name, so a list made from an
older build only leaves out functions whose names have changed.
"""
import bisect
import collections
import os
import subprocess
import sys

if len(sys.argv) != 3 or 'N64_INST' not in os.environ:
    sys.exit(__doc__)
log, elf = sys.argv[1], sys.argv[2]
tools = os.path.join(os.environ['N64_INST'], 'bin', 'mips64-elf-')
cache_size = 16 * 1024
least_samples = 20

symbols = []
for line in subprocess.run([tools + 'nm', '-n', '-S', elf], capture_output=True, text=True, check=True).stdout.splitlines():
    parts = line.split(' ', 3)
    if len(parts) == 4 and parts[2] in 'tTwW':
        symbols.append((int(parts[0], 16), int(parts[1], 16), parts[3]))
names = subprocess.run([tools + 'c++filt'], input='\n'.join(symbol for *_, symbol in symbols), capture_output=True, text=True,
                       check=True).stdout.splitlines()
starts = [address for address, *_ in symbols]
samples = collections.Counter()
with open(log, errors='replace') as lines:
    for line in lines:
        if line.startswith('P '):
            _, address, _, count = line.split()
            index = bisect.bisect_right(starts, int(address, 16)) - 1
            if index >= 0:
                samples[index] += int(count)


def part(name):
    """The part of the frame a function runs in, by its name: 0 simulation, 1 scene, 2 drawing, 3 cockpit."""
    if any(key in name for key in ('rdp_backend', 'frame_drawer', 'rdpq', 'rspq')):
        return 2
    if any(key in name for key in ('instrument', 'recolour', 'graphics_draw', 'cockpit', 'overlay::')):
        return 3
    if any(key in name for key in ('corncob::graphics', 'corncob::resources', 'view_drawing', 'memcpy', 'memmove', 'memset')):
        return 1
    return 0


filled = collections.Counter()
chosen = collections.defaultdict(list)
for index, count in samples.most_common():
    if count < least_samples:
        break
    which = part(names[index])
    if filled[which] >= cache_size:
        continue
    filled[which] += symbols[index][1]
    chosen[which].append(symbols[index][2])
for which in range(4):
    for symbol in chosen[which]:
        print(f'.text.{symbol}')
