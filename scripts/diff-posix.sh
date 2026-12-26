#!/bin/sh
# Differential test suite comparing ./osh-blood against POSIX sh on stdout and exit status.
set -u

# Reference POSIX shell: prefer GNU bash --posix for consistent POSIX abort/nounset
# semantics across distros where /bin/sh may be dash (Ubuntu/Debian) or bash (Arch).
if [ -n "${DIFF_POSIX_REF_SH:-}" ]; then
    run_ref() { "$DIFF_POSIX_REF_SH" -c "$@"; }
elif command -v bash >/dev/null 2>&1; then
    run_ref() { bash --posix -c "$@"; }
else
    run_ref() { /bin/sh -c "$@"; }
fi

BIN="${1:-./osh-blood}"
if [ ! -x "$BIN" ]; then
    echo "error: binary not executable: $BIN" >&2
    exit 2
fi
BIN="$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")"

PASS=0
FAIL=0
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

run_case() {
    name="$1"
    script="$2"
    shift 2

    ref_out="$TMP/ref.out"
    got_out="$TMP/got.out"
    (cd "$TMP" && run_ref "$script" "$@" >"$ref_out" 2>/dev/null)
    ref_rc=$?
    (cd "$TMP" && "$BIN" -c "$script" "$@" >"$got_out" 2>/dev/null)
    got_rc=$?

    if [ "$ref_rc" -eq "$got_rc" ] && cmp -s "$ref_out" "$got_out"; then
        PASS=$((PASS + 1))
    else
        FAIL=$((FAIL + 1))
        echo "FAIL: $name"
        if [ "$ref_rc" -ne "$got_rc" ]; then
            echo "  exit: ref=$ref_rc got=$got_rc"
        fi
        if ! cmp -s "$ref_out" "$got_out"; then
            echo "  ref stdout: $(cat "$ref_out" | tr '\n' '|')"
            echo "  got stdout: $(cat "$got_out" | tr '\n' '|')"
        fi
    fi
}

run_case_nonzero() {
    name="$1"
    script="$2"
    shift 2

    ref_out="$TMP/ref.out"
    got_out="$TMP/got.out"
    (cd "$TMP" && run_ref "$script" "$@" >"$ref_out" 2>/dev/null)
    ref_rc=$?
    (cd "$TMP" && "$BIN" -c "$script" "$@" >"$got_out" 2>/dev/null)
    got_rc=$?

    if [ "$ref_rc" -ne 0 ] && [ "$got_rc" -ne 0 ] && cmp -s "$ref_out" "$got_out"; then
        PASS=$((PASS + 1))
    else
        FAIL=$((FAIL + 1))
        echo "FAIL: $name"
        if [ "$ref_rc" -eq 0 ] || [ "$got_rc" -eq 0 ]; then
            echo "  exit (expected both non-zero): ref=$ref_rc got=$got_rc"
        fi
        if ! cmp -s "$ref_out" "$got_out"; then
            echo "  ref stdout: $(cat "$ref_out" | tr '\n' '|')"
            echo "  got stdout: $(cat "$got_out" | tr '\n' '|')"
        fi
    fi
}

# 1. Quoting & escaping
run_case "single_quote" "echo 'hello \$WORLD \"a\"'"
run_case "double_quote_escape" "x=42; echo \"val=\$x \\\"q\\\" \\\\ \""
run_case "backslash_continuation" "echo hel\\
lo"

# 2. Variables, export, unset, readonly
run_case "var_assign_and_unset" 'a=10; echo "$a"; unset a; echo "[$a]"'
run_case "export_to_child" 'export MY_OSH_TEST=exported_val; /bin/sh -c "echo \$MY_OSH_TEST"'
run_case_nonzero "readonly_rejects_write" 'readonly R=1; echo "$R"; R=2; echo "after=$R"'

# 3. Special parameters
run_case "positional_params" 'echo "$#|$0|$1|$2|$3"' sh_name alpha "beta gamma" delta
run_case "at_vs_star" 'for x in "$@"; do echo "[$x]"; done' _ one "two three" four
run_case "last_status" 'false; echo $?; true; echo $?'

