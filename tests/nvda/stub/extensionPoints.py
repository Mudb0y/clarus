"""Stand-in for NVDA's extensionPoints.Action."""


class Action:
	def __init__(self):
		self._handlers = []

	def register(self, handler):
		self._handlers.append(handler)

	def unregister(self, handler):
		self._handlers.remove(handler)

	def notify(self, **kwargs):
		for h in list(self._handlers):
			h(**kwargs)
