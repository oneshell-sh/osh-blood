#!/usr/bin/env python3
"""Dogfood verification for `osh-blood zsh` against ~/.zshenv + ~/.zshrc.

Runs two sanitized checks with strict timeouts (never prints raw env values or
potential secrets, and never touches any installed `osh` binary):
  (a) Non-interactive `source ~/.zshenv && source ~/.zshrc`: exit rc, stderr
      error line count, elapsed ms, and sanitized blocker snippets.
  (b) Real interactive PTY `zsh -i` startup with sentinel command
      `echo __OSH_DOGFOOD_OK__` and `/proc/<pid>/stat` foreground `tpgid` check.
"""

import argparse
import fcntl
import os
import pty
import re
import select
import shutil
import subprocess
import sys
import tempfile
import termios
import time

SECRET_RE = re.compile(
    r"(?i)(token|secret|passwd|password|api[_-]?key|auth|bearer|credential|private[_-]?key)\s*[:=]\s*\S+"
)
ANSI_RE = re.compile(r"\x1b\[[0-?]*[ -/]*[@-~]")
ASSIGN_RE = re.compile(r"^\s*(?:export\s+)?[A-Za-z_][A-Za-z0-9_]*=")
BLOCKER_RE = re.compile(
    r"(?i)(error|not found|invalid|unsupported|syntax|unexpected|unknown|failed|cannot|no such)"
)


def sanitize_line(line: str) -> str:
    clean = ANSI_RE.sub("", line).replace("\r", "").strip()
    if not clean:
        return ""
    if SECRET_RE.search(clean):
        return "[redacted sensitive line]"
    if ASSIGN_RE.match(clean):
        name = clean.split("=", 1)[0].strip()
        return f"{name}=[redacted]"
    if "\\_ bash -c" in clean:
        return "[omz ps parent line redacted]"
    if len(clean) > 160:
        return clean[:157] + "..."
    return clean


def read_tpgid(pid: int) -> int:
    if not os.path.exists(f"/proc/{pid}/stat"):
        return -1
    with open(f"/proc/{pid}/stat", "r", encoding="utf-8") as f:
        data = f.read()
    rest = data.rsplit(")", 1)[1].split()
    return int(rest[5])


def collect_blockers(text: str, limit: int = 12) -> list[str]:
    out = []
    seen = set()
    for raw in text.splitlines():
        if not BLOCKER_RE.search(raw):
            continue
        s = sanitize_line(raw)
        if not s or s in seen:
            continue
        seen.add(s)
        out.append(s)
        if len(out) >= limit:
            break
    return out


def make_env(shell_path: str, home: str) -> dict[str, str]:
    return {
        "HOME": home,
        "PATH": os.environ.get("PATH", "/usr/bin:/bin"),
        "TERM": "xterm-256color",
        "USER": os.environ.get("USER", ""),
        "SHELL": shell_path,
    }


def report_component_health(stderr_text: str) -> None:
    components = [
        ("omz", r"(?i)oh my zsh|omz"),
        ("zoxide", r"(?i)\bzoxide\b"),
        ("starship", r"(?i)\bstarship\b"),
        ("atuin", r"(?i)\batuin\b"),
        ("mise", r"(?i)\bmise\b"),
        ("add-zsh-hook", r"(?i)\badd-zsh-hook\b"),
        ("compinit", r"(?i)\bcompinit\b"),
        ("zrecompile", r"(?i)\bzrecompile\b"),
    ]
    parts = []
    for name, pat in components:
        rx = re.compile(pat)
        hits = sum(
            1 for line in stderr_text.splitlines()
            if rx.search(line) and BLOCKER_RE.search(line)
        )
        status = "clean" if hits == 0 else f"err={hits}"
        parts.append(f"{name}:{status}")
    print("  components: " + " ".join(parts))