# 4. Parameter expansions
run_case "param_default" 'unset U; E=""; echo "${U:-d}|${U-d}|${E:-d}|${E-d}"'
run_case "param_assign_default" 'unset U; echo "${U:=assigned}"; echo "$U"'
run_case "param_alt" 'unset U; S=ok; E=""; echo "${U:+x}|${S:+x}|${E:+x}|${E+x}"'
run_case "param_length" 'v=abcdef; echo "${#v}"'
run_case "param_trim_prefix" 'p=/a/b/c.tar.gz; echo "${p#*/}|${p##*/}"'
run_case "param_trim_suffix" 'p=/a/b/c.tar.gz; echo "${p%.*}|${p%%.*}"'
run_case_nonzero "param_error_if_unset" 'unset U; echo "${U:?missing}"'

# 5. Arithmetic
run_case "arith_precedence" 'echo $((1 + 2 * 3 - (4 / 2) + 7 % 4))'
run_case "arith_bitwise_cmp" 'echo $(((6 & 3) | (1 << 3))) $((5 > 3)) $((5 == 4))'
run_case "arith_ternary_assign" 'a=5; echo $((a += 3)) $((a > 7 ? 10 : 20)) $a'
run_case "arith_dollar_var" 'x=7; y=3; echo $(($x * $y + 1))'
run_case_nonzero "arith_div_zero" 'echo $((1 / 0))'

# 6. Command substitution
run_case "cmdsubst_nested" 'echo "$(echo inner-$(echo deep))"'
run_case "cmdsubst_backtick" 'echo `echo backtick`'
run_case "cmdsubst_strip_nl" 'x=$(printf "a\nb\n\n\n"); echo "[$x]"'
run_case "assign_cmdsubst_status" 'x=$(false); echo $?'

# 7. Pipelines, lists, negation
run_case "pipeline_3stage" 'printf "a\nb\nc\n" | tr a-z A-Z | wc -l | tr -d " "'
run_case "and_or_short_circuit" 'false && echo no || echo yes; true && echo ok || echo bad'
run_case "pipeline_negate" '! false; echo $?; ! true; echo $?'

# 8. Redirections & FD restoration
run_case "redir_write_append_read" 'echo one > f.txt; echo two >> f.txt; cat < f.txt'
run_case "redir_2_to_1" 'sh -c "echo out; echo err >&2" 2>&1 | sort'
run_case "redir_heredoc_expand" 'v=world; cat <<EOF
hello $v
EOF'
run_case "redir_heredoc_quoted" 'v=world; cat <<'"'"'EOF'"'"'
hello $v
EOF'
run_case "redir_heredoc_strip_tabs" 'cat <<-EOF
	indented
EOF'
run_case "redir_restore_after_compound" '{ echo inside; } > out.txt; echo after; cat out.txt'

# 9. Control flow
run_case "if_elif_else" 'for n in 1 2 3; do if [ "$n" = 1 ]; then echo one; elif [ "$n" = 2 ]; then echo two; else echo other; fi; done'
run_case "while_and_until" 'i=0; while [ "$i" -lt 3 ]; do echo "w$i"; i=$((i+1)); done; until [ "$i" -eq 0 ]; do echo "u$i"; i=$((i-1)); done'
run_case "for_implicit_args" 'for a; do echo "arg=$a"; done' _ x y z
run_case "case_glob_alt" 'for w in cat dog bird; do case "$w" in c*|d*) echo "pet:$w" ;; *) echo "other:$w" ;; esac; done'
run_case "break_2_and_continue" 'for i in 1 2 3; do for j in a b c; do [ "$j" = b ] && continue; echo "$i$j"; [ "$i" = 2 ] && break 2; done; done'
run_case "subshell_isolation" 'x=outer; (x=inner; cd /; echo "$x:$(pwd)"); echo "$x"'

# 10. Functions
run_case "func_recursion_local" 'fact() { if [ "$1" -le 1 ]; then r=1; return 0; fi; local n="$1"; fact $((n-1)); r=$((r*n)); }; fact 6; echo "$r"'

