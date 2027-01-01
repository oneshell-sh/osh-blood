#!/usr/bin/env bash
set -euo pipefail

ROOT="${1:-.}"
MAX_LOC="${OSH_BLOOD_MAX_LOC:-720}"
cd "$ROOT"

status=0

check_forbidden() {
  local dir="$1"
  local pattern="$2"
  local hint="$3"
  local extra_glob="${4:-}"
  if [ ! -d "$dir" ]; then
    echo "MISSING DIR: $dir" >&2
    status=1
    return
  fi
  local hits
  if [ -n "$extra_glob" ]; then
    hits="$(rg -n "$pattern" "$dir" --glob '*.blood' --glob "$extra_glob" | rg -v ':[0-9]+:[[:space:]]*//' || true)"
  else
    hits="$(rg -n "$pattern" "$dir" --glob '*.blood' --glob '!*_tests.blood' | rg -v ':[0-9]+:[[:space:]]*//' || true)"
  fi
  if [ -n "$hits" ]; then
    echo "FAIL: $dir matches forbidden /$pattern/ ($hint):" >&2
    echo "$hits" >&2
    status=1
  fi
}

# 1. Layer DAG boundaries
check_forbidden "osh/core" '\bosh\.(hir|pattern|parse|state|sys|jit|builtins|vm|zle)\b' "osh.core is the base layer with zero upward imports"
check_forbidden "osh/hir" '\bosh\.(pattern|parse|state|sys|jit|builtins|vm|zle)\b' "osh.hir may depend only on osh.core"
check_forbidden "osh/pattern" '\bosh\.(hir|parse|state|sys|jit|builtins|vm|zle)\b' "osh.pattern may depend only on osh.core"
check_forbidden "osh/parse" '\bosh\.(pattern|state|sys|jit|builtins|vm|zle)\b' "osh.parse may depend only on osh.core and osh.hir"
check_forbidden "osh/state" '\bosh\.(parse|sys|jit|builtins|vm|zle)\b' "osh.state may depend only on osh.core, osh.hir, and osh.pattern"
check_forbidden "osh/runtime/builtins" '\bosh\.(vm|jit|zle)\b' "route VM/JIT/ZLE operations through host callbacks rather than importing them in osh.builtins"
check_forbidden "osh/zle" '\bosh\.(vm|jit|builtins)\b' "osh.zle may depend only on osh.core and osh.sys"
check_forbidden "osh/jit" '\bosh\.(sys|state|pattern|parse|builtins|vm|zle)\b' "osh.jit may depend only on osh.core and osh.hir"
check_forbidden "osh/sys" '\bosh\.(hir|pattern|parse|state|jit|builtins|vm|zle)\b' "osh.sys may depend only on osh.core"

# 2. FFI / Unsafe confinement (allowed ONLY in osh/sys and osh/jit)
for dir in app osh/core osh/hir osh/pattern osh/parse osh/state osh/runtime osh/zle; do
  check_forbidden "$dir" 'std\.Unsafe|@export|@c_fn|extern service|\bffi:' "move FFI and std.Unsafe code into osh/sys or osh/jit" '*.blood'
done

# 3. Capability `provide { ... }` confinement (allowed only in app/, osh/sys test mocks, and *_tests.blood)
for dir in osh/core osh/hir osh/pattern osh/parse osh/state osh/runtime osh/zle osh/jit; do
  check_forbidden "$dir" '\bprovide\s*\{' "keep provide { ... } handlers in app/ or *_tests.blood"
done

# 4. File line-count cap (<= MAX_LOC lines per .blood file)
long_files="$(find app osh -name '*.blood' -exec wc -l {} + | awk -v cap="$MAX_LOC" '$1 > cap && $2 != "total" { print }')"
if [ -n "$long_files" ]; then
  echo "FAIL: .blood file(s) exceed ${MAX_LOC} lines (split by domain module):" >&2
  echo "$long_files" >&2
  status=1
fi