def check_source_rc(shell_path: str, home: str, timeout: float) -> tuple[int, int]:
    has_zshenv = os.path.exists(os.path.join(home, ".zshenv"))
    has_zshrc = os.path.exists(os.path.join(home, ".zshrc"))
    cmd = (
        '[ -f "$HOME/.zshenv" ] && source "$HOME/.zshenv"; '
        '[ -f "$HOME/.zshrc" ] && source "$HOME/.zshrc"'
    )
    t0 = time.monotonic()
    timed_out = False
    rc = -1
    stderr_text = ""
    try:
        res = subprocess.run(
            [shell_path, "zsh", "-f", "-c", cmd],
            env=make_env(shell_path, home),
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            timeout=timeout,
            check=False,
        )
        rc = res.returncode
        stderr_text = res.stderr.decode("utf-8", errors="replace")
    except subprocess.TimeoutExpired as exc:
        timed_out = True
        if exc.stderr:
            stderr_text = exc.stderr.decode("utf-8", errors="replace")
    elapsed_ms = (time.monotonic() - t0) * 1000.0
    stderr_lines = [l for l in stderr_text.splitlines() if l.strip()]
    blockers = collect_blockers(stderr_text)
    print(
        f"dogfood-source-rc: zshenv={has_zshenv} zshrc={has_zshrc} "
        f"timed_out={timed_out} rc={rc} elapsed_ms={elapsed_ms:.1f} "
        f"stderr_lines={len(stderr_lines)} unique_blockers={len(blockers)}"
    )
    report_component_health(stderr_text)
    for i, b in enumerate(blockers, 1):
        print(f"  source_blocker[{i}]: {b}")
    return len(blockers), len(stderr_lines)


def check_interactive_pty(shell_path: str, home: str, timeout: float, no_rcs: bool) -> bool:
    master_fd, slave_fd = pty.openpty()
    proc = None
    t0 = time.monotonic()
    buf = bytearray()
    timed_out = False
    sentinel_ok = False
    sentinel_sent = False
    tpgid_ok = False
    idle_tpgid = -1
    shell_pid = -1
    sentinel = b"__OSH_DOGFOOD_OK__"
    argv = [shell_path, "zsh", "-f", "-i"] if no_rcs else [shell_path, "zsh", "-i"]
    try:
        def preexec() -> None:
            os.setsid()
            fcntl.ioctl(slave_fd, termios.TIOCSCTTY, 0)

        proc = subprocess.Popen(
            argv,
            stdin=slave_fd,
            stdout=slave_fd,
            stderr=slave_fd,
            env=make_env(shell_path, home),
            close_fds=True,
            preexec_fn=preexec,
        )
        os.close(slave_fd)
        slave_fd = -1
        shell_pid = proc.pid

        deadline = t0 + timeout
        while time.monotonic() < deadline:
            if not sentinel_sent and (time.monotonic() - t0) >= 0.4:
                idle_tpgid = read_tpgid(shell_pid)
                tpgid_ok = (idle_tpgid == shell_pid) or (idle_tpgid == -1)
                try:
                    os.write(master_fd, b'echo __OSH_DOGFOOD"_"OK__; exit\n')
                    sentinel_sent = True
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
                if sentinel in buf:
                    sentinel_ok = True
                    # Once sentinel appears after `echo ...; exit`, let exit complete cleanly.
                    break
            if proc.poll() is not None:
                break

        if proc.poll() is None:
            try:
                proc.wait(timeout=1.0 if sentinel_ok else 0.05)
            except subprocess.TimeoutExpired:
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
    blockers = collect_blockers(text)
    label = "dogfood-pty-norcs" if no_rcs else "dogfood-pty-zshrc"
    print(
        f"{label}: sentinel_ok={sentinel_ok} tpgid_ok={tpgid_ok} "
        f"idle_tpgid={idle_tpgid} shell_pid={shell_pid} "
        f"timed_out={timed_out} rc={rc} elapsed_ms={elapsed_ms:.1f} "
        f"raw_bytes={len(buf)} unique_blockers={len(blockers)}"
    )
    for i, b in enumerate(blockers, 1):
        print(f"  pty_blocker[{i}]: {b}")
    return sentinel_ok and tpgid_ok and (not timed_out) and rc == 0 and len(blockers) == 0


