"""Median CPU microseconds per unit across TIME rounds, per renderer path.

Usage: timing.py DIR [LABEL=DIR ...]
With one directory it prints both paths. With several LABEL=DIR arguments it
prints the paths side by side per label, to compare revisions.
"""
import glob
import os
import statistics
import sys


def load(directory):
    result = {}
    for variant in ("preserved", "scene"):
        rounds = {}
        for path in sorted(glob.glob(os.path.join(directory, "time-%s-*.tsv" % variant))):
            with open(path) as f:
                for line in f:
                    _, name, _, median, _ = line.rstrip("\n").split("\t")
                    rounds.setdefault(name, []).append(float(median))
        result[variant] = {name: (statistics.median(v), min(v), max(v)) for name, v in rounds.items()}
    return result


def main(args):
    sets = []
    for arg in args:
        label, _, directory = arg.rpartition("=")
        sets.append((label or os.path.basename(arg.rstrip("/")), load(directory)))
    names = []
    for _, data in sets:
        for variant in data.values():
            for name in variant:
                if name not in names:
                    names.append(name)
    for variant in ("preserved", "scene"):
        print("== %s: CPU us per unit, median of rounds (min-max)" % variant)
        print("%-28s" % "scenario" + "".join("%24s" % label for label, _ in sets))
        for name in names:
            cells = []
            for _, data in sets:
                value = data[variant].get(name)
                cells.append("%24s" % ("%.1f (%.0f-%.0f)" % value if value else "-"))
            print("%-28s" % name + "".join(cells))


if __name__ == "__main__":
    main(sys.argv[1:])