# 5. Zero `.unwrap(` calls in non-test production .blood files
unwrap_hits="$(rg -n '\.unwrap\(' app osh --glob '*.blood' --glob '!*_tests.blood' || true)"
if [ -n "$unwrap_hits" ]; then
  echo "FAIL: production .unwrap( call(s) found (handle Option/Result explicitly):" >&2
  echo "$unwrap_hits" >&2
  status=1
fi

# 6. Filename, symbol, test-title, and non-test comment hygiene
if ! python3 - <<'PY'
import re
import sys
from pathlib import Path

bad_name_pat = re.compile(r'^(?:w\d+_|wave\d*|codex|claude|gemini|challenger|audit_wave|phase\d+|finding\d+)', re.IGNORECASE)
bad_tok_pat = re.compile(r'\b(?:w\d{2,}|wave\d*|codex|claude|gemini|challenger|audit_wave|phase\d+|finding\d+)\b', re.IGNORECASE)
def_pat = re.compile(r'\b(?:fn|mod|struct|enum)\s+([A-Za-z_][A-Za-z0-9_]*)')
title_pat = re.compile(r'^\s*test\s+"([^"]*)"')

violations = []
for base in ("app", "osh"):
    for p in sorted(Path(base).rglob("*.blood")):
        if bad_name_pat.search(p.name):
            violations.append(f"FILENAME {p} (name by subsystem/behavior, not tool/wave)")
        is_test = p.name.endswith("_tests.blood")
        is_arm64 = str(p).startswith("osh/jit/arm64")
        for idx, line in enumerate(p.read_text(errors="replace").splitlines(), 1):
            code_part = line.split("//", 1)[0] if is_arm64 else line
            for m in def_pat.finditer(code_part):
                if bad_tok_pat.search(m.group(1)):
                    violations.append(f"SYMBOL {p}:{idx}: {m.group(1)} (name by behavior)")
            mt = title_pat.match(line)
            if mt and bad_tok_pat.search(mt.group(1)):
                violations.append(f"TEST_TITLE {p}:{idx}: {mt.group(1)}")
            if not is_test and not is_arm64:
                ci = line.find("//")
                if ci != -1 and bad_tok_pat.search(line[ci:]):
                    violations.append(f"COMMENT {p}:{idx}: {line[ci:].strip()[:100]}")

if violations:
    print("FAIL: hygiene violation(s):", file=sys.stderr)
    for v in violations[:40]:
        print(" ", v, file=sys.stderr)
    sys.exit(1)
PY
then
  status=1
fi

# 7. Single-source version literal guard (version lives only in app/multicall.blood::version_str)
version_hits="$(rg -n 'osh-blood [0-9]+\.[0-9]+\.[0-9]+|0\.1\.0-alpha\.' app osh --glob '*.blood' --glob '!app/multicall.blood' | rg -v ':[0-9]+:[[:space:]]*//' || true)"
if [ -n "$version_hits" ]; then
  echo "FAIL: duplicated version literal found outside app/multicall.blood (use version_str() from app/multicall.blood):" >&2
  echo "$version_hits" >&2
  status=1
fi

# 8. Negated dialect check guard (use DialectCaps / caps() instead of negative dialect branches)
neg_dialect_hits="$(rg -n 'dialect\s*!=\s*\.(?:Zsh|Bash|Posix)|!\s*\([^)]*dialect\s+(?:is|==)\s*\.(?:Zsh|Bash|Posix)' app osh --glob '*.blood' --glob '!*_tests.blood' --glob '!osh/core/dialect_caps.blood' | rg -v ':[0-9]+:[[:space:]]*//' || true)"
if [ -n "$neg_dialect_hits" ]; then
  echo "FAIL: negated dialect check(s) found (use DialectCaps / caps() instead of negative dialect branches):" >&2
  echo "$neg_dialect_hits" >&2
  status=1
fi

# 9. Explicit visibility guard (Blood treats bare top-level items as implicitly pub)
bare_vis_hits="$(rg -n '^(fn|struct|enum|const)\s+[A-Za-z_]' app osh --glob '*.blood' --glob '!*_tests.blood' || true)"
if [ -n "$bare_vis_hits" ]; then
  echo "FAIL: bare top-level declaration(s) found without pub/priv (write explicit pub or priv):" >&2
  echo "$bare_vis_hits" >&2
  status=1
