"""Summarize native captures and GlesTestLab results without an Enigma2 runtime."""
from math import ceil


def distribution(values):
	ordered = sorted(values)
	summary = {"count": len(ordered)}
	if ordered:
		for percentile in (50, 95, 99):
			summary[f"p{percentile}"] = ordered[ceil(len(ordered) * percentile / 100) - 1]
		summary.update(max=ordered[-1], mean=sum(ordered) / len(ordered))
	return summary


def summarize(renderer):
	columns = renderer["columns"]
	frames = renderer["frames"]
	if len(set(columns)) != len(columns) or any(len(row) != len(columns) for row in frames):
		raise ValueError("Invalid renderer capture columns")
	series = {name: [row[i] for row in frames] for i, name in enumerate(columns)}
	result = {"frames": len(frames), "dropped": renderer.get("dropped", 0)}
	for name in ("drawUs", "swapUs", "intervalUs", "nativeWaitUs", "nativeSyncUs", "queueAgeUs", "queueDepth", "snapshotPixels", "uploadBytes"):
		result[name] = distribution(series.get(name, []))
	# Event-only counters must not acquire zero samples from ordinary frames.
	for name, mask in (("lateUs", "eventFrames"), ("damagePixels", "eventFrames"), ("lagPx", "selectionFrames"), ("pressToSwapUs", "pressToSwapUs"), ("gpuEventNs", "gpuEventNs"), ("finishUs", "finishUs"), ("sceneFinishUs", "sceneFinishUs"), ("gpuSceneNs", "gpuSceneNs"), ("gpuPresentNs", "gpuPresentNs")):
		result[name] = distribution(value for value, include in zip(series.get(name, []), series.get(mask, [])) if include)
	result["missedSlots"] = sum(series.get("missedSlots", []))
	result["selectionStagesUs"] = {}
	stamps = ("pressUs", "invalidatedUs", "submittedUs", "dispatchedUs", "eventStartUs", "endUs")
	for start, end in zip(stamps, stamps[1:]):
		pairs = zip(series.get(start, []), series.get(end, []), series.get("pressUs", []))
		result["selectionStagesUs"][f"{start}..{end}"] = distribution(b - a for a, b, press in pairs if press and a and b >= a)
	return result


if __name__ == "__main__":
	from argparse import ArgumentParser
	from json import dumps, load

	parser = ArgumentParser(description=__doc__)
	parser.add_argument("captures", nargs="+", help="Native or plugin JSON files, one result per run")
	results = []
	for path in parser.parse_args().captures:
		with open(path, encoding="utf-8") as source:
			capture = load(source)
		for run in capture.get("runs", [{"renderer": capture}]):
			results.append({"file": path, "page": run.get("page"), "status": run.get("status"), **summarize(run["renderer"])})
	print(dumps(results, indent=2))
