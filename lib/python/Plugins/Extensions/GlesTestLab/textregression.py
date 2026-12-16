# Text regression run: draws every case through real skin widgets, captures the
# OSD from /tmp/e2egl-osd.socket and compares the pixels exactly.
from hashlib import sha256
from os import getenv, getpid, uname
from os.path import isdir, isfile, join
from socket import AF_UNIX, SOCK_STREAM, socket
from threading import Thread
from time import monotonic, strftime
from xml.sax.saxutils import quoteattr

from enigma import RT_ELLIPSIS, RT_HALIGN_LEFT, RT_HALIGN_RIGHT, RT_VALIGN_CENTER, addFont, eListboxPythonMultiContent, eTimer, gFont, getDesktop

from Components.ActionMap import ActionMap
from Components.config import config
from Components.Label import Label
from Components.MenuList import MenuList
from Components.MultiContent import MultiContentEntryText
from Screens.Screen import Screen
from Tools.Directories import SCOPE_FONTS, resolveFilename

from . import textcheck

CAPTURE_SOCKET = "/tmp/e2egl-osd.socket"
SETTLE_MS = 600
RECAPTURE_MS = 250
STABLE_TRIES = 8


def readCapture():
	with socket(AF_UNIX, SOCK_STREAM) as client:
		client.settimeout(10)
		client.connect(CAPTURE_SOCKET)
		chunks = []
		while True:
			chunk = client.recv(1 << 20)
			if not chunk:
				break
			chunks.append(chunk)
	return b"".join(chunks)


class TextSheet(Screen):
	# One full-screen sheet of cases, built from a generated skin like any screen.
	def __init__(self, session, placed, width, height, title, onAbort):
		Screen.__init__(self, session)
		self.placed = placed
		self["actions"] = ActionMap(["OkCancelActions", "ColorActions"], {"cancel": onAbort, "red": onAbort}, -1)
		widgets = []
		for index, (item, x, y, w, h) in enumerate(placed):
			if "list" in item:
				widgets.append(f'<widget name="case{index}" position="{x},{y}" size="{w},{h}" backgroundColor="{textcheck.BACKGROUND}" foregroundColor="{textcheck.FOREGROUND}" scrollbarMode="showNever" selection="0" zPosition="1" />')
				rows = [self.listRow(row, w, item["rowHeight"]) for row in item["list"]]
				self[f"case{index}"] = MenuList(rows, content=eListboxPythonMultiContent)
				self[f"case{index}"].l.setFont(0, gFont("GTLBold", 28))
				self[f"case{index}"].l.setFont(1, gFont("GTLSans", 24))
				self[f"case{index}"].l.setItemHeight(item["rowHeight"])
				continue
			attributes = {
				"position": f"{x},{y}",
				"size": f"{w},{h}",
				"font": f"{item['font']};{item['size']}",
				"foregroundColor": item["fg"],
				"backgroundColor": item["bg"],
				"horizontalAlignment": item["halign"],
				"verticalAlignment": item["valign"],
				"wrap": item["wrap"],
				"zPosition": "1",
			}
			if item["border"]:
				attributes["textBorderWidth"] = str(item["border"])
				attributes["textBorderColor"] = item["borderColor"]
			if item["shadow"]:
				attributes["shadowColor"] = item["shadow"][0]
				attributes["shadowOffset"] = f"{item['shadow'][1][0]},{item['shadow'][1][1]}"
			if item["underline"]:
				attributes["underline"] = "1"
			if item["tabWidth"]:
				attributes["tabWidth"] = str(item["tabWidth"])
			widgets.append(f'<widget name="case{index}" {" ".join(f"{key}={quoteattr(value)}" for key, value in attributes.items())} />')
			self[f"case{index}"] = Label(item["text"])
			if item["cover"]:
				# Covers the right part of the case: the text is clipped to a region.
				coverX = x + w * 11 // 20
				widgets.append(f'<widget name="cover{index}" position="{coverX},{y + 4}" size="{x + w - coverX},{max(1, h - 8)}" backgroundColor="#00804020" zPosition="2" />')
				self[f"cover{index}"] = Label("")
		widgets.append(f'<widget name="sheetStatus" position="24,{height - 40}" size="{width - 48},32" font="Regular;22" foregroundColor="#00a0a0a0" backgroundColor="{textcheck.SHEET_BACKGROUND}" zPosition="1" />')
		self["sheetStatus"] = Label(title)
		self.skin = f'<screen name="GlesTextSheet" position="0,0" size="{width},{height}" resolution="{width},{height}" flags="wfNoBorder" backgroundColor="{textcheck.SHEET_BACKGROUND}">{"".join(widgets)}</screen>'
		self.onLayoutFinish.append(self.layoutFinished)

	@staticmethod
	def listRow(row, width, rowHeight):
		number, name, event, progress = row
		nameWidth = 220
		progressWidth = 170
		eventWidth = width - 70 - nameWidth - progressWidth - 30
		flags = RT_VALIGN_CENTER | RT_ELLIPSIS
		return [None,
			MultiContentEntryText(pos=(10, 0), size=(50, rowHeight), font=0, flags=RT_HALIGN_RIGHT | RT_VALIGN_CENTER, text=number),
			MultiContentEntryText(pos=(70, 0), size=(nameWidth, rowHeight), font=0, flags=RT_HALIGN_LEFT | flags, text=name),
			MultiContentEntryText(pos=(80 + nameWidth, 0), size=(eventWidth, rowHeight), font=1, flags=RT_HALIGN_LEFT | flags, text=event),
			MultiContentEntryText(pos=(width - progressWidth - 10, 0), size=(progressWidth, rowHeight), font=1, flags=RT_HALIGN_RIGHT | RT_VALIGN_CENTER, text=progress, textBWidth=2, textBColor=0x00000000)]

	def layoutFinished(self):
		self.setAnimationMode(0)
		for index, (item, x, y, w, h) in enumerate(self.placed):
			if "list" not in item and item["markedPos"] is not None:
				self[f"case{index}"].instance.setMarkedPos(item["markedPos"])

	def repaint(self):
		self.hide()
		self.show()


