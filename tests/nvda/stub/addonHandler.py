"""Stand-in for NVDA's addonHandler: initTranslation installs identity gettext functions."""
import inspect


def initTranslation():
	module = inspect.getmodule(inspect.currentframe().f_back)
	module._ = lambda s: s
	module.ngettext = lambda s, p, n: s if n == 1 else p
	module.pgettext = lambda c, s: s
	module.npgettext = lambda c, s, p, n: s if n == 1 else p
