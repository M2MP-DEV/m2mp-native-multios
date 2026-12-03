# SPDX-License-Identifier: MIT
"""How processes are started, asked to end and killed, behind one small interface.

The rest of stackctl uses a ProcessBackend only. POSIX uses signals and process groups. Windows has neither: a
process is asked to end through its named event Local\\m2mp-stop-<process id> (the game cores and the runners wait on
it), else through Ctrl+Break to its process group (MariaDB), and a runner keeps its command and everything that
command starts in a job object, so killing the runner or the job ends them all.
"""
import os
import signal
import subprocess
import sys
import time


class ProcessBackend:
    """What stackctl needs from the operating system."""

    def spawn_detached(self, argv, env, cwd):
        """Starts a process that outlives this one, with no terminal; returns its process id."""
        raise NotImplementedError

    def is_alive(self, pid):
        raise NotImplementedError

    def terminate(self, pid):
        """Asks a process to end (SIGTERM on POSIX)."""
        raise NotImplementedError

    def kill(self, pid):
        """Ends a process and what it started, at once."""
        raise NotImplementedError

    def start_child(self, argv, env, cwd):
        """Starts a supervised child with stdout and stderr in one pipe; returns a Child."""
        raise NotImplementedError

    def on_stop_request(self, handler):
        """Calls handler() when this process is asked to end (SIGTERM, SIGINT)."""
        raise NotImplementedError


