# Text regression cases, layout, capture parsing, PNG files and comparison.
# Nothing here needs enigma, so it can be checked on a PC.
from hashlib import sha256
from html import escape
from json import dump, load
from os import makedirs
from os.path import join
from struct import calcsize, pack, unpack_from
from zlib import compress, crc32, decompress

# Test aliases point at fonts installed with enigma2, independent of the skin.
FONTS = {
	"GTLSans": ("LiberationSans-Regular.ttf", 100),
	"GTLBold": ("LiberationSans-Bold.ttf", 100),
	"GTLScaled": ("LiberationSans-Regular.ttf", 90),
	"GTLDejaVu": ("DejaVuSans.ttf", 100),
	"GTLArabic": ("ae_AlMateen.ttf", 100),
	"GTLCJK": ("wqy-microhei.ttc", 100),
}
SWAP_ALIAS = "GTLSwap"
SKIN_FONT = "Regular"  # The skin's own font, with its replacement and fallback fonts.

FOREGROUND = "#00e8e8e8"
BACKGROUND = "#00203048"
SHEET_BACKGROUND = "#00101010"

ELLIPSIS_WIDTHS = (24, 40, 64, 96, 130, 170, 220, 280, 360, 460, 600)

# DVB EPG text uses U+E08A as its line break.
EPG_BREAK = ""
LONG_EPG = EPG_BREAK.join((
	"Spielfilm, Deutschland 2023, 118 Min.",
	"Regie: Maximilian Mustermann",
	"Mit: Anna Beispiel, Bernd Probe, Clara Muster, Dieter Platzhalter",
	"Eine Kommissarin ermittelt in einem Mordfall, der sie in ihre eigene Vergangenheit führt. "
	"Als ein zweiter Toter gefunden wird, gerät ihr Kollege unter Verdacht, und die Spuren führen "
	"zu einem alten Fall, den beide längst abgeschlossen glaubten. Währenddessen drängt die "
	"Staatsanwaltschaft auf schnelle Ergebnisse.",
	"Untertitel für Hörgeschädigte, Audiodeskription, HD",
))

# Strings for the ellipsis matrix: (key, text, font).
ELLIPSIS_TEXTS = (
	("latin", "Tatort: Der Tod ist unser ganzes Leben", "GTLSans"),
	("kerning", "AVAVA Wafflé Tŷ office ffi fl Toyota WAVE", "GTLSans"),
	("diacritics", "Ünïcödé — é ä ½ “quotes” ‘more’ € ✓", "GTLDejaVu"),
	("greek-cyrillic", "Ελληνικά κανάλια · Русский текст программы", "GTLDejaVu"),
	("arabic", "مسلسل الحب الأول - الحلقة ١٢", "GTLArabic"),
	("arabic-replacement", "نشرة الأخبار المسائية من الاستوديو", "GTLSans"),
	("hebrew", "חדשות הערב עם יונית לוי", "GTLDejaVu"),
	("mixed", "ZDF HD · الجزيرة 24 · News", "GTLSans"),
	("tab", "Name\tWert\tEinheit\tBemerkung", "GTLSans"),
	("escaped", "Name\\tWert \\n zweite Zeile", "GTLSans"),
	("newline", "Erste Zeile\nZweite Zeile ist deutlich länger", "GTLSans"),
	("epg-break", "Spielfilm, D 2023" + EPG_BREAK + "Regie: Max Mustermann" + EPG_BREAK + "Mit: Anna Beispiel", "GTLSans"),
	("other-breaks", "Teil eins\u0085Teil zwei Teil drei", "GTLSans"),
	("markup", "\\c00ff8800Orange \\c0000ff00grün \\C normal danach", "GTLSans"),
	("cjk", "中文频道 新闻联播 天气预报 体育新闻", "GTLCJK"),
	("long-epg", LONG_EPG, "GTLSans"),
	("single", "W", "GTLSans"),
	("spaces", "   Wort mit Leerzeichen   ", "GTLSans"),
	("skin-font", "Das Erste HD · Tagesschau · 20:00", SKIN_FONT),
)
ELLIPSIS_VARIANT_WIDTHS = (40, 130, 280, 460)
ELLIPSIS_VARIANTS = (
	("center", {"halign": "center"}),
	("right", {"halign": "right"}),
	("border", {"border": 2}),
	("marked", {"markedPos": 3}),
	("size18", {"size": 18}),
	("size40", {"size": 40}),
	("shadow", {"shadow": ("#00000000", (2, 2))}),
	("underline", {"underline": True}),
)

