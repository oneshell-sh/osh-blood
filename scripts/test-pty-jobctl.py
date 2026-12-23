#!/usr/bin/env python3
"""Live PTY foreground job-control verification for osh-blood.

Spawns an interactive shell on a real PTY slave (controlling terminal via
setsid + TIOCSCTTY) and checks `/proc/<shell_pid>/stat` `tpgid` across:
  1. normal external command
  2. `command <ext>`
  3. `(exec <ext>)`
verifying that the foreground child receives a distinct process group as
controlling-TTY owner while running, and that the shell reclaims `tpgid`
back to its own PID afterward.
"""

import argparse
import fcntl
import os
import pty
import select
import shutil
import subprocess
import sys
import tempfile
import termios
import time


def read_tpgid(pid: int) -> int:
    with open(f"/proc/{pid}/stat", "r", encoding="utf-8") as f:
        data = f.read()
    rest = data.rsplit(")", 1)[1].split()
    # Field index 5 after comm: state(0), ppid(1), pgrp(2), session(3), tty_nr(4), tpgid(5)
    return int(rest[5])


def drain_until(master_fd: int, marker: bytes, timeout: float = 5.0) -> bytes:
    buf = bytearray()
    deadline = time.monotonic() + timeout
    while marker not in buf:
        rem = deadline - time.monotonic()
        if rem <= 0:
            raise TimeoutError(
                f"timed out waiting for {marker!r}; got={bytes(buf)!r}"
            )
        rlist, _, _ = select.select([master_fd], [], [], min(rem, 0.2))
        if rlist:
            try:
                chunk = os.read(master_fd, 4096)
            except OSError:
                break
            if not chunk:
                break
            buf.extend(chunk)
    return bytes(buf)


def wait_file(path: str, timeout: float = 5.0) -> str:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if os.path.exists(path):
            with open(path, "r", encoding="utf-8") as f:
                content = f.read().strip()
            if content:
                return content
        time.sleep(0.01)
    raise TimeoutError(f"timed out waiting for file {path}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--shell",
        default="./osh-blood-release",
        help="Path to osh-blood binary",
    )
    args = parser.parse_args()
    shell_path = os.path.abspath(args.shell)
    if not os.path.exists(shell_path):
        print(f"SKIP/ERR: shell binary not found: {shell_path}", file=sys.stderr)
        return 2
    if not os.path.exists("/proc/self/stat"):
        print("SKIP: /proc not available on this OS")
        return 0

    tmpdir = tempfile.mkdtemp(prefix="osh_pty_jobctl_")
    master_fd, slave_fd = pty.openpty()
    proc = None
    try:
        def preexec() -> None:
            os.setsid()
            fcntl.ioctl(slave_fd, termios.TIOCSCTTY, 0)

        proc = subprocess.Popen(
            [shell_path, "-i"],
            stdin=slave_fd,
            stdout=slave_fd,
            stderr=slave_fd,
            close_fds=True,
            preexec_fn=preexec,
        )
        os.close(slave_fd)
        slave_fd = -1
        shell_pid = proc.pid

        os.write(master_fd, b'echo READY"_"INIT\n')
        drain_until(master_fd, b"READY_INIT")

        idle_tpgid = read_tpgid(shell_pid)
        if idle_tpgid != shell_pid:
            raise AssertionError(
                f"idle shell tpgid={idle_tpgid} != shell_pid={shell_pid}"
            )
        print(f"ok [idle]: tpgid={idle_tpgid} == shell_pid={shell_pid}")

        probe_path = os.path.join(tmpdir, "probe.py")
        with open(probe_path, "w", encoding="utf-8") as f:
            f.write(
                "import os, sys, time\n"
                "info_path, go_path = sys.argv[1], sys.argv[2]\n"
                "with open(info_path, 'w', encoding='utf-8') as out:\n"
                "    out.write(f'{os.getpid()} {os.getpgrp()} {os.tcgetpgrp(0)}\\n')\n"
                "deadline = time.monotonic() + 5.0\n"
                "while not os.path.exists(go_path) and time.monotonic() < deadline:\n"
                "    time.sleep(0.01)\n"
            )

        cases = [
            ("normal_ext", "python3"),
            ("command_ext", "command python3"),
            ("exec_ext", "exec python3"),
        ]

        for label, prefix in cases:
            info_path = os.path.join(tmpdir, f"{label}.info")
            go_path = os.path.join(tmpdir, f"{label}.go")
            done_tag = f"DONE_{label}".encode("ascii")

            if label == "exec_ext":
                cmd = f'({prefix} {probe_path} {info_path} {go_path}); echo DONE"_{label}"\n'
            else:
                cmd = f'{prefix} {probe_path} {info_path} {go_path}; echo DONE"_{label}"\n'

            os.write(master_fd, cmd.encode("ascii"))
            raw_info = wait_file(info_path)
            fg_pid_s, fg_pgrp_s, fg_tcgetpgrp_s = raw_info.split()
            fg_pid, fg_pgrp, fg_tcgetpgrp = (
                int(fg_pid_s),
                int(fg_pgrp_s),
                int(fg_tcgetpgrp_s),
            )
            live_tpgid = read_tpgid(shell_pid)

            with open(go_path, "w", encoding="utf-8") as f:
                f.write("go\n")

            drain_until(master_fd, done_tag)
            after_tpgid = read_tpgid(shell_pid)
            reclaim_deadline = time.monotonic() + 0.5
            while after_tpgid != shell_pid and time.monotonic() < reclaim_deadline:
                time.sleep(0.01)
                after_tpgid = read_tpgid(shell_pid)

            if fg_pgrp == shell_pid:
                raise AssertionError(
                    f"[{label}] fg child stayed in shell pgrp {shell_pid}"
                )
            if live_tpgid != fg_pgrp:
                raise AssertionError(
                    f"[{label}] /proc tpgid={live_tpgid} != fg_pgrp={fg_pgrp} "
                    f"(fg_pid={fg_pid}, fg_tcgetpgrp={fg_tcgetpgrp}, shell_pid={shell_pid})"
                )
            if fg_tcgetpgrp != fg_pgrp:
                raise AssertionError(
                    f"[{label}] child tcgetpgrp(0)={fg_tcgetpgrp} != fg_pgrp={fg_pgrp}"
                )
            if after_tpgid != shell_pid:
                raise AssertionError(
                    f"[{label}] reclaimed tpgid={after_tpgid} != shell_pid={shell_pid}"
                )
            print(
                f"ok [{label}]: fg_pid={fg_pid} fg_pgrp={fg_pgrp} "
                f"live_tpgid={live_tpgid} reclaimed_tpgid={after_tpgid}"
            )

        os.write(master_fd, b"exit\n")
        rc = proc.wait(timeout=5)
        if rc != 0:
            raise AssertionError(f"shell exited with non-zero rc={rc}")
        print("PASS: 3/3 live PTY foreground tpgid checks passed")
        return 0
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
        if proc is not None and proc.poll() is None:
            proc.kill()
            proc.wait(timeout=5)
        shutil.rmtree(tmpdir, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
