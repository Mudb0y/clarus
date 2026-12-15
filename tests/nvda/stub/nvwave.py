"""Stand-in for NVDA's nvwave.WavePlayer: it records the audio fed to it and, as each fed piece
"finishes playing" (at once, or after `delay` seconds a piece), calls the piece's onDone."""
import ctypes
import threading
import time

players = []


class WavePlayer:
	delay = 0.0  # seconds each feed takes, to make playback slower than synthesis

	def __init__(self, channels, samplesPerSec, bitsPerSample, outputDevice="default", **kwargs):
		assert channels == 1 and bitsPerSample == 16
		self.samplesPerSec = samplesPerSec
		self.audio = bytearray()
		self.indexes = []  # (index callback result, byte position of the audio before it)
		self.log = []
		self.stopped = 0
		self.closed = False
		self.paused = False
		self.feeds = 0
		self.lock = threading.Lock()
		players.append(self)

	def feed(self, data, size=None, onDone=None):
		if isinstance(data, ctypes.c_void_p):
			data = ctypes.string_at(data.value, size)
		elif size is not None:
			data = bytes(data)[:size]
		with self.lock:
			self.audio += data
			self.feeds += 1
			self.log.append(("feed", len(data)))
			position = len(self.audio)
		if self.delay:
			time.sleep(self.delay)
		if onDone is not None:
			self.indexes.append(position)
			onDone()

	def sync(self):
		self.log.append(("sync",))

	def idle(self):
		self.log.append(("idle",))

	def stop(self):
		self.stopped += 1
		self.log.append(("stop",))

	def pause(self, switch):
		self.paused = switch

	def close(self):
		self.closed = True
