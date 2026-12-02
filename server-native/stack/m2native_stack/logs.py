# SPDX-License-Identifier: MIT
"""A log file that rotates at a size, like the usual max-size and max-file settings of container logs."""
import os
import threading
import time


class RotatingLog:
    def __init__(self, path, max_bytes, keep):
        self.path, self.max_bytes, self.keep = path, max_bytes, keep
        self._lock = threading.Lock()
        os.makedirs(os.path.dirname(path), exist_ok=True)
        self._file = open(path, "ab", buffering=0)

    def write(self, data):
        with self._lock:
            self._file.write(data)
            if self.max_bytes and self._file.tell() >= self.max_bytes:
                self._rotate()

    def say(self, message):
        stamp = time.strftime("%Y-%m-%d %H:%M:%SZ", time.gmtime())
        self.write(f"{stamp} [stackctl] {message}\n".encode())

    def close(self):
        with self._lock:
            self._file.close()

    def _rotate(self):
        self._file.close()
        for i in range(self.keep - 1, 0, -1):
            source = f"{self.path}.{i}"
            if os.path.exists(source):
                os.replace(source, f"{self.path}.{i + 1}")
        if self.keep > 0:
            os.replace(self.path, f"{self.path}.1")
        else:
            os.remove(self.path)
        self._file = open(self.path, "ab", buffering=0)


def tail(path, lines):
    """The last `lines` lines of a file as text."""
    try:
        with open(path, "rb") as f:
            f.seek(0, os.SEEK_END)
            size = f.tell()
            block, data = 8192, b""
            while size > 0 and data.count(b"\n") <= lines:
                step = min(block, size)
                size -= step
                f.seek(size)
                data = f.read(step) + data
    except OSError:
        return ""
    return b"\n".join(data.splitlines()[-lines:]).decode("utf-8", "replace") + "\n"
