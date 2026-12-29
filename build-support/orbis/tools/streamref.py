#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Turn a probe's log into text that can be compared between two builds of the driver.

    streamref.py stream <log>    the command streams as submitted, with the buffers they call, one packet per
                                 line and without NOPs, then ACO's final shaders
    streamref.py info <log>      the fields of radeon_info

The log needs RADV_CONSOLE_DUMP_STREAMS=1 and RADV_DEBUG=asm, or RADV_DEBUG=info. A log without them is an error, so that
two empty results can never count as equal.
"""
import re
import sys

SUBMIT = re.compile(r"radv/console: submission (\d+)( calls 0x[0-9a-f]+)?: (\d+) dwords")
WORDS = re.compile(r"radv/console:   [0-9a-f]{4,}: ((?:[0-9a-f]{8} ?)+)")
FIELD = re.compile(r"^ +[a-z_0-9]+(?:\[\d+\])? = .*")


def packets(words):
    at = 0
    while at < len(words):
        kind = words[at] >> 30
        size = 1 if kind == 2 else 2 + ((words[at] >> 16) & 0x3FFF)
        if kind not in (2, 3) or at + size > len(words):
            sys.exit(f"streamref: dword {at} (0x{words[at]:08x}) does not start a packet")
        yield words[at:at + size]
        at += size


def streams(lines):
    found = []
    for line in lines:
        head, row = SUBMIT.search(line), WORDS.search(line)
        if head:
            found.append((f"submission {head[1]}{' calls' if head[2] else ''}", int(head[3]), []))
        elif row and found:
            found[-1][2].extend(int(w, 16) for w in row[1].split())
    for name, size, words in found:
        if len(words) != size:
            sys.exit(f"streamref: {name} has {len(words)} of {size} dwords")
        # Padding says nothing about the state.
        kept = [p for p in packets(words) if p[0] >> 30 == 3 and p[0] >> 8 & 0xFF != 0x10]
        yield f"{name}: {sum(map(len, kept))} dwords"
        for p in kept:
            yield "  " + " ".join(f"{w:08x}" for w in p)


def shaders(lines):
    inside = False
    for line in lines:
        if line.startswith("ACO shader stage:"):
            inside = True
        if inside and not line.startswith("MESA: ") and line.strip():
            yield line.rstrip()
        if line.strip() == "s_endpgm":
            inside = False


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in ("stream", "info"):
        sys.exit(__doc__)
    with open(sys.argv[2], encoding="utf-8", errors="replace") as f:
        lines = f.read().splitlines()
    if sys.argv[1] == "info":
        parts = [[line.rstrip() for line in lines if FIELD.match(line)]]
    else:
        parts = [list(streams(lines)), list(shaders(lines))]
    if not all(parts):
        sys.exit(f"streamref: nothing to compare in {sys.argv[2]}")
    for part in parts:
        print("\n".join(part))


main()