# 11. Builtins
run_case "builtin_test_expr" '[ "ab" = "ab" -a 10 -gt 2 ] && echo yes || echo no; [ -z "" -o "a" = "b" ] && echo ok'
run_case "builtin_printf" 'printf "%s=%04d(%x)\n" a 7 255 b 12 16'
run_case "builtin_read_ifs" 'printf "foo,bar,baz\n" | { IFS=, read a b c; echo "$a|$b|$c"; }'
run_case "builtin_shift_set" 'set -- a b c d; shift 2; echo "$#|$1|$2"'
run_case "builtin_set_e" 'set -e; true; echo before; false; echo after'
run_case_nonzero "builtin_set_u" 'set -u; echo "$UNDEF_OSH_VAR"; echo after'
run_case "builtin_eval" 'name=greeting; greeting=hi; eval "echo \$$name"'
run_case "builtin_dot_source" 'echo "SRC_V=ok" > src.sh; . ./src.sh; echo "$SRC_V"'
run_case "builtin_cd_pwd_dash" 'mkdir -p d1/d2; cd d1/d2; cd - >/dev/null; [ "$(pwd)" = "'"$TMP"'" ] && echo back'
run_case "builtin_umask" 'umask 027; umask'
run_case "builtin_trap_exit" 'trap "echo bye" EXIT; echo hi'
run_case "builtin_exec" 'exec echo replaced'
run_case "builtin_command_v" 'command -v echo; command -v /bin/sh'
run_case "builtin_bg_wait" '(exit 7) & p=$!; wait "$p"; echo $?'

# 12. Globbing & noglob
run_case "glob_match_sorted" 'mkdir -p g; touch g/b.txt g/a.txt g/c.log; echo g/*.txt; echo g/?.log'
run_case "glob_noglob" 'set -f; echo g/*.txt'

# 13. Tier-2 x86-64 OSR JIT hot-loop parity (>32 iterations)
run_case "osr_sum_500" 'i=0; s=0; while [ "$i" -lt 500 ]; do s=$((s + i)); i=$((i + 1)); done; echo "$i:$s"'
run_case "osr_cond_write_never_taken" 'unset UNSET_COND; i=0; s=0; while [ "$i" -lt 100 ]; do if [ "$i" -gt 200 ]; then UNSET_COND=99; fi; s=$((s + 1)); i=$((i + 1)); done; echo "$s:${UNSET_COND-unset}"'
run_case "osr_cond_write_taken" 'unset COND_HIT; i=0; while [ "$i" -lt 100 ]; do if [ "$i" -eq 75 ]; then COND_HIT=$((i * 2)); fi; i=$((i + 1)); done; echo "$i:${COND_HIT-unset}"'
run_case "osr_until_bitwise" 'i=0; acc=0; until [ "$i" -ge 80 ]; do acc=$((acc | (i & 7))); i=$((i + 2)); done; echo "$i:$acc"'
run_case "osr_break_and_continue" 'i=0; s=0; while [ "$i" -lt 200 ]; do i=$((i + 1)); [ "$((i % 2))" -eq 0 ] && continue; s=$((s + i)); [ "$i" -eq 99 ] && break; done; echo "$i:$s"'
run_case_nonzero "osr_deopt_div_zero" 'i=0; while [ "$i" -lt 60 ]; do d=$((40 - i)); q=$((100 / d)); i=$((i + 1)); done; echo "$q"'
run_case_nonzero "osr_bail_readonly" 'readonly RO=10; i=0; while [ "$i" -lt 50 ]; do RO=20; i=$((i + 1)); done; echo "$RO"'
run_case_nonzero "osr_bail_nounset" 'set -u; i=0; while [ "$i" -lt 50 ]; do x=$((NO_SUCH_VAR + 1)); i=$((i + 1)); done; echo "$x"'

echo "POSIX differential summary: passed=$PASS failed=$FAIL total=$((PASS + FAIL))"
[ "$FAIL" -eq 0 ]
