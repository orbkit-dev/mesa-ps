#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Keep and compare Vulkan CTS results by test name.

    ctsref.py record <cases> <run.qpa>... > <reference>    needs at least two runs
    ctsref.py compare <reference> <run.qpa>...

The reference has one line per test: its name and every verdict it gave, so a test that varies between
identical runs is marked by having more than one. A test with no verdict is "Missing", and the one a
killed run was inside is "Died". compare exits 1 when a test gives a bad verdict that is not in its line.
"""
import collections
import re
import sys

GOOD = {"Pass", "NotSupported", "QualityWarning", "CompatibilityWarning"}
VERDICT = re.compile(r'<Result StatusCode="(\w+)"')


def read_run(path):
    verdicts, current = {}, None
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith("#beginTestCaseResult"):
                current = line.split(None, 1)[1].strip()
                verdicts[current] = "Died"
            elif line.startswith("#endTestCaseResult"):
                current = None
            elif line.startswith("#terminateTestCaseResult"):
                if current:
                    verdicts[current] = line.split(None, 1)[1].strip() if " " in line else "Died"
                current = None
            elif current:
                found = VERDICT.search(line)
                if found:
                    verdicts[current] = found[1]
    if not verdicts:
        sys.exit(f"ctsref: no test results in {path}")
    return verdicts


def record(cases, paths):
    if len(paths) < 2:
        sys.exit("ctsref: one run cannot show which tests are unstable; give at least two")
    with open(cases, encoding="utf-8") as f:
        names = [line.strip() for line in f if line.strip()]
    runs = [read_run(p) for p in paths]
    unknown = sorted(set().union(*runs) - set(names))
    if unknown:
        sys.exit(f"ctsref: {len(unknown)} tests are not in {cases}, for example {unknown[0]}")
    print(f"# {len(paths)} runs")
    unstable = 0
    for name in names:
        seen = sorted({run.get(name, "Missing") for run in runs})
        unstable += len(seen) > 1
        print(name, "/".join(seen))
    print(f"ctsref: {len(names)} tests, {unstable} unstable", file=sys.stderr)


def compare(reference, paths):
    known = {}
    with open(reference, encoding="utf-8") as f:
        for line in f:
            if line.strip() and not line.startswith("#"):
                name, seen = line.split()
                known[name] = seen.split("/")
    if not known:
        sys.exit(f"ctsref: no tests in {reference}")
    worse = 0
    for path in paths:
        run = read_run(path)
        count = collections.Counter()
        for name, seen in known.items():
            verdict = run.get(name, "Missing")
            if verdict in seen:
                count["as before"] += 1
                continue
            kind = "better" if verdict in GOOD and not GOOD & set(seen) else "changed" if verdict in GOOD else "WORSE"
            count[kind] += 1
            print(f"{kind:8} {name}: {'/'.join(seen)} -> {verdict}")
        extra = len(set(run) - set(known))
        print(f"{path}: " + ", ".join(f"{n} {kind}" for kind, n in sorted(count.items())) +
              (f", {extra} not in the reference" if extra else ""))
        worse += count["WORSE"]
    return 1 if worse else 0


def main():
    if len(sys.argv) >= 4 and sys.argv[1] == "record":
        record(sys.argv[2], sys.argv[3:])
    elif len(sys.argv) >= 4 and sys.argv[1] == "compare":
        sys.exit(compare(sys.argv[2], sys.argv[3:]))
    else:
        sys.exit(__doc__)


main()