def make_zsh_symlink(shell_path: str) -> tuple[str, str]:
    tmpdir = tempfile.mkdtemp(prefix="osh_dogfood_zbin_")
    zpath = os.path.join(tmpdir, "zsh")
    os.symlink(shell_path, zpath)
    return tmpdir, zpath


def check_parse_files(shell_path: str, home: str, timeout: float) -> tuple[int, int]:
    targets = [
        ("compaudit", "/usr/share/zsh/functions/Completion/compaudit"),
        ("compinit", "/usr/share/zsh/functions/Completion/compinit"),
        ("zrecompile", "/usr/share/zsh/functions/Misc/zrecompile"),
        ("oh-my-zsh.sh", os.path.join(home, ".oh-my-zsh/oh-my-zsh.sh")),
        ("git.plugin.zsh", os.path.join(home, ".oh-my-zsh/plugins/git/git.plugin.zsh")),
        (
            "zsh-autosuggestions.zsh",
            os.path.join(home, ".config/zsh-custom/plugins/zsh-autosuggestions/zsh-autosuggestions.zsh"),
        ),
        (
            "zsh-syntax-highlighting.zsh",
            os.path.join(home, ".config/zsh-custom/plugins/zsh-syntax-highlighting/zsh-syntax-highlighting.zsh"),
        ),
    ]
    zdir, zbin = make_zsh_symlink(shell_path)
    clean_count = 0
    total_count = 0
    failures = []
    try:
        for label, path in targets:
            if not os.path.exists(path):
                failures.append((label, "missing"))
                continue
            total_count += 1
            try:
                res = subprocess.run(
                    [zbin, "-f", "-n", path],
                    env=make_env(zbin, home),
                    stdin=subprocess.DEVNULL,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.PIPE,
                    timeout=timeout,
                    check=False,
                )
                if res.returncode == 0 and not res.stderr.strip():
                    clean_count += 1
                else:
                    err_text = res.stderr.decode("utf-8", errors="replace")
                    first = ""
                    for line in err_text.splitlines():
                        s = sanitize_line(line)
                        if s:
                            first = s
                            break
                    failures.append((label, f"rc={res.returncode} {first}".strip()))
            except subprocess.TimeoutExpired:
                failures.append((label, "timeout"))
    finally:
        shutil.rmtree(zdir, ignore_errors=True)
    print(f"parse_clean: {clean_count}/{total_count}")
    for label, detail in failures:
        print(f"  parse_fail[{label}]: {detail}")
    return clean_count, total_count