ATLAS_SIZES = (8, 9, 10, 11, 12, 13, 14, 16, 18, 20, 22, 24, 26, 28, 32, 36, 40, 48, 56, 64, 72, 96, 150)
ATLAS_TEXT = "Ag€ßÆ@#fi"
COLORS = ("#00e8e8e8", "#00ff3030", "#0030ff30", "#004080ff", "#00ffd000")
BORDER_SIZES = (12, 16, 20, 28, 40, 60)
BORDER_WIDTHS = (1, 2, 3, 5)
BORDER_TEXT = "Hamburg 24 °C ÄÖÜ áéí"
PARAGRAPH = ("Die Nachrichten des Tages mit Berichten aus dem In- und Ausland, dem Wetter und den "
	"Sportergebnissen. Anschließend folgt eine Reportage über den Alltag in einer Kleinstadt.")


def manyGlyphs():
	# More distinct glyphs than one wrapper's bordered glyph cache holds (512).
	ranges = ((0x21, 0x7E), (0xC0, 0x17F), (0x180, 0x24F), (0x250, 0x2AF), (0x391, 0x3C9), (0x400, 0x45F))
	return "".join(chr(code) for first, last in ranges for code in range(first, last + 1))


def case(caseId, text, font="GTLSans", size=24, width=300, height=None, **options):
	value = {
		"id": caseId,
		"text": text,
		"font": font,
		"size": size,
		"w": width,
		"h": height or (round(size * 1.5) + 6),
		"halign": "left",
		"valign": "center",
		"wrap": "noWrap",
		"border": 0,
		"borderColor": "#00000000",
		"fg": FOREGROUND,
		"bg": BACKGROUND,
		"shadow": None,
		"underline": False,
		"tabWidth": None,
		"markedPos": None,
		"cover": False,
	}
	value.update(options)
	return value


def ellipsisCases():
	cases = []
	for key, text, font in ELLIPSIS_TEXTS:
		for width in ELLIPSIS_WIDTHS:
			cases.append(case(f"ellipsis/{key}/w{width}", text, font, width=width, wrap="ellipsis"))
	for variant, options in ELLIPSIS_VARIANTS:
		for key, text, font in ELLIPSIS_TEXTS:
			for width in ELLIPSIS_VARIANT_WIDTHS:
				cases.append(case(f"ellipsis-{variant}/{key}/w{width}", text, font, width=width, wrap="ellipsis", **options))
	# Wrapping text with the ellipsis flag set: the flag removes the wrap.
	for width in (130, 280, 460):
		cases.append(case(f"ellipsis-paragraph/w{width}", PARAGRAPH, width=width, height=80, wrap="ellipsis", valign="top"))
	return cases


def atlasCases():
	cases = []
	for font in ("GTLSans", "GTLBold", "GTLScaled", "GTLDejaVu", SKIN_FONT):
		for size in ATLAS_SIZES:
			cases.append(case(f"atlas/{font}/s{size}", ATLAS_TEXT, font, size, width=max(60, size * 6)))
	for index, color in enumerate(COLORS):
		cases.append(case(f"atlas-color/{index}", "Farbe Ag€ 0123", "GTLSans", 28, width=260, fg=color))
	cases.append(case("atlas-color/light-bg", "Dunkel auf hell Ag€", "GTLSans", 28, width=300, fg="#00101010", bg="#00f0f0e0"))
	for size in (16, 24, 40):
		cases.append(case(f"atlas-shadow/s{size}", "Schatten Ag€", "GTLSans", size, width=size * 9, shadow=("#00000000", (2, 2))))
		cases.append(case(f"atlas-underline/s{size}", "Unterstrichen Ag€", "GTLSans", size, width=size * 11, underline=True))
	return cases


