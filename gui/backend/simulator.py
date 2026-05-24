"""Subprocess wrapper around the Magi System C++ CLI.

The GUI talks to the simulator entirely through the same interactive prompt a
human would use. We spawn the ``magi_system`` binary, write commands into its
stdin, and read its stdout byte-by-byte until we see the ``Magi> `` prompt that
marks the end of a command's output.

Output is delivered to the GUI through Qt signals so the main thread never
blocks on IO.
"""

from __future__ import annotations

import os
import platform
import shutil
import subprocess
import threading
from collections import deque
from pathlib import Path
from typing import Deque, List, Optional, Tuple

from PyQt5.QtCore import QObject, pyqtSignal


PROMPT = b"Magi> "


def default_binary_path() -> Path:
    """Return the path the GUI thinks of as 'the simulator binary'.

    On Windows this is the native ``.exe`` if it exists; otherwise we fall
    back to the Linux ELF (which we will invoke via WSL at launch time).
    """
    here = Path(__file__).resolve().parents[2]
    if platform.system() == "Windows":
        win = here / "bin" / "windows" / "magi_system.exe"
        if win.exists():
            return win
        lin = here / "bin" / "linux" / "magi_system"
        if lin.exists():
            return lin
        return win  # report the expected location for a helpful error
    return here / "bin" / "linux" / "magi_system"


def _windows_path_to_wsl(p: Path) -> str:
    """Convert a Windows path (e.g. C:\\foo\\bar) into a WSL path (/mnt/c/foo/bar)."""
    s = str(p)
    drive, rest = os.path.splitdrive(s)
    if not drive:
        return s.replace("\\", "/")
    letter = drive.rstrip(":").lower()
    return f"/mnt/{letter}" + rest.replace("\\", "/")


def _resolve_launch_command(binary: Path) -> Tuple[List[str], Path]:
    """Decide how to spawn ``binary`` and pick a sensible CWD.

    Returns ``(argv, cwd)``. When we're on Windows and only have a Linux ELF
    available, we route the launch through ``wsl`` and translate paths.
    """
    here = Path(__file__).resolve().parents[2]

    is_windows = platform.system() == "Windows"
    is_elf_path = binary.parent.name == "linux"

    if is_windows and is_elf_path:
        if shutil.which("wsl") is None:
            raise FileNotFoundError(
                "Found only a Linux simulator binary but 'wsl' is not on PATH. "
                "Build a Windows binary or install WSL.")
        argv = ["wsl", _windows_path_to_wsl(binary)]
        return argv, here

    return [str(binary)], here