fi

# 10. Blood v0.0.30 silent-clone collection & string-copy ratchets (zero regression across production code)
for dir in app osh/core osh/hir osh/pattern osh/parse osh/state osh/sys osh/runtime osh/jit osh/zle; do
  check_forbidden "$dir" '\b(Map|OrderedMap|Vec)\.(get|get_str|lookup|lookup_str|lookup_bytes|keys|values|entries|slice|append_cloned|filter|find|at_index|key_at|value_at)\s*\(|\bValue\.(get|at)\s*\(' "use *_view() / into_entries() / for_each instead of silent-clone stdlib helpers"
  check_forbidden "$dir" '\.(keys|values|entries|items|append_cloned|filter|find|at_index|key_at|value_at)\s*\(' "use *_view() / into_entries() / for_each instead of cloning collections"
  check_forbidden "$dir" '\.(contains|contains_str|contains_bytes|remove|shift_remove)\([^)]*\.clone\(' "pass borrowed key directly instead of cloning it"
  check_forbidden "$dir" '\bstd\.bytes\.of_str\(' "coerce str directly to [u8] instead of allocating with std.bytes.of_str()"
done

# 11. ProcessOps.waitpid() owner allowlist ratchet (confine waitpid calls to audited job/process owners)
waitpid_allowed="^(app/agent_mcp_bg\.blood|app/agent_mcp_worker\.blood|app/interactive\.blood|app/login_shell\.blood|app/setup\.blood|osh/runtime/builtins/job_reap\.blood|osh/runtime/builtins/kill_cmd\.blood|osh/runtime/builtins/wait_cmd\.blood|osh/runtime/vm/cmd_subst_spawn\.blood|osh/runtime/vm/exec_policy_vm\.blood|osh/runtime/vm/jobctl_exec\.blood|osh/runtime/vm/spawn_fast\.blood|osh/sys/world\.blood)$"
waitpid_bad="$(rg -l 'ProcessOps\.waitpid\(' app osh --glob '*.blood' --glob '!*_tests.blood' | sort | grep -vE "$waitpid_allowed" || true)"
if [ -n "$waitpid_bad" ]; then
  echo "FAIL: unallowed ProcessOps.waitpid() caller(s) found (route through reap_all_nonblocking / job_reap):" >&2
  echo "$waitpid_bad" >&2
  status=1
fi

# 12. EvalPolicy gate (forbid raw EvalPolicy-covered ZOPT_*/shopt.* reads outside option builtins)
eval_policy_allowed="^(osh/runtime/builtins/zsh_setopt\.blood|osh/runtime/builtins/zsh_compat\.blood)$"
eval_policy_bad="$(rg -n 'ZOPT_(KSHARRAYS|KSHZEROSUBSCRIPT|SHWORDSPLIT|GLOBSUBST|EXTENDEDGLOB|NULLGLOB|PROMPTSUBST|POSIXSTRINGS|CBASES|OCTALZEROES|REMATCHPCRE)|st\.core\.shopt\.(nullglob|nocaseglob|nocasematch)' osh/runtime --glob '*.blood' --glob '!*_tests.blood' | rg -v ':[0-9]+:[[:space:]]*//' | cut -d: -f1 | sort -u | grep -vE "$eval_policy_allowed" || true)"
if [ -n "$eval_policy_bad" ]; then
  echo "FAIL: raw EvalPolicy-covered option read(s) found in osh/runtime (use st.eval_policy()):" >&2
  echo "$eval_policy_bad" >&2
  status=1
fi