def borderCases():
	cases = []
	for size in BORDER_SIZES:
		for width in BORDER_WIDTHS:
			for index, (fg, border) in enumerate((("#00ffffff", "#00000000"), ("#00ffd000", "#00803000"))):
				cases.append(case(f"border/s{size}/b{width}/c{index}", BORDER_TEXT, "GTLSans", size, width=size * 13, border=width, borderColor=border, fg=fg))
		# The same glyphs without a border next to the bordered ones.
		cases.append(case(f"border/s{size}/plain", BORDER_TEXT, "GTLSans", size, width=size * 13))
	cases.append(case("border/arabic", "مسلسل الحب الأول - الحلقة ١٢", "GTLArabic", 28, width=420, border=2, halign="right"))
	cases.append(case("border/paragraph", PARAGRAPH, "GTLSans", 22, width=600, height=110, border=2, wrap="wrap", valign="top"))
	return cases


def evictionCases():
	glyphs = manyGlyphs()
	cases = [case("eviction/before", "Aa Bb Cc Ää Öö 0123", "GTLDejaVu", 22, width=260, border=2)]
	for part in range(0, len(glyphs), 160):
		cases.append(case(f"eviction/glyphs{part // 160}", glyphs[part:part + 160], "GTLDejaVu", 22, width=1800, height=72, border=2, wrap="wrap", valign="top"))
	cases.append(case("eviction/after", "Aa Bb Cc Ää Öö 0123", "GTLDejaVu", 22, width=260, border=2))
	cases.append(case("eviction/plain", glyphs[:300], "GTLDejaVu", 22, width=1800, height=110, wrap="wrap", valign="top"))
	return cases


def layoutCases():
	cases = []
	for halign in ("left", "center", "right", "block"):
		for valign in ("top", "center", "bottom"):
			cases.append(case(f"layout/{halign}-{valign}", PARAGRAPH, "GTLSans", 20, width=420, height=130, halign=halign, valign=valign, wrap="wrap"))
	cases.append(case("layout/overflow", PARAGRAPH + " " + PARAGRAPH, "GTLSans", 24, width=300, height=70, wrap="wrap", valign="top"))
	cases.append(case("layout/overflow-nowrap", PARAGRAPH, "GTLSans", 24, width=300))
	for tabWidth in (40, 120):
		cases.append(case(f"layout/tab{tabWidth}", "A\tB\tCC\tDDD\tE", "GTLSans", 22, width=520, tabWidth=tabWidth))
	cases.append(case("layout/newlines", "Zeile 1\nZeile 2\\nZeile 3" + EPG_BREAK + "Zeile 4", "GTLSans", 20, width=300, height=120, wrap="wrap", valign="top"))
	cases.append(case("layout/markup-wrap", "\\c00ff8800Orange beginnt hier \\c0000ff00und wechselt nach grün \\C bis zum Ende des Absatzes", "GTLSans", 22, width=300, height=110, wrap="wrap", valign="top"))
	cases.append(case("layout/rtl-wrap", "نشرة الأخبار المسائية من الاستوديو مع تقرير عن الطقس والرياضة وأخبار الاقتصاد", "GTLArabic", 24, width=360, height=110, wrap="wrap", halign="right", valign="top"))
	cases.append(case("layout/cjk-wrap", "中文频道新闻联播天气预报体育新闻经济生活纪录片电视剧电影综艺", "GTLCJK", 24, width=300, height=110, wrap="wrap", valign="top"))
	cases.append(case("layout/marked", "Eingabefeld mit Markierung", "GTLSans", 24, width=360, markedPos=6))
	# Partly covered by a later widget: the text blit is clipped to a region.
	for border in (0, 2):
		cases.append(case(f"clip/covered-b{border}", "Verdeckter Text Ag€ ÄÖÜ 0123456789", "GTLSans", 28, width=480, border=border, cover=True))
	return cases


def listCases():
	# Rows like a channel list: (number, name, event, progress), drawn by eListboxPythonMultiContent.
	rows = (
		("1", "Das Erste HD", "Tagesschau mit Wetter, Sport und dem Bericht aus Berlin", "20:00 - 20:15"),
		("2", "ZDF HD", "Tatort: Der Tod ist unser ganzes Leben", "20:15 - 21:45"),
		("3", "arte HD", "Spielfilm, D 2023" + EPG_BREAK + "Regie: Max Mustermann", "20:15 - 22:00"),
		("4", "الجزيرة", "نشرة الأخبار المسائية من الاستوديو", "19:00 - 20:00"),
		("5", "ProSieben HD", "\\c00ff8800Live \\C Wer wird Millionär?", "20:15 - 23:00"),
		("6", "3sat HD", "Name\tWert\tEinheit\tBemerkung", "21:00 - 21:30"),
	)
	return [{"id": "list/channels", "list": rows, "w": 1000, "h": 6 * 48, "rowHeight": 48}]


