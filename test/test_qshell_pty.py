#!/usr/bin/env python3
"""Interactive PTY test for the QShell input/output path."""

import os
import pty
import select
import signal
import sys
import time


class PtyShell:
    def __init__(self, binary):
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            os.execv(binary, [binary])
        self.buf = b""
        self.pos = 0

    def _pump(self, timeout):
        end = time.time() + timeout
        got = False
        while time.time() < end:
            r, _, _ = select.select([self.fd], [], [], 0.05)
            if not r:
                if got:
                    break
                continue
            try:
                data = os.read(self.fd, 4096)
            except OSError:
                break
            if not data:
                break
            self.buf += data
            got = True
            end = time.time() + 0.05
        return got

    def expect(self, needle, timeout=1.5):
        end = time.time() + timeout
        while needle not in self.buf[self.pos:]:
            if time.time() >= end:
                raise AssertionError(
                    f"timeout waiting for {needle!r}; tail={self.buf[self.pos:][-200:]!r}"
                )
            self._pump(min(0.1, max(0.0, end - time.time())))
        idx = self.buf.index(needle, self.pos)
        self.pos = idx + len(needle)

    def send(self, data):
        os.write(self.fd, data)

    def close(self):
        try:
            os.close(self.fd)
        except OSError:
            pass
        try:
            os.waitpid(self.pid, 0)
        except ChildProcessError:
            pass
        except OSError:
            pass

    def kill(self):
        try:
            os.kill(self.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        self.close()


def main():
    if len(sys.argv) > 1:
        binary = sys.argv[1]
    else:
        here = os.path.dirname(os.path.abspath(__file__))
        binary = os.path.join(here, "..", "build", "qcli")
    binary = os.path.abspath(binary)

    sh = PtyShell(binary)
    try:
        # The prompt must be flushed before any input arrives.
        sh.expect(b"\\>$ ", timeout=1.5)

        # Per-character echo must be flushed immediately.
        sh.send(b"d")
        sh.expect(b"d", timeout=1.0)
        sh.send(b"emo dump hello\r")
        sh.expect(b"argv[1]: hello", timeout=1.0)
        sh.expect(b"\\>$ ", timeout=1.0)

        # Backspace editing.
        sh.send(b"demX\x7f")
        sh.expect(b"\x08 \x08", timeout=1.0)
        sh.send(b"o dump z\r")
        sh.expect(b"argv[1]: z", timeout=1.0)
        sh.expect(b"\\>$ ", timeout=1.0)

        # Tab completion.
        sh.send(b"dem\t")
        sh.expect(b"\\>$ demo", timeout=1.0)
        sh.send(b" dump tab\r")
        sh.expect(b"argv[1]: tab", timeout=1.0)
        sh.expect(b"\\>$ ", timeout=1.0)

        # History recall with the up arrow.
        sh.send(b"\x1b[A\r")
        sh.expect(b"argv[1]: tab", timeout=1.0)
        sh.expect(b"\\>$ ", timeout=1.0)

        # Ctrl+C must terminate the shell cleanly.
        sh.send(b"\x03")
        sh.expect(b"-QSH EXIT-", timeout=1.0)
        sh.close()
    except Exception:
        sh.kill()
        raise

    print("test_qshell_pty: OK")


if __name__ == "__main__":
    main()
