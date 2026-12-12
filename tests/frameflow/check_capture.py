import json
import sys
from frameflow import summarize

capture = json.load(sys.stdin)
assert capture["schema"] == 6
assert capture["dropped"] == 1
columns = capture["columns"]
assert len(columns) == len(set(columns))
assert columns[-5:] == ["pressUs", "invalidatedUs", "submittedUs", "dispatchedUs", "missedSlots"]
first, second = [dict(zip(columns, row, strict=True)) for row in capture["frames"]]
assert first["snapshotPixels"] == 1920 * 1080
assert first["queueDepth"] == 12
assert capture["gpuTimerQuery"]
assert first["gpuEventNs"] == 24000
assert second["gpuEventNs"] == 0
assert second["queueDepth"] == second["queueAgeUs"] == 0


summary = summarize(capture)
assert summary["gpuEventNs"] == {"count": 1, "mean": 24000, "p50": 24000, "p95": 24000, "p99": 24000, "max": 24000}
assert summary["queueDepth"]["max"] == 12
assert summary["selectionStagesUs"]["pressUs..invalidatedUs"]["count"] == 0
assert summarize({"columns": ["drawUs"], "frames": [[1], [2]]})["lateUs"]["count"] == 0
stamps = ["pressUs", "invalidatedUs", "submittedUs", "dispatchedUs", "eventStartUs", "endUs"]
timing = summarize({"columns": stamps, "frames": [[1, 5, 12, 14, 17, 25], [0, 0, 0, 0, 28, 30]]})
assert [stage["p95"] for stage in timing["selectionStagesUs"].values()] == [4, 7, 2, 3, 8]