def regularCases():
	return ellipsisCases() + atlasCases() + borderCases() + evictionCases() + layoutCases() + listCases()


def swapCases():
	# One row per text: the swapped alias, Liberation Sans and DejaVu Sans side by side.
	cases = []
	for index, (text, size, border) in enumerate((("Ag€ßÆ Wafflé 0123", 28, 0), ("Ag€ßÆ Wafflé 0123", 28, 2), ("Ag€ßÆ", 60, 0), ("Tatort: Der Tod ist unser ganzes Leben", 24, 0))):
		wrap = "ellipsis" if index == 3 else "noWrap"
		width = 220 if index == 3 else size * 12
		for column, font in (("swap", SWAP_ALIAS), ("sans", "GTLSans"), ("dejavu", "GTLDejaVu")):
			cases.append(case(f"swap/{index}/{column}", text, font, size, width=width, border=border, wrap=wrap))
	return cases


def layoutSheets(cases, width, height, margin=24, gap=6, statusHeight=40, maxWidgets=180):
	# Flow the cases into full-screen sheets. Returns a list of lists of (case, x, y).
	sheets = []
	current = []
	x = y = margin
	rowHeight = 0
	bottom = height - statusHeight - margin
	for item in cases:
		w = min(item["w"], width - 2 * margin)
		h = min(item["h"], bottom - margin)
		if x + w > width - margin:
			x = margin
			y += rowHeight + gap
			rowHeight = 0
		if y + h > bottom or len(current) + (2 if item.get("cover") else 1) > maxWidgets:
			sheets.append(current)
			current = []
			x = y = margin
			rowHeight = 0
		current.append((item, x, y, w, h))
		x += w + gap
		rowHeight = max(rowHeight, h)
	if current:
		sheets.append(current)
	return sheets


HEADER = "<8sIIII"


def parseCapture(data):
	# The /tmp/e2egl-osd.socket reply: magic, width, height, stride, format, then BGRA rows.
	magic, width, height, stride, pixelFormat = unpack_from(HEADER, data)
	if magic != b"E2EGL01\0" or pixelFormat != 1:
		raise ValueError(f"unexpected capture header {magic!r} format {pixelFormat}")
	offset = calcsize(HEADER)
	if len(data) < offset + stride * height:
		raise ValueError(f"short capture: {len(data)} bytes for {width}x{height}")
	return width, height, stride, memoryview(data)[offset:]


def crop(pixels, stride, x, y, w, h):
	rowBytes = w * 4
	out = bytearray(rowBytes * h)
	for row in range(h):
		start = (y + row) * stride + x * 4
		out[row * rowBytes:(row + 1) * rowBytes] = pixels[start:start + rowBytes]
	return bytes(out)


def digest(bgra):
	return sha256(bgra).hexdigest()


def _chunk(kind, data):
	return pack(">I", len(data)) + kind + data + pack(">I", crc32(kind + data) & 0xffffffff)


def encodePng(bgra, w, h):
	# 8-bit RGBA PNG without row filters, so decodePng only reads these files.
	rgba = bytearray(bgra)
	rgba[0::4], rgba[2::4] = bgra[2::4], bgra[0::4]
	rowBytes = w * 4
	raw = b"".join(b"\0" + rgba[row * rowBytes:(row + 1) * rowBytes] for row in range(h))
	return b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + _chunk(b"IDAT", compress(raw, 6)) + _chunk(b"IEND", b"")