class Child:
    def __init__(self, popen):
        self._popen = popen
        self.pid = popen.pid
        self.stream = popen.stdout

    def poll(self):
        return self._popen.poll()

    def terminate(self):
        """To the child only: a supervisor ends its own children in its own order."""
        try:
            os.kill(self.pid, signal.SIGTERM)
        except ProcessLookupError:
            pass

    def kill_group(self):
        try:
            os.killpg(self.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass

    def end_group(self):
        """What the child left running in its group ends with it."""
        try:
            os.killpg(self.pid, signal.SIGTERM)
        except (ProcessLookupError, PermissionError):
            pass

    def wait(self):
        return self._popen.wait()


class PosixBackend(ProcessBackend):
    def spawn_detached(self, argv, env, cwd):
        process = subprocess.Popen(argv, env=env, cwd=cwd, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL, start_new_session=True)
        return process.pid

    def is_alive(self, pid):
        if pid <= 0:
            return False
        try:
            os.kill(pid, 0)
        except ProcessLookupError:
            return False
        except PermissionError:
            return True
        # a child of this process that has ended is a zombie until it is waited for
        try:
            done, _ = os.waitpid(pid, os.WNOHANG)
            return done == 0
        except ChildProcessError:
            return True

    def terminate(self, pid):
        try:
            os.kill(pid, signal.SIGTERM)
        except ProcessLookupError:
            pass

    def kill(self, pid):
        try:
            os.killpg(pid, signal.SIGKILL)
        except (ProcessLookupError, PermissionError):
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass

    def start_child(self, argv, env, cwd):
        return Child(subprocess.Popen(argv, env=env, cwd=cwd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                      stderr=subprocess.STDOUT, start_new_session=True))

    def on_stop_request(self, handler):
        signal.signal(signal.SIGTERM, lambda *_: handler())
        signal.signal(signal.SIGINT, lambda *_: handler())
        signal.signal(signal.SIGHUP, signal.SIG_IGN)


STOP_EVENT = "Local\\m2mp-stop-{}"


class WindowsChild(Child):
    def __init__(self, popen, api):
        super().__init__(popen)
        self._api = api
        self._job = api.job_for(popen)

    def terminate(self):
        """The stop event of a game core, else Ctrl+Break to the child's group (it shares the runner's console)."""
        if self.poll() is None and not self._api.set_stop_event(self.pid):
            self._api.ctrl_break(self.pid)

    def kill_group(self):
        if self._job:
            self._api.end_job(self._job)
        else:	# the job is closed already (end_group): at least the child itself
            self._api.terminate_process(self.pid)

    def end_group(self):
        """What the child left running in its job ends with it. Unlike SIGTERM on POSIX this is immediate: the
        command has ended already, and what it left behind gets no request first."""
        self._api.end_job(self._job)
        self._api.close(self._job)
        self._job = None


class _WinApi:
    """The few kernel32 calls stackctl needs, through ctypes (standard library only)."""

    SYNCHRONIZE = 0x00100000
    QUERY_LIMITED = 0x1000
    TERMINATE = 0x0001
    SET_QUOTA = 0x0100
    EVENT_MODIFY_STATE = 0x0002
    WAIT_TIMEOUT = 0x102
    ACCESS_DENIED = 5
    KILL_ON_JOB_CLOSE = 0x2000
    EXTENDED_LIMIT_INFORMATION = 9

    def __init__(self):
        import ctypes
        from ctypes import wintypes
        self.ctypes = ctypes
        k = ctypes.WinDLL("kernel32", use_last_error=True)
        k.OpenProcess.restype = wintypes.HANDLE
        k.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
        k.OpenEventW.restype = wintypes.HANDLE
        k.OpenEventW.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR)
        k.CreateEventW.restype = wintypes.HANDLE
        k.CreateEventW.argtypes = (wintypes.LPVOID, wintypes.BOOL, wintypes.BOOL, wintypes.LPCWSTR)
        k.SetEvent.argtypes = (wintypes.HANDLE,)
        k.WaitForSingleObject.restype = wintypes.DWORD
        k.WaitForSingleObject.argtypes = (wintypes.HANDLE, wintypes.DWORD)
        k.CloseHandle.argtypes = (wintypes.HANDLE,)
        k.TerminateProcess.argtypes = (wintypes.HANDLE, wintypes.UINT)
        k.CreateJobObjectW.restype = wintypes.HANDLE
        k.CreateJobObjectW.argtypes = (wintypes.LPVOID, wintypes.LPCWSTR)
        k.SetInformationJobObject.argtypes = (wintypes.HANDLE, ctypes.c_int, wintypes.LPVOID, wintypes.DWORD)
        k.AssignProcessToJobObject.argtypes = (wintypes.HANDLE, wintypes.HANDLE)
        k.TerminateJobObject.argtypes = (wintypes.HANDLE, wintypes.UINT)
        k.GenerateConsoleCtrlEvent.argtypes = (wintypes.DWORD, wintypes.DWORD)
        self.k = k

    def is_alive(self, pid):
        handle = self.k.OpenProcess(self.SYNCHRONIZE | self.QUERY_LIMITED, False, pid)
        if not handle:
            return self.ctypes.get_last_error() == self.ACCESS_DENIED
        try:
            return self.k.WaitForSingleObject(handle, 0) == self.WAIT_TIMEOUT
        finally:
            self.k.CloseHandle(handle)

    def set_stop_event(self, pid):
        if pid <= 0:
            return False
        event = self.k.OpenEventW(self.EVENT_MODIFY_STATE, False, STOP_EVENT.format(pid))
        if not event:
            return False
        try:
            return bool(self.k.SetEvent(event))
        finally:
            self.k.CloseHandle(event)

    def ctrl_break(self, pid):
        import signal
        if pid <= 0:	# 0 would be this process's own console group
            return False
        return bool(self.k.GenerateConsoleCtrlEvent(signal.CTRL_BREAK_EVENT, pid))

    def close(self, handle):
        if handle:
            self.k.CloseHandle(handle)

    def terminate_process(self, pid):
        if pid <= 0:
            return
        handle = self.k.OpenProcess(self.TERMINATE, False, pid)
        if handle:
            self.k.TerminateProcess(handle, 1)
            self.k.CloseHandle(handle)

    def own_stop_event(self):
        """The event other programs set to ask this process to end; stays open as long as the process lives."""
        return self.k.CreateEventW(None, True, False, STOP_EVENT.format(os.getpid()))

    def wait(self, handle):
        return self.k.WaitForSingleObject(handle, 0xFFFFFFFF) == 0

    def job_for(self, popen):
        """A job that holds the process and all it starts; the job ends them all when its last handle closes."""
        ctypes = self.ctypes
        from ctypes import wintypes

        class IoCounters(ctypes.Structure):
            _fields_ = [(n, ctypes.c_ulonglong) for n in ("r", "w", "o", "rb", "wb", "ob")]

        class Basic(ctypes.Structure):
            _fields_ = [("a", ctypes.c_longlong), ("b", ctypes.c_longlong), ("LimitFlags", wintypes.DWORD),
                        ("c", ctypes.c_size_t), ("d", ctypes.c_size_t), ("e", wintypes.DWORD),
                        ("f", ctypes.c_size_t), ("g", wintypes.DWORD), ("h", wintypes.DWORD)]

        class Extended(ctypes.Structure):
            _fields_ = [("BasicLimitInformation", Basic), ("IoInfo", IoCounters), ("i", ctypes.c_size_t),
                        ("j", ctypes.c_size_t), ("k", ctypes.c_size_t), ("l", ctypes.c_size_t)]

        job = self.k.CreateJobObjectW(None, None)
        if not job:
            return None
        info = Extended()
        info.BasicLimitInformation.LimitFlags = self.KILL_ON_JOB_CLOSE
        if not self.k.SetInformationJobObject(job, self.EXTENDED_LIMIT_INFORMATION, ctypes.byref(info),
                                              ctypes.sizeof(info)):
            self.k.CloseHandle(job)
            return None
        # Popen keeps the process handle in _handle (CPython 3.11 and later)
        if not self.k.AssignProcessToJobObject(job, int(popen._handle)):
            self.k.CloseHandle(job)
            return None
        return job

    def end_job(self, job):
        if job:
            self.k.TerminateJobObject(job, 1)

    def last_error(self):
        return self.ctypes.get_last_error()


