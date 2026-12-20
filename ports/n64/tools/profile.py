#!/usr/bin/env python3
"""Names corncob-profile.z64's samples from its ELF's symbols.

    ports/n64/tools/profile.py LOG ELF [N] [FUNCTION...]

LOG is the emulator's log of the profile ROM's run, ELF the ROM's ELF (ports/n64/build/corncob-profile.elf), and N64_INST
names the toolchain, for its nm. It prints the N functions the most samples were in, by the samples in each; then, for
each FUNCTION named (part of a name), the functions its samples' return addresses were in: for a function that calls
nothing, its callers.
"""
import bisect
import collections
import os
import subprocess
import sys

if len(sys.argv) < 3 or 'N64_INST' not in os.environ:
    sys.exit(__doc__)
log, elf = sys.argv[1], sys.argv[2]
top = int(sys.argv[3]) if len(sys.argv) > 3 else 60
wanted = sys.argv[4:]
nm = os.path.join(os.environ['N64_INST'], 'bin', 'mips64-elf-nm')
symbols = []
for line in subprocess.run([nm, '-n', '-C', elf], capture_output=True, text=True, check=True).stdout.splitlines():
    parts = line.split(' ', 2)
    if len(parts) == 3 and parts[1] in 'tTwW':
        symbols.append((int(parts[0], 16), parts[2]))
starts = [address for address, _ in symbols]


def name(address):
    index = bisect.bisect_right(starts, address) - 1
    return symbols[index][1] if index >= 0 else '?'


own = collections.Counter()
callers = collections.defaultdict(collections.Counter)
total = 0
with open(log, errors='replace') as lines:
    for line in lines:
        if not line.startswith('P '):
            continue
        _, address, caller, count = line.split()
        function = name(int(address, 16))
        own[function] += int(count)
        callers[function][name(int(caller, 16))] += int(count)
        total += int(count)
print(f'{total} samples')
for function, count in own.most_common(top):
    print(f'{100 * count / total:5.1f}% {count:6d}  {function[:140]}')
for part in wanted:
    for function in [function for function in own if part in function]:
        print(f'\n{function[:140]}: {own[function]} samples, by the function each return address is in')
        for caller, count in callers[function].most_common(15):
            print(f'  {100 * count / own[function]:5.1f}% {count:6d}  {caller[:140]}')