# 13. vm.jobs boundary gate (confine ProcessOps fork/execve/exit_raw/kill/waitpid and JobCtlOps to vm.jobs owners)
vm_jobs_allowed="^(osh/runtime/vm/cmd_subst_spawn\.blood|osh/runtime/vm/coproc\.blood|osh/runtime/vm/exec_policy_vm\.blood|osh/runtime/vm/jobctl_exec\.blood|osh/runtime/vm/pipeline_subshell\.blood|osh/runtime/vm/proc_subst_exec\.blood|osh/runtime/vm/redir\.blood|osh/runtime/vm/spawn_fast\.blood|osh/runtime/vm/zsh_multio\.blood)$"
vm_jobs_bad="$(rg -n 'ProcessOps\.(fork|execve|exit_raw|kill|waitpid)\(|JobCtlOps\.' osh/runtime/vm --glob '*.blood' --glob '!*_tests.blood' | rg -v ':[0-9]+:[[:space:]]*//' | cut -d: -f1 | sort -u | grep -vE "$vm_jobs_allowed" || true)"
if [ -n "$vm_jobs_bad" ]; then
  echo "FAIL: unallowed ProcessOps/JobCtlOps call(s) outside vm.jobs owners:" >&2
  echo "$vm_jobs_bad" >&2
  status=1
fi

# 14. vm.arith purity and domain-naming gate (ban *_slow/*_cold overflow files and non-arith side effects)
vm_overflow_files="$(find osh/runtime/vm -maxdepth 1 -type f \( -name '*_slow.blood' -o -name '*_cold.blood' \) | sort || true)"
if [ -n "$vm_overflow_files" ]; then
  echo "FAIL: overflow-named VM file(s) found (name by domain instead of *_slow/*_cold):" >&2
  echo "$vm_overflow_files" >&2
  status=1
fi
vm_arith_bad="$(rg -n 'osh\.sys\.(FsOps|TtyOps|SignalOps|JobCtlOps)\.|ProcessOps\.(fork|execve|exit_raw|kill|waitpid)\(|eval_cmd_subst|expand_proc_subst|exec_external' osh/runtime/vm --glob '*arith*.blood' --glob '!*_tests.blood' | rg -v ':[0-9]+:[[:space:]]*//' || true)"
if [ -n "$vm_arith_bad" ]; then
  echo "FAIL: non-arith side-effect call(s) found in vm.arith domain files:" >&2
  echo "$vm_arith_bad" >&2
  status=1
fi

# 15. Shared conformance manifest gate (single source of truth shared with oneshell-sh/osh)
if ! python3 "$ROOT/conformance/sync.py" --check; then
  status=1
fi

# 16. Raw dialect check ratchet (use DialectCaps / EvalPolicy / SyntaxPolicy instead of raw dialect branches)
MAX_RAW_DIALECT_CHECKS="${OSH_MAX_RAW_DIALECT_CHECKS:-466}"
if ! python3 - "$ROOT" "$MAX_RAW_DIALECT_CHECKS" <<'PY'
import pathlib, re, sys

root = pathlib.Path(sys.argv[1])
cap = int(sys.argv[2])
rx = re.compile(r'dialect\s*(?:is|==|!=)\s*\.(?:Zsh|Bash|Posix)')
excluded = {
    "osh/core/dialect_caps.blood",
    "osh/state/eval_policy.blood",
}
total = 0
for sub in ("app", "osh"):
    for p in (root / sub).rglob("*.blood"):
        rel = p.relative_to(root).as_posix()
        if rel in excluded or "tests" in p.parts or p.name.endswith("_tests.blood"):
            continue
        for line in p.read_text(errors="ignore").splitlines():
            if line.lstrip().startswith("//"):
                continue
            if rx.search(line):
                total += 1
if total > cap:
    print(f"FAIL: raw dialect checks {total} exceeds ratchet {cap}", file=sys.stderr)
    sys.exit(1)
print(f"raw_dialect_checks={total}/{cap}")
PY
then
  status=1
fi

if (( status == 0 )); then
  echo "OK: structural gates passed (layer DAG + FFI/provide + <= ${MAX_LOC} LOC + zero .unwrap( + hygiene + single-source version_str + DialectCaps + explicit pub/priv + silent-clone ratchets + waitpid owner gate + EvalPolicy gate + vm.jobs boundary gate + vm.arith/domain-naming gate + conformance manifest gate + raw_dialect_checks ratchet)"
fi
exit "$status"