def decodePng(data):
	# Reads PNGs written by encodePng; returns (bgra, w, h).
	if data[:8] != b"\x89PNG\r\n\x1a\n":
		raise ValueError("not a PNG")
	offset = 8
	idat = []
	w = h = 0
	while offset < len(data):
		(length,) = unpack_from(">I", data, offset)
		kind = data[offset + 4:offset + 8]
		body = data[offset + 8:offset + 8 + length]
		if kind == b"IHDR":
			w, h, depth, colorType = unpack_from(">IIBB", body)
			if depth != 8 or colorType != 6:
				raise ValueError("unsupported PNG")
		elif kind == b"IDAT":
			idat.append(body)
		offset += 12 + length
	raw = decompress(b"".join(idat))
	rowBytes = w * 4
	rgba = bytearray(rowBytes * h)
	for row in range(h):
		start = row * (rowBytes + 1)
		if raw[start] != 0:
			raise ValueError("filtered PNG rows are not supported")
		rgba[row * rowBytes:(row + 1) * rowBytes] = raw[start + 1:start + 1 + rowBytes]
	bgra = bytearray(rgba)
	bgra[0::4], bgra[2::4] = rgba[2::4], rgba[0::4]
	return bytes(bgra), w, h


# GPU rounding, e.g. mediump texture coordinates on Mali, can move a channel by
# one step when a glyph lands elsewhere in the atlas. Such cases are recorded
# as rounding, not as failures.
ROUNDING_TOLERANCE = 1


