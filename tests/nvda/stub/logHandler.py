"""Stand-in for NVDA's logHandler: errors are kept so a test can see them."""
import sys


class _Log:
	def __init__(self):
		self.errors = []

	def _out(self, level, msg, exc_info=False):
		if exc_info:
			import traceback

			msg += "\n" + traceback.format_exc()
		if level == "error":
			self.errors.append(msg)
		if level in ("error", "warning"):
			print(f"log {level}: {msg}", file=sys.stderr)

	def info(self, msg, *a, **k):
		self._out("info", msg, k.get("exc_info", False))

	def debug(self, msg, *a, **k):
		self._out("debug", msg, k.get("exc_info", False))

	def debugWarning(self, msg, *a, **k):
		self._out("debug", msg, k.get("exc_info", False))

	def warning(self, msg, *a, **k):
		self._out("warning", msg, k.get("exc_info", False))

	def error(self, msg, *a, **k):
		self._out("error", msg, k.get("exc_info", False))

	exception = error


log = _Log()