class TextRegressionScreen(Screen):
	def __init__(self, session):
		Screen.__init__(self, session)
		size = getDesktop(0).size()
		self.width, self.height = size.width(), size.height()
		self.baseDirectory = join(config.crash.debug_path.value, "gles-testlab", "text")
		self.skin = f'''<screen name="GlesTextRegression" position="0,0" size="{self.width},{self.height}" resolution="1920,1080" flags="wfNoBorder" backgroundColor="#00101928">
			<widget name="title" position="64,44" size="1792,60" font="Regular;38" foregroundColor="#00eef4ff" transparent="1" />
			<widget name="status" position="64,130" size="1792,840" font="Regular;26" foregroundColor="#00eef4ff" transparent="1" />
			<widget name="footer" position="64,1010" size="1792,42" font="Regular;25" foregroundColor="#00eef4ff" transparent="1" />
		</screen>'''
		self["title"] = Label("GLES TestLab · Text-Regression")
		self["status"] = Label()
		self["footer"] = Label("ROT Beenden     GRÜN Lauf starten     GELB Letzten Lauf als Referenz")
		self["actions"] = ActionMap(["ColorActions", "OkCancelActions"], {"cancel": self.close, "red": self.close, "green": self.start, "yellow": self.makeReference}, -1)
		self.timer = eTimer()
		self.timer.callback.append(self.step)
		self.steps = []
		self.running = False
		self.sheet = None
		self.store = None
		self.lastRun = None
		self.capture = None
		self.captureThread = None
		self.pollTimer = eTimer()
		self.pollTimer.callback.append(self.pollCapture)
		self.onLayoutFinish.append(self.showIntro)
		self.onClose.append(self.cleanup)

	def referencePointer(self):
		return join(self.baseDirectory, "reference")

	def referenceRun(self):
		try:
			with open(self.referencePointer()) as pointer:
				runId = pointer.read().strip()
		except OSError:
			return None
		return runId if runId and isdir(join(self.baseDirectory, runId)) else None

	def showIntro(self):
		self.setAnimationMode(0)
		reference = self.referenceRun()
		self["status"].setText(
			f"{len(textcheck.regularCases()) + len(textcheck.swapCases())} Textfälle: Ellipse, Atlas, Ränder, Verdrängung, Layout, Listen, Font-Tausch.\n"
			"Jedes Blatt wird gezeichnet, neu gezeichnet und nach erneuter Font-Registrierung gezeichnet: alle drei müssen pixelgleich sein.\n"
			f"Referenz: {reference or 'keine'} (exakter Vergleich, gleicher Receiver, gleiches Skin, anderes enigma2).\n"
			f"Ergebnisse: {self.baseDirectory}/<Lauf>/report.html")

	def makeReference(self):
		if self.running or not self.lastRun:
			self["status"].setText("Kein abgeschlossener Lauf in dieser Sitzung. Erst GRÜN.")
			return
		with open(self.referencePointer(), "w") as pointer:
			pointer.write(self.lastRun)
		self["status"].setText(f"Referenz ist jetzt {self.lastRun}.")

	# Font registration.

	def registerFonts(self):
		self.fonts = {}
		self.missingFonts = []
		for alias, (fileName, scale) in textcheck.FONTS.items():
			path = resolveFilename(SCOPE_FONTS, fileName)
			if isfile(path):
				addFont(path, alias, scale, 0, 0)
				self.fonts[alias] = (path, scale)
			else:
				self.missingFonts.append(alias)

	def reregisterFonts(self):
		# The same files again: retires the registrations the widgets draw with.
		for alias, (path, scale) in self.fonts.items():
			addFont(path, alias, scale, 0, 0)

	def setSwapFont(self, alias):
		path, scale = self.fonts[alias]
		addFont(path, textcheck.SWAP_ALIAS, scale, 0, 0)

	# The run as a list of steps, each continued by the timer or a capture.

	def start(self):
		if self.running:
			return
		self.running = True
		self.registerFonts()
		self.runId = f"{strftime('%Y%m%d-%H%M%S')}-{getpid()}"
		self.store = textcheck.RunStore(join(self.baseDirectory, self.runId))
		def usable(item):
			return "list" in item or item["font"] not in self.missingFonts

		cases = [item for item in textcheck.regularCases() if usable(item)]
		self.skipped = [item["id"] for item in textcheck.regularCases() if not usable(item)]
		self.sheets = textcheck.layoutSheets(cases, self.width, self.height)
		swapReady = all(alias in self.fonts for alias in ("GTLSans", "GTLDejaVu"))
		self.swapSheet = textcheck.layoutSheets(textcheck.swapCases(), self.width, self.height)[0] if swapReady else None
		if not swapReady:
			self.skipped += [item["id"] for item in textcheck.swapCases()]
		self.unstable = []
		self.started = monotonic()
		self.captureSize = None
		self.steps = []
		total = len(self.sheets) + (1 if self.swapSheet else 0)
		for index, placed in enumerate(self.sheets):
			title = f"Blatt {index + 1}/{total}"
			self.steps += [
				("open", (placed, title)),
				("capture", ("cold", index)),
				("repaint", None),
				("capture", ("warm", index)),
				("reregister", None),
				("capture", ("reregistered", index)),
				("close", None),
			]
		if self.swapSheet:
			title = f"Blatt {total}/{total} · Font-Tausch"
			self.steps += [
				("swap", "GTLSans"),
				("open", (self.swapSheet, title)),
				("capture", ("swap-sans", None)),
				("swap", "GTLDejaVu"),
				("repaint", None),
				("capture", ("swap-dejavu", None)),
				("swap", "GTLSans"),
				("repaint", None),
				("capture", ("swap-sans-again", None)),
				("close", None),
			]
		self.steps.append(("finish", None))
		self.step()

	def step(self):
		self.timer.stop()
		if not self.steps:
			return
		action, argument = self.steps.pop(0)
		if action == "open":
			placed, title = argument
			self.placed = placed
			self.sheet = self.session.open(TextSheet, placed, self.width, self.height, title, lambda: self.abort("Abbruch durch Benutzer"))
			self.timer.start(SETTLE_MS, True)
		elif action == "repaint":
			self.sheet.repaint()
			self.timer.start(SETTLE_MS, True)
		elif action == "reregister":
			self.reregisterFonts()
			self.sheet.repaint()
			self.timer.start(SETTLE_MS, True)
		elif action == "swap":
			self.setSwapFont(argument)
			self.step()
		elif action == "close":
			self.sheet.close()
			self.sheet = None
			self.timer.start(100, True)
		elif action == "recapture":
			self.startCapture()
		elif action == "capture":
			self.phase, self.sheetIndex = argument
			self.previous = None
			self.tries = 0
			self.startCapture()
		elif action == "finish":
			self.finish()

	# Capturing in a thread; the timer polls for the result.

	def startCapture(self):
		self.capture = None
		self.captureThread = Thread(target=self.captureWorker, daemon=True)
		self.captureThread.start()
		self.pollTimer.start(50, False)

	def captureWorker(self):
		try:
			self.capture = ("ok", readCapture())
		except Exception as error:  # Reported in the run, not raised in a thread.
			self.capture = ("error", str(error))

	def pollCapture(self):
		if self.capture is None:
			return
		self.pollTimer.stop()
		status, data = self.capture
		if status != "ok":
			self.abort(f"Aufnahme über {CAPTURE_SOCKET} fehlgeschlagen: {data}")
			return
		try:
			width, height, stride, pixels = textcheck.parseCapture(data)
		except ValueError as error:
			self.abort(str(error))
			return
		self.captureSize = (width, height)
		scaleX, scaleY = width / self.width, height / self.height
		crops = {}
		for item, x, y, w, h in self.placed:
			rect = (round(x * scaleX), round(y * scaleY), round(w * scaleX), round(h * scaleY))
			crops[item["id"]] = (rect, textcheck.crop(pixels, stride, *rect))
		self.tries += 1
		# The sheet may still be painting: accept two equal captures in a row.
		if crops != self.previous and self.tries < STABLE_TRIES:
			self.previous = crops
			self.timer.start(RECAPTURE_MS, True)
			self.steps.insert(0, ("recapture", None))
			return
		if crops != self.previous:
			self.unstable.append(f"{self.phase}/{self.sheetIndex}")
		self.captured(crops)
		self.timer.start(10, True)

	def captured(self, crops):
		phase = self.phase
		if phase in ("cold", "swap-sans"):
			self.cold = crops
			for item, x, y, w, h in self.placed:
				rect, bgra = crops[item["id"]]
				self.store.addCase(item, self.sheetIndex if phase == "cold" else "swap", rect, bgra)
		if phase in ("warm", "reregistered"):
			for caseId, (rect, bgra) in crops.items():
				expected = self.cold[caseId][1]
				if bgra != expected:
					self.store.addFailure(phase, caseId, f"{phase} differs from the first drawing", expected, bgra, rect[2], rect[3])
		if phase.startswith("swap"):
			# The swapped alias must draw exactly like the font it points at.
			column = "dejavu" if phase == "swap-dejavu" else "sans"
			for caseId, (rect, bgra) in crops.items():
				if caseId.endswith("/swap"):
					partner = caseId[:-len("swap")] + column
					expected = crops[partner][1]
					if bgra != expected:
						self.store.addFailure(phase, caseId, f"{textcheck.SWAP_ALIAS} differs from {partner}", expected, bgra, rect[2], rect[3])
		done = len(self.store.cases)
		print(f"[GlesTestLab] text {phase} sheet {self.sheetIndex}: {done} cases, {len(self.store.failures)} failures")

	def abort(self, message):
		self.steps = []
		self.timer.stop()
		self.pollTimer.stop()
		if self.sheet:
			self.sheet.close()
			self.sheet = None
		self.running = False
		self["status"].setText(f"Abgebrochen: {message}")

	def finish(self):
		reference = self.referenceRun()
		metadata = {
			"runId": self.runId,
			"desktop": [self.width, self.height],
			"capture": list(self.captureSize or ()),
			"seconds": round(monotonic() - self.started, 1),
			"platform": list(uname()),
			"skin": config.skin.primary_skin.value,
			"fonts": {alias: list(value) for alias, value in self.fonts.items()},
			"missingFonts": self.missingFonts,
			"skipped": self.skipped,
			"unstable": self.unstable,
			"reference": reference,
			"environment": {name: getenv(name) for name in ("E2EGL_FRAMEFLOW_DAMAGE", "E2EGL_FRAMEFLOW_RETAIN", "E2EGL_FONT_ATLAS_START")},
		}
		try:
			with open("/usr/bin/enigma2", "rb") as binaryFile:
				metadata["binarySha256"] = sha256(binaryFile.read()).hexdigest()
		except OSError as error:
			metadata["binaryHashError"] = str(error)
		notes = []
		if reference and reference != self.runId:
			referenceDirectory = join(self.baseDirectory, reference)
			try:
				manifest = textcheck.loadManifest(referenceDirectory)
			except (OSError, ValueError) as error:
				notes.append(f"Referenz {reference} nicht lesbar: {error}")
			else:
				old = manifest.get("metadata", {})
				if old.get("desktop") != metadata["desktop"] or old.get("skin") != metadata["skin"]:
					notes.append(f"Referenz mit anderem Skin/Auflösung: {old.get('skin')} {old.get('desktop')}")
				if old.get("binarySha256") == metadata.get("binarySha256"):
					notes.append("Referenz stammt vom selben enigma2-Binary.")
				self.store.compareReference(referenceDirectory, manifest)
		metadata["notes"] = notes
		self.store.save(metadata)
		self.lastRun = self.runId
		self.running = False
		summary = self.store.summary()
		verdict = "OK" if not summary else "FEHLER"
		self["status"].setText(
			f"{verdict} · {len(self.store.cases)} Fälle · {metadata['seconds']} s · Aufnahme {metadata['capture']}\n"
			f"Abweichungen: {summary or 'keine'}\n"
			+ (f"Rundung (max Δ ≤ {textcheck.ROUNDING_TOLERANCE}, kein Fehler): {len(self.store.rounding)}\n" if self.store.rounding else "")
			+ (f"Nicht stabil: {', '.join(self.unstable)}\n" if self.unstable else "")
			+ (f"Übersprungen (Font fehlt: {', '.join(self.missingFonts)}): {len(self.skipped)}\n" if self.skipped else "")
			+ "".join(f"{note}\n" for note in notes)
			+ f"Referenz: {reference or 'keine – GELB macht diesen Lauf zur Referenz'}\n"
			f"Bericht: {self.store.directory}/report.html")

	def cleanup(self):
		self.steps = []
		self.timer.stop()
		self.pollTimer.stop()
		if self.sheet:
			self.sheet.close()
