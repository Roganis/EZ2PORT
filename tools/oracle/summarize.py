#!/usr/bin/env python3
"""One sheet over many oracle runs: for each run, the screens both sides
reached, the per-screen draw match and pixel difference from its report,
the judgement tally of the original (its trace) and of the port (its log).

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

    summarize.py RUN...          (names under $EZ2_ORACLE_RUNS, or dirs)
"""
import os
import re
import sys

RUNS = os.environ.get("EZ2_ORACLE_RUNS", "/path/to/ez2oracle")


def screens_of(frames_path):
    out = []
    ended = None
    if not os.path.exists(frames_path):
        return out, None
    with open(frames_path) as f:
        for line in f:
            w = line.split()
            if len(w) > 5 and w[0] == "S" and w[2] == "enter":
                out.append(w[4])
            elif line.startswith("# ended"):
                ended = line.split()[2]
    return out, ended


def port_tally(log_path):
    if not os.path.exists(log_path):
        return []
    tallies = []
    with open(log_path, errors="replace") as f:
        for line in f:
            m = re.match(r"\s*KOOL (\d+)\s+COOL (\d+)\s+GOOD (\d+)\s+MISS (\d+)", line)
            if m:
                tallies.append("KOOL %s COOL %s GOOD %s MISS %s" % m.groups())
            m = re.match(r"\s*presses landed ([-+0-9.]+) ms", line)
            if m:
                tallies.append("(%s ms)" % m.group(1))
    return tallies


def report_rows(report_path):
    rows = []
    if not os.path.exists(report_path):
        return rows
    with open(report_path) as f:
        text = f.read()
    m = re.search(r"## Per screen\n\n(.*?)\n\n", text, re.S)
    if not m:
        return rows
    for line in m.group(1).splitlines()[2:]:
        cells = [c.strip() for c in line.strip("|").split("|")]
        if len(cells) >= 6:
            rows.append(cells)
    return rows


def main(names):
    print("| run | original screens | port screens | orig judged | port judged |")
    print("|---|---|---|---|---|")
    details = []
    for n in names:
        d = n if os.path.isdir(n) else os.path.join(RUNS, n)
        so, eo = screens_of(os.path.join(d, "orig", "frames.txt"))
        sp, ep = screens_of(os.path.join(d, "port", "frames.txt"))
        tp = port_tally(os.path.join(d, "port", "ez2play.log"))
        to = ""
        tally_file = os.path.join(d, "orig", "tally.txt")
        if os.path.exists(tally_file):
            to = open(tally_file).read().strip().replace("\n", "; ")
        print("| %s | %s%s | %s%s | %s | %s |" % (
            os.path.basename(d), " > ".join(so), "" if eo else " (NOT ENDED)",
            " > ".join(sp), "" if ep else " (NOT ENDED)", to, " ".join(tp)))
        details.append((os.path.basename(d), report_rows(os.path.join(d, "report", "report.md"))))
    print()
    print("| run | screen | orig frames | port frames | draw match | pixel diff | off >16 |")
    print("|---|---|---|---|---|---|---|")
    for name, rows in details:
        for c in rows:
            print("| %s | %s | %s | %s | %s | %s | %s |" % (name, c[0], c[1], c[2], c[3], c[4], c[5]))


if __name__ == "__main__":
    main(sys.argv[1:])
