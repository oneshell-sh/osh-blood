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


def run_pty_zle_check(shell_path: str, mode: str, expect_ghost: bool = False) -> tuple[bool, str]:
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

            # 3. Live multi-column Tab completion menu: LCP -> highlight -> Right -> accept -> execute
            os.write(master, b"echo al\t")
            out3a = wait_for_bytes(master, b"alpha_two", timeout=2.0)
            transcript.extend(out3a)
            if b"alpha_" not in out3a or b"alpha_one" not in out3a or b"alpha_two" not in out3a:
                return False, f"Tab completion menu failed to render candidates: got {out3a!r}"

            os.write(master, b"\t")
            out3b = wait_for_bytes(master, b"\x1b[7malpha_one\x1b[0m", timeout=2.0)
            transcript.extend(out3b)
            if b"\x1b[7malpha_one\x1b[0m" not in out3b:
                return False, f"Tab menu did not highlight first candidate: got {out3b!r}"

            os.write(master, b"\x1b[C")
            out3c = wait_for_bytes(master, b"\x1b[7malpha_two\x1b[0m", timeout=2.0)
            transcript.extend(out3c)
            if b"\x1b[7malpha_two\x1b[0m" not in out3c:
                return False, f"Right arrow did not move menu highlight: got {out3c!r}"

            os.write(master, b"\r")
            out3d = read_until_quiet(master, timeout=0.6, quiet=0.15)
            transcript.extend(out3d)
            if b"echo alpha_two" not in out3d:
                return False, f"Enter did not accept selected candidate: got {out3d!r}"

            os.write(master, b"\r")
            out3e = wait_for_bytes(master, b"alpha_two\r\n", timeout=2.0)
            transcript.extend(out3e)
            if b"alpha_two" not in out3e:
                return False, f"second Enter did not execute accepted line: got {out3e!r}"

            # 4. Also verify explicit inline redisplay via Ctrl-L keeps prompt alive.
            os.write(master, b"echo redisplay_ok\x0c\r")
            out4a = wait_for_bytes(master, b"redisplay_ok", timeout=2.0)
            transcript.extend(out4a)
            if b"redisplay_ok" not in out4a:
                return False, f"inline Ctrl-L redisplay failed: got {out4a!r}"

            # 5. History ghost-text suggestion sanity (must stay inline, zero clear-screen).
            os.write(master, b"echo ghost_demo\r")
            out5a = wait_for_bytes(master, b"ghost_demo", timeout=2.0)
            transcript.extend(out5a)
            os.write(master, b"echo gh")
            out5g = read_until_quiet(master, timeout=0.6, quiet=0.15)
            transcript.extend(out5g)
            if expect_ghost and b"\x1b[90m" not in out5g:
                return False, f"expected dim ANSI ghost text ESC[90m after history prefix: got {out5g!r}"
            os.write(master, b"\x1b[C\r")
            out5b = read_until_quiet(master, timeout=0.6, quiet=0.15)
            transcript.extend(out5b)
            if expect_ghost and b"ghost_demo" not in out5b:
                return False, f"Right arrow did not accept ghost suggestion: got {out5b!r}"

            # 6. Live PTY KillRing: Ctrl-A, Ctrl-K, Ctrl-Y, execute.
            os.write(master, b"echo kill_yank_ok\x01\x0b\x19\r")
            out6 = wait_for_bytes(master, b"kill_yank_ok\r\n", timeout=2.0)
            transcript.extend(out6)
            if b"kill_yank_ok" not in out6:
                return False, f"live Ctrl-K/Ctrl-Y kill ring failed: got {out6!r}"

            # 7. Live PTY bracketed-paste: embedded newline must NOT submit early.
            os.write(master, b"\x1b[200~echo bp_one\n#bp_two\x1b[201~")
            out7a = read_until_quiet(master, timeout=0.5, quiet=0.15)
            transcript.extend(out7a)
            if b"echo bp_one\r\n#bp_two" not in out7a or b"\r\nbp_one\r\n" in out7a:
                return False, f"bracketed paste did not stay verbatim without executing: got {out7a!r}"
            os.write(master, b"\x15echo bp_safe_ok\r")
            out7b = wait_for_bytes(master, b"bp_safe_ok\r\n", timeout=2.0)
            transcript.extend(out7b)
            if b"bp_safe_ok" not in out7b:
                return False, f"shell did not recover after bracketed paste: got {out7b!r}"

            # 8. Clean exit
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
            return True, "ok (prompt, arrows, ctrl-a/e/u/l/k/y, backspace, bracketed-paste, live tab menu nav+accept, inline no-clear)"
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
    ap.add_argument("--expect-ghost", action="store_true")
    args = ap.parse_args()
    if not os.path.exists(args.shell):
        print(f"SKIP: shell binary not found: {args.shell}")
        return 1
    ok, msg = run_pty_zle_check(args.shell, args.mode, expect_ghost=args.expect_ghost)
    tag = "PASS" if ok else "FAIL"
    print(f"{tag} [pty-zle {args.mode}]: {msg}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
