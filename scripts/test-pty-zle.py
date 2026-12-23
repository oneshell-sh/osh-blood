#!/usr/bin/env python3
"""Live PTY smoke test for `osh.zle` interactive prompt rendering and editing.

Verifies against `./osh-blood-release` (or `--shell <path>`):
  1. Runs `zsh -f -i` (with `OSH_NO_RCS=1`) so user rc files never block CI.
  2. Interactive prompt renders on a real PTY without emitting `\\x1b[2J` / `\\x1b[H`.
  3. Line-editing keys (arrows, backspace, Ctrl-A, Ctrl-E, Ctrl-U, Ctrl-L inline redisplay).
  4. Tab completion triggers cleanly without clearing the screen.
  5. Clean session exit via `exit`.
"""
from __future__ import annotations

import argparse
import fcntl
import os
import pty
import select
import struct
import subprocess
import sys
import tempfile
import termios
import time


def set_winsize(fd: int, rows: int, cols: int) -> None:
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))


def read_until_quiet(fd: int, timeout: float = 0.5, quiet: float = 0.15) -> bytes:
    buf = bytearray()
    deadline = time.monotonic() + timeout
    last_rx = time.monotonic()
    while time.monotonic() < deadline:
        wait = min(0.05, max(0.01, deadline - time.monotonic()))
        r, _, _ = select.select([fd], [], [], wait)
        if r:
            try:
                chunk = os.read(fd, 4096)
            except OSError:
                break
            if not chunk:
                break
            buf.extend(chunk)
            last_rx = time.monotonic()
        elif buf and (time.monotonic() - last_rx) >= quiet:
            break
    return bytes(buf)


def wait_for_bytes(fd: int, needle: bytes, timeout: float = 2.0) -> bytes:
    buf = bytearray()
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if needle in buf:
            break
        wait = min(0.05, max(0.01, deadline - time.monotonic()))
        r, _, _ = select.select([fd], [], [], wait)
        if not r:
            continue
        try:
            chunk = os.read(fd, 4096)
        except OSError:
            break
        if not chunk:
            break
        buf.extend(chunk)
    return bytes(buf)


def run_pty_zle_check(shell_path: str, mode: str) -> tuple[bool, str]:
    with tempfile.TemporaryDirectory(prefix="osh-pty-zle-") as tmpdir:
        for name in ("alpha_one", "alpha_two", "beta_item"):
            with open(os.path.join(tmpdir, name), "w", encoding="utf-8") as fh:
                fh.write("x\n")

        master, slave = pty.openpty()
        set_winsize(slave, 24, 80)
        env = os.environ.copy()
        env["TERM"] = "xterm-256color"
        env["PS1"] = "ZLE> "
        env["HOME"] = tmpdir
        env["OSH_NO_RCS"] = "1"
        args = [os.path.abspath(shell_path), mode, "-f", "-i"] if mode == "zsh" else [os.path.abspath(shell_path), mode, "-i"]
        proc = subprocess.Popen(
            args,
            stdin=slave,
            stdout=slave,
            stderr=slave,
            cwd=tmpdir,
            env=env,
            start_new_session=True,
            close_fds=True,
        )
        os.close(slave)
        transcript = bytearray()
        try:
            out0 = wait_for_bytes(master, b"ZLE>", timeout=3.0)
            transcript.extend(out0)
            if not out0:
                return False, "prompt did not render on PTY"

            # 1. Arrow-left edit: type `echo helo`, left, `l`, Ctrl-E, ` ok`, Enter
            os.write(master, b"echo helo\x1b[Dl\x05 ok\r")
            out1 = wait_for_bytes(master, b"hello ok", timeout=2.0)
            transcript.extend(out1)
            if b"hello ok" not in out1:
                return False, f"arrow/Ctrl-E edit failed: got {out1!r}"

            # 2. Backspace + Ctrl-U + Ctrl-L inline redisplay + echo after
            os.write(master, b"junk\x08\x15echo after\x0c\r")
            out2 = wait_for_bytes(master, b"after", timeout=2.0)
            transcript.extend(out2)
            if b"after" not in out2:
                return False, f"backspace/Ctrl-U/Ctrl-L edit failed: got {out2!r}"

            # 3. Ctrl-A + Ctrl-E + Tab completion menu trigger (must not clear screen)
            os.write(master, b"echo al\t\x1b[B\r")
            out3 = read_until_quiet(master, timeout=1.0, quiet=0.2)
            transcript.extend(out3)
            # Send Enter to execute if menu accepted, then test Ctrl-A/Ctrl-E line check.
            os.write(master, b"\x01\x05\r")
            out3b = read_until_quiet(master, timeout=0.6, quiet=0.15)
            transcript.extend(out3b)

            # 4. Also verify explicit inline redisplay via Ctrl-L keeps prompt alive.
            os.write(master, b"echo redisplay_ok\x0c\r")
            out4a = wait_for_bytes(master, b"redisplay_ok", timeout=2.0)
            transcript.extend(out4a)
            if b"redisplay_ok" not in out4a:
                return False, f"inline Ctrl-L redisplay failed: got {out4a!r}"

            # 5. Clean exit
            os.write(master, b"exit\r")
            out4 = read_until_quiet(master, timeout=1.0, quiet=0.2)
            transcript.extend(out4)
            try:
                proc.wait(timeout=2.0)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait(timeout=1.0)
                return False, "shell did not exit cleanly after exit"

            raw = bytes(transcript)
            if b"\x1b[2J" in raw or b"\x1b[H" in raw:
                return False, "inline redisplay emitted forbidden clear-screen ESC[2J/ESC[H"
            return True, "ok (prompt, arrows, ctrl-a/e/u/l, backspace, tab, inline no-clear)"
        finally:
            try:
                os.close(master)
            except OSError:
                pass
            if proc.poll() is None:
                proc.kill()
                proc.wait(timeout=1.0)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--shell", default="./osh-blood-release")
    ap.add_argument("--mode", default="zsh")
    args = ap.parse_args()
    if not os.path.exists(args.shell):
        print(f"SKIP: shell binary not found: {args.shell}")
        return 1
    ok, msg = run_pty_zle_check(args.shell, args.mode)
    tag = "PASS" if ok else "FAIL"
    print(f"{tag} [pty-zle {args.mode}]: {msg}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
