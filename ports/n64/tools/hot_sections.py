#!/usr/bin/env python3
"""Lists the functions corncob-profile.z64's samples were most in, for the link to put first: hot-sections.txt.

    ports/n64/tools/hot_sections.py LOG ELF MAP > ports/n64/hot-sections.txt

LOG is the emulator's log of the profile ROM's run, ELF that ROM's ELF (ports/n64/build/corncob-profile.elf), MAP its
link map (ports/n64/build/corncob-profile.map), and N64_INST names the toolchain, for its nm and c++filt. The VR4300's
instruction cache holds 16 KB, each address in one place, so code 16 KB apart competes for it. Each part of the frame
(the simulation, the scene, drawing, the cockpit) runs on its own, so each part's hottest functions go together, hottest
first, each that still fits within 16 KB with those before it: the code a part spends most of its time in then never
pushes itself out. A function counts at the size of its sections in the map (all those of its name: a file's own
functions can share a name with another file's), each up to the next 32 bytes, as the Makefile's -falign-functions=32
places them. The link takes each function by its section's name, so only functions with a section of their own in the
map (not, for one, the C library's memmove, memcpy and memset) are listed; and a list made from an older build only
leaves out functions whose names have changed.
"""
import bisect
import collections
import os
import subprocess
import sys

if len(sys.argv) != 4 or 'N64_INST' not in os.environ:
    sys.exit(__doc__)
log, elf, link_map = sys.argv[1], sys.argv[2], sys.argv[3]
tools = os.path.join(os.environ['N64_INST'], 'bin', 'mips64-elf-')
cache_size = 16 * 1024
alignment = 32  # the Makefile's -falign-functions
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


sections = {}
with open(link_map, errors='replace') as lines:
    lines = lines.read().splitlines()
for number, line in enumerate(lines):
    if line.startswith(' .text.'):
        fields = line.split()
        if len(fields) == 1 and number + 1 < len(lines):
            fields += lines[number + 1].split()
        if len(fields) >= 3 and fields[1].startswith('0x') and int(fields[1], 16):  # not one the link discarded
            sections[fields[0]] = sections.get(fields[0], 0) + -(-int(fields[2], 16) // alignment) * alignment


def part(name):
    """The part of the frame a function runs in, by its qualified name: 0 simulation, 1 scene, 2 drawing, 3 cockpit.

    The name, less "(anonymous namespace)", is cut at its first parenthesis, and what is left picks the part. So an
    instantiation whose template arguments hold a function's parameters, as std::visit's for frame_drawer::draw do, is
    cut within them, and counts as the simulation's unless what is left still names a part. Filing those visits with
    drawing, where they run, which lets in the simulation's functions they push out, measured slower with step 4's
    profile: 44.6 ms a frame over the airfield, against 43.0 as they are."""
    name = name.replace('(anonymous namespace)', '').split('(')[0]
    if any(key in name for key in ('rdp_backend', 'frame_drawer', 'rdpq', 'rspq')):
        return 2
    if any(key in name for key in ('instrument', 'recolour', 'graphics_draw', 'cockpit', 'overlay::')):
        return 3
    if any(key in name for key in ('corncob::graphics', 'corncob::resources', 'view_drawing')):
        return 1
    return 0


filled = collections.Counter()
chosen = collections.defaultdict(list)
for index, count in samples.most_common():
    if count < least_samples:
        break
    which = part(names[index])
    section = f'.text.{symbols[index][2]}'
    if section not in sections:
        continue
    size = sections[section]
    if filled[which] + size > cache_size:
        continue
    filled[which] += size
    chosen[which].append(symbols[index][2])
for which in range(4):
    for symbol in chosen[which]:
        print(f'.text.{symbol}')