def check_extra_parse_files(shell_path: str, home: str, timeout: float) -> tuple[int, int, bool]:
    lib_dir = os.path.join(home, ".oh-my-zsh/lib")
    lib_paths = []
    if os.path.isdir(lib_dir):
        for name in sorted(os.listdir(lib_dir)):
            if name.endswith(".zsh"):
                lib_paths.append((f"lib/{name}", os.path.join(lib_dir, name)))
    main_hl = os.path.join(
        home,
        ".config/zsh-custom/plugins/zsh-syntax-highlighting/highlighters/main/main-highlighter.zsh",
    )

    zdir, zbin = make_zsh_symlink(shell_path)
    lib_clean = 0
    lib_total = 0
    lib_fails = []
    main_hl_clean = False
    main_hl_detail = ""
    try:
        for label, path in lib_paths:
            lib_total += 1
            try:
                res = subprocess.run(
                    [zbin, "-f", "-n", path],
                    env=make_env(zbin, home),
                    stdin=subprocess.DEVNULL,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.PIPE,
                    timeout=timeout,
                    check=False,
                )
                if res.returncode == 0 and not res.stderr.strip():
                    lib_clean += 1
                else:
                    err_text = res.stderr.decode("utf-8", errors="replace")
                    first = next((sanitize_line(l) for l in err_text.splitlines() if sanitize_line(l)), "")
                    lib_fails.append((label, f"rc={res.returncode} {first}".strip()))
            except subprocess.TimeoutExpired:
                lib_fails.append((label, "timeout"))

        if os.path.exists(main_hl):
            try:
                res = subprocess.run(
                    [zbin, "-f", "-n", main_hl],
                    env=make_env(zbin, home),
                    stdin=subprocess.DEVNULL,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.PIPE,
                    timeout=timeout,
                    check=False,
                )
                if res.returncode == 0 and not res.stderr.strip():
                    main_hl_clean = True
                else:
                    err_text = res.stderr.decode("utf-8", errors="replace")
                    first = next((sanitize_line(l) for l in err_text.splitlines() if sanitize_line(l)), "")
                    main_hl_detail = f"rc={res.returncode} {first}".strip()
            except subprocess.TimeoutExpired:
                main_hl_detail = "timeout"
        else:
            main_hl_detail = "missing"
    finally:
        shutil.rmtree(zdir, ignore_errors=True)

    print(f"omz_libs_clean: {lib_clean}/{lib_total}")
    for label, detail in lib_fails[:12]:
        print(f"  omz_lib_fail[{label}]: {detail}")
    print(f"main_hl_clean: {main_hl_clean}" + ("" if main_hl_clean else f" ({main_hl_detail})"))
    return lib_clean, lib_total, main_hl_clean


