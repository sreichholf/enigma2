import json
import sys

capture = json.load(sys.stdin)
assert capture["schema"] == 4
assert capture["dropped"] == 1
columns = capture["columns"]
assert len(columns) == len(set(columns))
first, second = [dict(zip(columns, row, strict=True)) for row in capture["frames"]]
assert first["snapshotPixels"] == 1920 * 1080
assert first["queueDepth"] == 12
assert second["queueDepth"] == second["queueAgeUs"] == 0
