#!/usr/bin/env python3
"""Interactive PTY dogfood dry-run for `osh-blood zsh -i` against ~/.zshenv + ~/.zshrc.

Runs with a strict timeout, measures startup latency, and reports only
sanitized diagnostic categories/line snippets (never dumps raw environment
values or potential secrets). Never touches `/home/xus/.local/bin/osh`.
"""

import argparse
import fcntl
import os
import pty
import re
import select
import subprocess
import sys
import termios
import time

SECRET_RE = re.compile(
    r"(?i)(token|secret|passwd|password|api[_-]?key|auth|bearer|credential|private[_-]?key)\s*[:=]\s*\S+"
)
ANSI_RE = re.compile(r"\x1b\[[0-?]*[ -/]*[@-~]")
ASSIGN_RE = re.compile(r"^\s*(?:export\s+)?[A-Za-z_][A-Za-z0-9_]*=")


def sanitize_line(line: str) -> str:
    clean = ANSI_RE.sub("", line).replace("\r", "").strip()
    if not clean:
        return ""
    if SECRET_RE.search(clean):
        return "[redacted sensitive line]"
    # Avoid leaking raw env assignments (VAR=value) if echoed during startup.
    if ASSIGN_RE.match(clean):
        name = clean.split("=", 1)[0].strip()
        return f"{name}=[redacted]"
    if len(clean) > 160:
        return clean[:157] + "..."
    return clean


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--shell", default="./osh-blood-release")
    parser.add_argument("--timeout", type=float, default=10.0)
    parser.add_argument("--source-rc", action="store_true", help="Explicitly source ~/.zshenv and ~/.zshrc if startup does not auto-source them")
    args = parser.parse_args()

    shell_path = os.path.abspath(args.shell)
    if not os.path.exists(shell_path):
        print(f"ERR: shell binary not found: {shell_path}", file=sys.stderr)
        return 2

    home = os.path.expanduser("~")
    has_zshenv = os.path.exists(os.path.join(home, ".zshenv"))
    has_zshrc = os.path.exists(os.path.join(home, ".zshrc"))

    # Use a minimal sanitized env preserving only non-secret shell basics.
    env = {
        "HOME": home,
        "PATH": os.environ.get("PATH", "/usr/bin:/bin"),
        "TERM": os.environ.get("TERM", "xterm-256color"),
        "USER": os.environ.get("USER", ""),
        "SHELL": shell_path,
    }

    master_fd, slave_fd = pty.openpty()
    proc = None
    t0 = time.monotonic()
    buf = bytearray()
    timed_out = False
    prompt_ready = False
    marker = b"DOGFOOD_OK"
    marker_sent = False
    try:
        def preexec() -> None:
            os.setsid()
            fcntl.ioctl(slave_fd, termios.TIOCSCTTY, 0)

        proc = subprocess.Popen(
            [shell_path, "zsh", "-i"],
            stdin=slave_fd,
            stdout=slave_fd,
            stderr=slave_fd,
            env=env,
            close_fds=True,
            preexec_fn=preexec,
        )
        os.close(slave_fd)
        slave_fd = -1

        deadline = t0 + args.timeout
        while time.monotonic() < deadline:
            if not marker_sent and (time.monotonic() - t0) >= 0.4:
                try:
                    cmd = b""
                    if args.source_rc:
                        cmd = b'[ -f "$HOME/.zshenv" ] && source "$HOME/.zshenv"; [ -f "$HOME/.zshrc" ] && source "$HOME/.zshrc"; echo DOGFOOD"_"OK; exit\n'
                    else:
                        cmd = b'echo DOGFOOD"_"OK; exit\n'
                    os.write(master_fd, cmd)
                    marker_sent = True
                except OSError:
                    break
            rlist, _, _ = select.select([master_fd], [], [], 0.1)
            if rlist:
                try:
                    chunk = os.read(master_fd, 4096)
                except OSError:
                    break
                if not chunk:
                    break
                buf.extend(chunk)
                if marker in buf:
                    prompt_ready = True
            if proc.poll() is not None:
                break

        if proc.poll() is None:
            timed_out = True
            proc.kill()
            proc.wait(timeout=2)
    finally:
        if slave_fd >= 0:
            try:
                os.close(slave_fd)
            except OSError:
                pass
        try:
            os.close(master_fd)
        except OSError:
            pass

    elapsed_ms = (time.monotonic() - t0) * 1000.0
    rc = proc.returncode if proc is not None else -1
    text = bytes(buf).decode("utf-8", errors="replace")

    # Classify exact first blockers (error/warning/unsupported lines only).
    blocker_re = re.compile(
        r"(?i)(error|not found|invalid|unsupported|syntax|unexpected|unknown|failed|cannot|no such)"
    )
    blockers = []
    seen = set()
    for raw in text.splitlines():
        if not blocker_re.search(raw):
            continue
        s = sanitize_line(raw)
        if not s or s in seen:
            continue
        seen.add(s)
        blockers.append(s)
        if len(blockers) >= 12:
            break

    print(
        f"dogfood-zshrc: zshenv={has_zshenv} zshrc={has_zshrc} "
        f"prompt_ready={prompt_ready} timed_out={timed_out} "
        f"rc={rc} elapsed_ms={elapsed_ms:.1f} raw_bytes={len(buf)} "
        f"unique_blockers={len(blockers)}"
    )
    for i, b in enumerate(blockers, 1):
        print(f"  blocker[{i}]: {b}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