def compare(expected, actual, w, h):
	# Differing pixels, largest channel delta, their bounding box and a diff image.
	if expected == actual:
		return {"pixels": 0, "maxDelta": 0, "box": None}, None
	diff = bytearray(len(actual))
	count = maxDelta = 0
	left, top, right, bottom = w, h, -1, -1
	for index in range(0, len(actual), 4):
		a = expected[index:index + 4]
		b = actual[index:index + 4]
		if a != b:
			delta = max(abs(a[c] - b[c]) for c in range(4))
			count += 1
			maxDelta = max(maxDelta, delta)
			x, y = (index // 4) % w, (index // 4) // w
			left, top, right, bottom = min(left, x), min(top, y), max(right, x), max(bottom, y)
			diff[index:index + 4] = b"\0\0\xff\xff"
		else:
			grey = (b[0] + b[1] + b[2]) // 9
			diff[index:index + 4] = bytes((grey, grey, grey, 255))
	return {"pixels": count, "maxDelta": maxDelta, "box": [left, top, right - left + 1, bottom - top + 1]}, bytes(diff)


class RunStore:
	# Writes one run: crops as PNG files, a manifest and an HTML report.
	def __init__(self, directory):
		self.directory = directory
		makedirs(join(directory, "cases"), exist_ok=True)
		makedirs(join(directory, "diff"), exist_ok=True)
		self.cases = {}
		self.failures = []
		self.rounding = []

	@staticmethod
	def fileName(caseId, suffix=""):
		return caseId.replace("/", "__") + suffix + ".png"

	def writePng(self, folder, name, bgra, w, h):
		with open(join(self.directory, folder, name), "wb") as pngFile:
			pngFile.write(encodePng(bgra, w, h))
		return f"{folder}/{name}"

	def addCase(self, item, sheet, rect, bgra):
		w, h = rect[2], rect[3]
		params = {key: value for key, value in item.items() if key not in ("id", "list")}
		self.cases[item["id"]] = {"sheet": sheet, "rect": list(rect), "sha256": digest(bgra), "png": self.writePng("cases", self.fileName(item["id"]), bgra, w, h), "params": params, "opaque": bgra[3::4].count(255) == w * h}

	def addFailure(self, kind, caseId, detail, expected=None, actual=None, w=0, h=0, note=""):
		failure = {"kind": kind, "id": caseId, "detail": detail, "note": note}
		if expected is not None and actual is not None:
			metrics, diff = compare(expected, actual, w, h)
			failure["metrics"] = metrics
			if metrics["maxDelta"] <= ROUNDING_TOLERANCE:
				self.rounding.append(failure)
				return
			failure["expected"] = self.writePng("diff", self.fileName(caseId, f"-{kind}-expected"), expected, w, h)
			failure["actual"] = self.writePng("diff", self.fileName(caseId, f"-{kind}-actual"), actual, w, h)
			if diff:
				failure["diff"] = self.writePng("diff", self.fileName(caseId, f"-{kind}-diff"), diff, w, h)
		self.failures.append(failure)

	def compareReference(self, referenceDirectory, referenceManifest):
		# Exact comparison with a run of another binary on the same box.
		reference = referenceManifest.get("cases", {})
		for caseId, entry in self.cases.items():
			old = reference.get(caseId)
			if old is None:
				self.failures.append({"kind": "reference-missing", "id": caseId, "detail": "not in the reference run", "note": ""})
				continue
			if old["sha256"] == entry["sha256"]:
				continue
			w, h = entry["rect"][2], entry["rect"][3]
			with open(join(self.directory, entry["png"]), "rb") as pngFile:
				actual = decodePng(pngFile.read())[0]
			if old["rect"][2:] != entry["rect"][2:]:
				self.addFailure("reference", caseId, f"size {old['rect'][2:]} became {entry['rect'][2:]}")
				continue
			with open(join(referenceDirectory, old["png"]), "rb") as pngFile:
				expected = decodePng(pngFile.read())[0]
			self.addFailure("reference", caseId, "differs from the reference run", expected, actual, w, h)
		for caseId in reference:
			if caseId not in self.cases:
				self.failures.append({"kind": "reference-extra", "id": caseId, "detail": "only in the reference run", "note": ""})

	def save(self, metadata):
		manifest = {"metadata": metadata, "cases": self.cases, "failures": self.failures, "rounding": self.rounding}
		with open(join(self.directory, "manifest.json"), "w") as manifestFile:
			dump(manifest, manifestFile, indent=1, ensure_ascii=False)
		with open(join(self.directory, "report.html"), "w") as reportFile:
			reportFile.write(self.report(metadata))
		return manifest

	def summary(self):
		kinds = {}
		for failure in self.failures:
			kinds[failure["kind"]] = kinds.get(failure["kind"], 0) + 1
		return kinds

	def report(self, metadata):
		parts = ["<!DOCTYPE html><meta charset='utf-8'><title>GLES TestLab text regression</title>",
			"<style>body{font:14px sans-serif;background:#222;color:#eee}img{image-rendering:pixelated;zoom:2;vertical-align:top;margin:2px;border:1px solid #555}"
			"td,th{padding:4px;border-bottom:1px solid #444;text-align:left;vertical-align:top}table{border-collapse:collapse}code{color:#9cf}</style>",
			f"<h1>Text regression · {escape(metadata.get('runId', ''))}</h1>",
			f"<p>{len(self.cases)} cases · failures: {escape(str(self.summary() or 'none'))} · rounding (max Δ ≤ {ROUNDING_TOLERANCE}): {len(self.rounding)}</p>",
			f"<pre>{escape(str({key: metadata[key] for key in ('desktop', 'capture', 'binarySha256', 'skin', 'reference', 'fonts') if key in metadata}))}</pre>"]
		if self.failures:
			parts.append("<h2>Failures</h2><table><tr><th>Kind</th><th>Case</th><th>Detail</th><th>expected · actual · diff</th></tr>")
			for failure in self.failures:
				images = "".join(f"<img src='{escape(failure[key])}'>" for key in ("expected", "actual", "diff") if key in failure)
				metrics = failure.get("metrics")
				detail = failure["detail"] + (f" · {metrics['pixels']} px, max Δ {metrics['maxDelta']}, box {metrics['box']}" if metrics else "") + (f" · {failure['note']}" if failure.get("note") else "")
				parts.append(f"<tr><td>{escape(failure['kind'])}</td><td><code>{escape(failure['id'])}</code></td><td>{escape(detail)}</td><td>{images}</td></tr>")
			parts.append("</table>")
		if self.rounding:
			parts.append(f"<h2>Rounding (max Δ ≤ {ROUNDING_TOLERANCE}, not failures)</h2><table><tr><th>Kind</th><th>Case</th><th>Detail</th></tr>")
			for entry in self.rounding:
				metrics = entry["metrics"]
				detail = f"{entry['detail']} · {metrics['pixels']} px, box {metrics['box']}"
				parts.append(f"<tr><td>{escape(entry['kind'])}</td><td><code>{escape(entry['id'])}</code></td><td>{escape(detail)}</td></tr>")
			parts.append("</table>")
		parts.append("<h2>All cases</h2><table>")
		for caseId, entry in self.cases.items():
			parts.append(f"<tr><td><code>{escape(caseId)}</code></td><td><img src='{escape(entry['png'])}' style='zoom:1'></td></tr>")
		parts.append("</table>")
		return "".join(parts)


def loadManifest(directory):
	with open(join(directory, "manifest.json")) as manifestFile:
		return load(manifestFile)