class WindowsBackend(ProcessBackend):
    # The runner gets a console of its own, hidden (CREATE_NEW_CONSOLE with SW_HIDE); its children inherit that
    # console, so Ctrl+Break from the runner reaches a child's group. CREATE_NO_WINDOW would leave the runner without
    # a console its children share, and MariaDB would then only end through the job after the stop timeout.
    NEW_GROUP = getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0x200)
    NEW_CONSOLE = getattr(subprocess, "CREATE_NEW_CONSOLE", 0x10)
    BREAKAWAY = 0x01000000	# CREATE_BREAKAWAY_FROM_JOB: a runner outlives the stackctl that started it
    USE_SHOW_WINDOW = 0x1	# STARTF_USESHOWWINDOW
    SW_HIDE = 0

    def __init__(self):
        self.api = _WinApi()

    def _hidden(self):
        info = subprocess.STARTUPINFO()
        info.dwFlags |= self.USE_SHOW_WINDOW
        info.wShowWindow = self.SW_HIDE
        return info

    def spawn_detached(self, argv, env, cwd):
        flags = self.NEW_GROUP | self.NEW_CONSOLE
        streams = dict(stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            process = subprocess.Popen(argv, env=env, cwd=cwd, creationflags=flags | self.BREAKAWAY,
                                       startupinfo=self._hidden(), **streams)
        except OSError:	# stackctl itself runs in a job that allows no breakaway
            print("stackctl: started inside a job that allows no breakaway; the services end when that job ends",
                  file=sys.stderr)
            process = subprocess.Popen(argv, env=env, cwd=cwd, creationflags=flags, startupinfo=self._hidden(),
                                       **streams)
        return process.pid

    def is_alive(self, pid):
        return pid > 0 and self.api.is_alive(pid)

    def terminate(self, pid):
        if pid <= 0:
            return
        if not self.api.set_stop_event(pid):
            self.api.ctrl_break(pid)

    def kill(self, pid):
        # a runner's job is closed with it, and the job ends the command and what it started
        self.api.terminate_process(pid)

    def start_child(self, argv, env, cwd):
        popen = subprocess.Popen(argv, env=env, cwd=cwd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                 stderr=subprocess.STDOUT, creationflags=self.NEW_GROUP)
        child = WindowsChild(popen, self.api)
        if not child._job:
            # without its job the service could leave processes behind that no stop reaches: do not run it
            self.api.terminate_process(popen.pid)
            popen.wait()
            raise OSError(f"no job object for {argv[0]} (error {self.api.last_error()})")
        return child

    def on_stop_request(self, handler):
        import signal
        import threading
        event = self.api.own_stop_event()
        if event:
            def wait():
                if self.api.wait(event):
                    handler()
            threading.Thread(target=wait, daemon=True).start()
        signal.signal(signal.SIGINT, lambda *_: handler())
        signal.signal(signal.SIGBREAK, lambda *_: handler())


def default_backend():
    if sys.platform == "win32":
        return WindowsBackend()
    return PosixBackend()


def wait_until(condition, seconds, step=0.1):
    """True as soon as condition() is true, False after `seconds`."""
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if condition():
            return True
        time.sleep(step)
    return bool(condition())