class SimulatorBackend(QObject):
    """Drive the C++ CLI binary as a subprocess.

    Signals
    -------
    log_line(str)          -- every line of stdout from the simulator.
    command_done(str, list[str])
                           -- emitted after a queued command's prompt returns;
                              carries the original command and the captured
                              output lines.
    started()              -- emitted once after the initial prompt appears.
    stopped(int)           -- emitted with the exit code when the process ends.
    error(str)             -- emitted when the backend fails to start or read.
    """

    log_line = pyqtSignal(str)
    command_done = pyqtSignal(str, list)
    started = pyqtSignal()
    stopped = pyqtSignal(int)
    error = pyqtSignal(str)

    def __init__(self, binary: Optional[Path] = None, parent: Optional[QObject] = None):
        super().__init__(parent)
        self._binary = Path(binary) if binary else default_binary_path()
        self._proc: Optional[subprocess.Popen] = None
        self._reader: Optional[threading.Thread] = None
        self._mu = threading.Lock()
        self._pending: Deque[str] = deque()
        self._current_cmd: Optional[str] = None
        self._current_lines: List[str] = []
        self._initialized = False

    # ------------------------------------------------------------------ lifecycle

    def binary_path(self) -> Path:
        return self._binary

    def translate_path_for_simulator(self, path: Path) -> str:
        """Render ``path`` in the form the simulator process expects.

        When the simulator is running through WSL we translate Windows paths
        like ``C:\\foo`` into their ``/mnt/c/foo`` equivalents so file IO from
        the simulator side keeps working.
        """
        p = Path(path)
        if platform.system() == "Windows" and self._binary.parent.name == "linux":
            return _windows_path_to_wsl(p)
        return str(p)

    def is_running(self) -> bool:
        return self._proc is not None and self._proc.poll() is None

    def start(self) -> bool:
        if not self._binary.exists():
            self.error.emit(
                f"Simulator binary not found at {self._binary}. "
                "Run 'make' first to build it."
            )
            return False
        try:
            argv, cwd = _resolve_launch_command(self._binary)
        except FileNotFoundError as exc:
            self.error.emit(str(exc))
            return False
        try:
            creationflags = 0
            if platform.system() == "Windows":
                creationflags = subprocess.CREATE_NO_WINDOW  # type: ignore[attr-defined]
            self._proc = subprocess.Popen(
                argv,
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                bufsize=0,
                cwd=str(cwd),
                creationflags=creationflags,
            )
        except OSError as exc:
            self.error.emit(f"Failed to launch simulator: {exc}")
            return False

        self._reader = threading.Thread(target=self._read_loop, daemon=True)
        self._reader.start()
        return True

    def stop(self) -> None:
        proc = self._proc
        if proc is None:
            return
        try:
            if proc.poll() is None:
                if proc.stdin and not proc.stdin.closed:
                    try:
                        proc.stdin.write(b"exit\n")
                        proc.stdin.flush()
                    except OSError:
                        pass
                try:
                    proc.wait(timeout=1.5)
                except subprocess.TimeoutExpired:
                    proc.terminate()
                    try:
                        proc.wait(timeout=1.5)
                    except subprocess.TimeoutExpired:
                        proc.kill()
        finally:
            self._proc = None

    # ------------------------------------------------------------------ command IO

    def send_command(self, command: str) -> None:
        """Queue a command for the simulator. Returns immediately."""
        cmd = command.strip()
        if not cmd:
            return
        with self._mu:
            self._pending.append(cmd)
        self._try_pump()

    def _try_pump(self) -> None:
        if not self.is_running():
            return
        with self._mu:
            if self._current_cmd is not None:
                return
            if not self._pending:
                return
            cmd = self._pending.popleft()
            self._current_cmd = cmd
            self._current_lines = []
        try:
            assert self._proc and self._proc.stdin
            self._proc.stdin.write((cmd + "\n").encode("utf-8"))
            self._proc.stdin.flush()
        except OSError as exc:
            self.error.emit(f"Failed to send command '{cmd}': {exc}")
            with self._mu:
                self._current_cmd = None

    # ------------------------------------------------------------------ reader loop

    def _read_loop(self) -> None:
        assert self._proc and self._proc.stdout
        buf = bytearray()
        try:
            while True:
                ch = self._proc.stdout.read(1)
                if not ch:
                    break
                if ch == b"\r":
                    continue
                if ch == b"\n":
                    self._handle_line(bytes(buf).decode("utf-8", errors="replace"))
                    buf.clear()
                    continue
                buf += ch
                if bytes(buf).endswith(PROMPT):
                    pre = bytes(buf)[: -len(PROMPT)]
                    if pre:
                        text = pre.decode("utf-8", errors="replace")
                        for line in text.splitlines():
                            self._handle_line(line)
                    buf.clear()
                    self._on_prompt()
        except (OSError, ValueError) as exc:
            self.error.emit(f"Reader thread error: {exc}")
        finally:
            code = self._proc.poll() if self._proc else -1
            self.stopped.emit(code if code is not None else -1)

    def _handle_line(self, line: str) -> None:
        if not line and self._current_cmd is None:
            return
        self.log_line.emit(line)
        with self._mu:
            if self._current_cmd is not None:
                self._current_lines.append(line)

    def _on_prompt(self) -> None:
        with self._mu:
            cmd = self._current_cmd
            lines = self._current_lines
            self._current_cmd = None
            self._current_lines = []

        if cmd is None:
            if not self._initialized:
                self._initialized = True
                self.started.emit()
        else:
            self.command_done.emit(cmd, lines)

        self._try_pump()