def time_startup_median(argv: list[str], env: dict[str, str], timeout: float, rounds: int = 3) -> float:
    samples = []
    for _ in range(rounds):
        mfd, sfd = pty.openpty()
        t0 = time.monotonic()
        proc = None
        try:
            def preexec() -> None:
                os.setsid()
                fcntl.ioctl(sfd, termios.TIOCSCTTY, 0)

            proc = subprocess.Popen(
                argv,
                env=env,
                stdin=sfd,
                stdout=sfd,
                stderr=sfd,
                close_fds=True,
                preexec_fn=preexec,
            )
            os.close(sfd)
            sfd = -1
            proc.wait(timeout=timeout)
            samples.append((time.monotonic() - t0) * 1000.0)
        except (OSError, subprocess.TimeoutExpired):
            if proc is not None and proc.poll() is None:
                proc.kill()
                proc.wait(timeout=2)
            return -1.0
        finally:
            if sfd >= 0:
                try:
                    os.close(sfd)
                except OSError:
                    pass
            try:
                os.close(mfd)
            except OSError:
                pass
    if not samples:
        return -1.0
    samples.sort()
    return samples[len(samples) // 2]


def time_exec_median(argv: list[str], env: dict[str, str], timeout: float, rounds: int = 3) -> float:
    samples = []
    for _ in range(rounds):
        t0 = time.monotonic()
        try:
            subprocess.run(
                argv,
                env=env,
                stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                timeout=timeout,
                check=False,
            )
            samples.append((time.monotonic() - t0) * 1000.0)
        except (OSError, subprocess.TimeoutExpired):
            return -1.0
    if not samples:
        return -1.0
    samples.sort()
    return samples[len(samples) // 2]


def print_startup_compare(shell_path: str, home: str, timeout: float) -> None:
    zdir, zbin = make_zsh_symlink(shell_path)
    rc_cmd = (
        '[ -f "$HOME/.zshenv" ] && source "$HOME/.zshenv"; '
        '[ -f "$HOME/.zshrc" ] && source "$HOME/.zshrc"'
    )
    try:
        osh_ms = time_startup_median([zbin, "-i", "-c", "exit"], make_env(zbin, home), timeout)
        osh_rc_ms = time_exec_median([zbin, "-f", "-c", rc_cmd], make_env(zbin, home), timeout)
        if os.path.exists("/usr/bin/zsh"):
            zsh_ms = time_startup_median(
                ["/usr/bin/zsh", "-i", "-c", "exit"], make_env("/usr/bin/zsh", home), timeout
            )
            zsh_rc_ms = time_exec_median(
                ["/usr/bin/zsh", "-f", "-c", rc_cmd], make_env("/usr/bin/zsh", home), timeout
            )
        else:
            zsh_ms = -1.0
            zsh_rc_ms = -1.0
    finally:
        shutil.rmtree(zdir, ignore_errors=True)
    osh_s = f"{osh_ms:.1f}ms" if osh_ms >= 0 else "n/a"
    zsh_s = f"{zsh_ms:.1f}ms" if zsh_ms >= 0 else "n/a"
    osh_rc_s = f"{osh_rc_ms:.1f}ms" if osh_rc_ms >= 0 else "n/a"
    zsh_rc_s = f"{zsh_rc_ms:.1f}ms" if zsh_rc_ms >= 0 else "n/a"
    print(f"startup_compare: osh={osh_s} zsh={zsh_s}")
    print(f"startup_compare_rc: osh_rc={osh_rc_s} zsh_rc={zsh_rc_s}")


def count_zombie_children(parent_pid: int) -> int:
    if not os.path.isdir("/proc"):
        return -1
    zombies = 0
    for name in os.listdir("/proc"):
        if not name.isdigit():
            continue
        try:
            with open(f"/proc/{name}/stat", "r", encoding="utf-8") as f:
                data = f.read()
            rest = data.rsplit(")", 1)[1].split()
            if int(rest[1]) == parent_pid and rest[0] == "Z":
                zombies += 1
        except (OSError, ValueError, IndexError):
            continue
    return zombies


def _drain_until(master_fd: int, marker: bytes, timeout: float) -> bytes:
    buf = bytearray()
    deadline = time.monotonic() + timeout
    while marker not in buf:
        rem = deadline - time.monotonic()
        if rem <= 0:
            raise TimeoutError(f"timeout waiting for {marker!r}")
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


def _wait_nonempty_file(path: str, timeout: float) -> str:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if os.path.exists(path):
            with open(path, "r", encoding="utf-8") as f:
                content = f.read().strip()
            if content:
                return content
        time.sleep(0.01)
    raise TimeoutError(f"timeout waiting for {os.path.basename(path)}")


def probe_tpgid_handover(
    bin_path: str, home: str, timeout: float, probe_path: str, tmpdir: str, tag: str
) -> str:
    info_path = os.path.join(tmpdir, f"{tag}.info")
    go_path = os.path.join(tmpdir, f"{tag}.go")
    mfd, sfd = pty.openpty()
    proc = None
    try:
        def preexec() -> None:
            os.setsid()
            fcntl.ioctl(sfd, termios.TIOCSCTTY, 0)

        proc = subprocess.Popen(
            [bin_path, "-f", "-i"],
            env=make_env(bin_path, home),
            stdin=sfd,
            stdout=sfd,
            stderr=sfd,
            close_fds=True,
            preexec_fn=preexec,
        )
        os.close(sfd)
        sfd = -1
        shell_pid = proc.pid

        os.write(mfd, b'echo READY"_"INIT\n')
        _drain_until(mfd, b"READY_INIT", timeout)
        idle_ok = read_tpgid(shell_pid) == shell_pid

        cmd = f'python3 {probe_path} {info_path} {go_path}; echo DONE"_{tag}"\n'
        os.write(mfd, cmd.encode("ascii"))
        fg_pid_s, fg_pgrp_s, fg_tc_s = _wait_nonempty_file(info_path, timeout).split()
        fg_pgrp, fg_tc = int(fg_pgrp_s), int(fg_tc_s)
        _ = int(fg_pid_s)
        live_tpgid = read_tpgid(shell_pid)
        handover_ok = fg_pgrp != shell_pid and live_tpgid == fg_pgrp and fg_tc == fg_pgrp

        with open(go_path, "w", encoding="utf-8") as f:
            f.write("go\n")
        _drain_until(mfd, f"DONE_{tag}".encode("ascii"), timeout)

        reclaimed_tpgid = read_tpgid(shell_pid)
        reclaim_deadline = time.monotonic() + 0.5
        while reclaimed_tpgid != shell_pid and time.monotonic() < reclaim_deadline:
            time.sleep(0.01)
            reclaimed_tpgid = read_tpgid(shell_pid)
        reclaim_ok = reclaimed_tpgid == shell_pid
        zombies = count_zombie_children(shell_pid)

        os.write(mfd, b"exit\n")
        proc.wait(timeout=min(timeout, 3.0))
        ok = idle_ok and handover_ok and reclaim_ok and zombies == 0
        status = "ok" if ok else "fail"
        return (
            f"{status}(idle={idle_ok},handover={handover_ok},"
            f"reclaim={reclaim_ok},zombies={zombies})"
        )
    except (OSError, ValueError, TimeoutError, subprocess.TimeoutExpired) as exc:
        return f"err({type(exc).__name__})"
    finally:
        if sfd >= 0:
            try:
                os.close(sfd)
            except OSError:
                pass
        try:
            os.close(mfd)
        except OSError:
            pass
        if proc is not None and proc.poll() is None:
            proc.kill()
            proc.wait(timeout=2)


def check_tpgid_compare(shell_path: str, home: str, timeout: float) -> bool:
    if not os.path.exists("/proc/self/stat"):
        print("tpgid_compare: skipped (no /proc)")
        return True
    zdir, zbin = make_zsh_symlink(shell_path)
    tmpdir = tempfile.mkdtemp(prefix="osh_dogfood_tpgid_")
    probe_path = os.path.join(tmpdir, "probe.py")
    try:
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
        osh_res = probe_tpgid_handover(zbin, home, timeout, probe_path, tmpdir, "osh")
        if os.path.exists("/usr/bin/zsh"):
            zsh_res = probe_tpgid_handover(
                "/usr/bin/zsh", home, timeout, probe_path, tmpdir, "zsh"
            )
        else:
            zsh_res = "n/a"
    finally:
        shutil.rmtree(tmpdir, ignore_errors=True)
        shutil.rmtree(zdir, ignore_errors=True)
    print(f"tpgid_compare: osh={osh_res} zsh={zsh_res}")
    return osh_res == "ok(idle=True,handover=True,reclaim=True,zombies=0)"


def print_startup_phase_profile(shell_path: str, home: str, timeout: float) -> None:
    zdir, zbin = make_zsh_symlink(shell_path)
    tmpdir = tempfile.mkdtemp(prefix="osh_dogfood_prof_")
    main_hl = os.path.join(
        home,
        ".config/zsh-custom/plugins/zsh-syntax-highlighting/highlighters/main/main-highlighter.zsh",
    )
    zcompdump = os.path.join(tmpdir, "zcompdump")
    env = make_env(zbin, home)
    phases = [
        ("zshenv", '[ -f "$HOME/.zshenv" ] && source "$HOME/.zshenv"', os.path.exists(os.path.join(home, ".zshenv"))),
        ("compinit", f'autoload -Uz compinit; compinit -C -d "{zcompdump}"', True),
        ("main_hl", f'source "{main_hl}"', os.path.exists(main_hl)),
        (
            "full_zshrc",
            '[ -f "$HOME/.zshenv" ] && source "$HOME/.zshenv"; [ -f "$HOME/.zshrc" ] && source "$HOME/.zshrc"',
            os.path.exists(os.path.join(home, ".zshrc")),
        ),
    ]
    parts = []
    try:
        for label, cmd, exists in phases:
            if not exists:
                parts.append(f"{label}=n/a")
                continue
            ms = time_exec_median([zbin, "-f", "-c", cmd], env, timeout)
            val = f"{ms:.1f}ms" if ms >= 0 else "n/a"
            parts.append(f"{label}={val}")
    finally:
        shutil.rmtree(tmpdir, ignore_errors=True)
        shutil.rmtree(zdir, ignore_errors=True)
    print("startup_phase_profile: " + " ".join(parts))


def check_title_osc_parity(shell_path: str, home: str, timeout: float) -> bool:
    termsupport = os.path.join(home, ".oh-my-zsh/lib/termsupport.zsh")
    if not os.path.exists("/usr/bin/zsh") or not os.path.exists(termsupport):
        print("title_osc_parity: skipped")
        return True
    cases = [
        ("precmd", "omz_termsupport_precmd"),
        ("preexec_ls", 'omz_termsupport_preexec "ls -la" "ls -la"'),
        (
            "preexec_cjk",
            'omz_termsupport_preexec "FOO=1 sudo echo 你好" "FOO=1 sudo echo 你好"',
        ),
    ]
    zdir, zbin = make_zsh_symlink(shell_path)
    passed = 0
    failures: list[str] = []
    try:
        env = make_env(zbin, home)
        env["TERM"] = "xterm-rex"
        for name, cmd in cases:
            osh_out = subprocess.run(
                [zbin, "-lic", cmd],
                env=env,
                capture_output=True,
                timeout=timeout,
            ).stdout
            zsh_out = subprocess.run(
                ["/usr/bin/zsh", "-lic", cmd],
                env=env,
                capture_output=True,
                timeout=timeout,
            ).stdout
            if osh_out == zsh_out and b"\\>" not in osh_out and b"\\<" not in osh_out:
                passed += 1
            else:
                failures.append(f"  title_mismatch[{name}]: osh={osh_out!r} zsh={zsh_out!r}")
    finally:
        shutil.rmtree(zdir, ignore_errors=True)
    print(f"title_osc_parity: {passed}/{len(cases)} clean")
    for line in failures:
        print(line)
    return passed == len(cases)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--shell", default="./osh-blood-release")
    parser.add_argument("--timeout", type=float, default=10.0)
    parser.add_argument(
        "--require-all-clean",
        action="store_true",
        help="Exit non-zero unless all real Zsh files parse cleanly",
    )
    parser.add_argument(
        "--max-source-blockers",
        type=int,
        default=None,
        help="Exit non-zero if dogfood-source-rc reports more than N unique blockers",
    )
    parser.add_argument(
        "--max-stderr-lines",
        type=int,
        default=None,
        help="Exit non-zero if dogfood-source-rc emits more than N non-empty stderr lines",
    )
    args = parser.parse_args()

    shell_path = os.path.abspath(args.shell)
    if not os.path.exists(shell_path):
        print(f"ERR: shell binary not found: {shell_path}", file=sys.stderr)
        return 2
    home = os.path.expanduser("~")
    clean_count, total_count = check_parse_files(shell_path, home, args.timeout)
    lib_clean, lib_total, main_hl_clean = check_extra_parse_files(shell_path, home, args.timeout)
    source_blockers, stderr_count = check_source_rc(shell_path, home, args.timeout)
    pty_norcs_ok = check_interactive_pty(shell_path, home, args.timeout, no_rcs=True)
    pty_zshrc_ok = check_interactive_pty(shell_path, home, args.timeout, no_rcs=False)
    print_startup_compare(shell_path, home, args.timeout)
    print_startup_phase_profile(shell_path, home, args.timeout)
    tpgid_ok = check_tpgid_compare(shell_path, home, args.timeout)
    title_osc_ok = check_title_osc_parity(shell_path, home, args.timeout)
    if args.require_all_clean and (
        total_count == 0
        or clean_count != total_count
        or (lib_total > 0 and lib_clean != lib_total)
        or not main_hl_clean
        or not title_osc_ok
        or not pty_norcs_ok
        or not pty_zshrc_ok
        or not tpgid_ok
    ):
        return 1
    if args.max_source_blockers is not None and source_blockers > args.max_source_blockers:
        return 1
    if args.max_stderr_lines is not None and stderr_count > args.max_stderr_lines:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
