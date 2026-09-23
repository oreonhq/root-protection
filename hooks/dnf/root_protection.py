
import logging
import os
import subprocess

import dnf

logger = logging.getLogger("dnf.plugin")

HOOK = "/usr/libexec/root-protection/dnf-hook"

class RootProtection(dnf.Plugin):
    name = "root_protection"

    def __init__(self, base, cli):
        super(RootProtection, self).__init__(base, cli)
        self.base = base
        self._pre_ran = False

    def _active(self):
        if os.geteuid() != 0:
            return False
        conf = self.base.conf
        installroot = getattr(conf, "installroot", "/") or "/"
        if os.path.realpath(installroot) != "/":
            return False
        if "test" in (getattr(conf, "tsflags", None) or []):
            return False
        return os.access(HOOK, os.X_OK)

    def _run(self, phase):
        try:
            subprocess.run(
                [HOOK, phase, str(os.getpid())],
                stdin=subprocess.DEVNULL,
                check=False,
            )
        except Exception as e:
            logger.warning("root-protection dnf hook %s failed: %s", phase, e)

    def pre_transaction(self):
        if not self._active():
            return
        if not self.base.transaction:
            return
        self._pre_ran = True
        self._run("pre")

    def transaction(self):
        if not self._pre_ran:
            return
        self._run("post")
