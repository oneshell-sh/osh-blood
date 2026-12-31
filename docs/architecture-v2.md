# `osh-blood` architecture v2 (Shape A — living contract)

Adopted in `/pstack:architect` on `2026-12-30` to replace ad-hoc cross-file state access and
dialect branching with single-owner facades and an internal 5-domain `osh.vm` DAG.

## Baseline metrics (before Phase 1A, commit `main` after `#53`)

| Metric | Baseline |
| --- | ---: |
| `osh/state/zsh_state.blood` LOC | `718` (cap `720`) |
| `dialect is .Zsh` occurrences (non-test) | `474` across `85` files |
| `st.session.zsh` accesses (non-test) | `1,293` across `147` files |
| `st.core.scopes` accesses (non-test) | `2,010` |
| `*_slow` / `*_cold` / `*_compat` functions | `110` |
| `osh/runtime/vm` footprint | `121` files / `54,921` LOC |
| Production `ProcessOps.waitpid(` files | `9` files (`app/` + `osh/runtime/`) |

## Target single-owner facades (`osh.state`)

1. **`EvalPolicy` (`osh/state/eval_policy.blood`, `@derive(Copy, Eq, Show)`)**
   Single zero-allocation runtime policy snapshot replacing raw `dialect is .Zsh && opt_bit(...)` and `shopt.*` checks:
   ```blood
   pub struct EvalPolicy {
       pub one_based_arrays: bool
       pub ksh_zero_subscript: bool
       pub word_split_unquoted: bool
       pub glob_subst: bool
       pub extended_glob: bool
       pub null_glob: bool
       pub nocase_glob: bool
       pub nocase_match: bool
       pub patsub_replacement: bool
       pub prompt_subst: bool
       pub posix_strings: bool
       pub c_bases: bool
       pub octal_zeroes: bool
       pub rematch_pcre: bool
   }
   pub fn ShellState.eval_policy(st: ShellState) -> EvalPolicy
   ```
2. **`VarStore` (Phase 1B target)**
   Single write owner encapsulating `tied_vars`, `zgdbm`, `readonly`, `integer`, and special Zsh assoc hooks:
   ```blood
   pub struct WritePolicy { pub eval: EvalPolicy, pub allexport: bool, pub is_append: bool }
   pub enum WriteTarget { Scalar(Symbol), AssocElem(Symbol, ByteStr), IndexedElem(Symbol, i64) }
   pub fn VarStore.write(mut self, target: WriteTarget, move val: ByteStr, pol: WritePolicy) -> WriteOutcome fails { VarError }
   pub fn VarStore.read_view(self, sym: Symbol) -> Option<view VarCell>
   ```
3. **`ChildReaper` (Phase 1A entry + `waitpid` allowlist gate)**
   Single non-blocking reap entry point (`osh.builtins.reap_all_nonblocking`) called before prompts and command evaluation, backed by a static `scripts/check-structure.sh` allowlist confining all production `ProcessOps.waitpid(` calls to audited job/process-control owners.
4. **`ZshState` decomposition (`osh/state/zsh_state.blood` < 600 LOC)**
   Extract cohesive option-bit/emulate-baseline methods into sibling `osh/state/zsh_state_ops.blood` (Phase 1A), followed by cold hub extraction (`ZstyleHub`, `ZptyHub`, `AutoloadIndex`, `ZleBridgeState`) in Phase 1B.

## Target 5-domain `osh.vm` internal DAG (Phase 2)

```text
vm.arith   (integer/float math; VarStore + EvalPolicy only)
vm.expand  (word/param/tilde/glob expansion; VarStore + EvalPolicy + cmdsubst callback)
vm.jobs    (pipelines/subshells/procsub/ChildReaper; sole ProcessOps/JobCtlOps owner in VM)
vm.zmods   (compstate, region_highlight, prompt subst, mathfunc hooks)
vm.exec    (bytecode compiler, Tier-1 dispatch loop, OBC1 cache, Tier-2 OSR bridge)
```

## 4-phase migration roadmap

- **Phase 1 — Single-owner state facades:** `EvalPolicy` + `reap_all_nonblocking` + `waitpid` allowlist + `zsh_state.blood` split (Unit 1A), then `VarStore.write` + `OptionBank` encapsulation (Unit 1B).
- **Phase 2 — 5-domain `osh.vm` boundaries:** enforce internal sub-domain import rules and retire `_slow`/`_cold` overflow splits.
- **Phase 3 — Startup & OSR performance:** unified pre-interned script/autoload snapshot cache (target OMZ `116 ms -> <30 ms`) and `AssocSet`/`AssocGet` Tier-2 OSR lowering (closing `Z5` vs Rust).
- **Phase 4 — Dual-repo shared conformance:** consolidate PTY, MCP contract, dialect-isolation, and 9-scene benchmark harnesses into a single source of truth shared by `osh` and `osh-blood`.

## Deviation log

| Date | Unit | Deviation from sketch | Accepted by |
| --- | --- | --- | --- |
| 2026-12-30 | Phase 1A | `reap_all_nonblocking` placed in `osh/runtime/builtins/job_reap.blood` (reusing existing `reap_disowned_pids`, `reap_untracked_bg_pids`, `poll_jobs`) rather than moving job state into `osh/state` | Planned in Phase 1A |
| 2026-12-31 | Phase 1B-1 | Completed `EvalPolicy` migration across `53` `osh/runtime/` files (`146` `st.eval_policy()` sites; `st.session.zsh` non-test `1,293 -> 1,175`, `dialect is .Zsh` `474 -> 462`). Added static ratchet `#12` allowing only `zsh_setopt.blood` and `zsh_compat.blood`. | Verified locally |
| 2026-12-31 | Phase 1B-2 | Extracted `ZstyleHub`, `ZptyHub`, `ZleBridgeState`, and `AutoloadIndex` into `osh/state/zsh_hubs.blood` (`zsh_state.blood` `494 -> 458` LOC, `76 -> 59` fields; migrated `51` caller files). | Verified locally |
| 2026-12-31 | Phase 1B-3 | Extracted `OptionBank` into `osh/state/option_bank.blood` (`432` LOC), shrinking `zsh_state.blood` to `188` LOC (`59 -> 51` fields) and `zsh_state_ops.blood` to `95` LOC with `@inline(always)` forwarders on `ZshState`. | Verified locally |
| 2026-12-31 | Phase 1B-4 | Added `VarStore` facade (`osh/state/var_store.blood`) unifying `var_read_view`, `var_write`, `var_write_scalar`, `var_write_arith_int`, `effective_allexport`, and `set_cell_integer_attr`; migrated `arith.blood`, `arith_raw_eval.blood`, and `assign_exec.blood`. **Phase 1 complete.** | Verified locally |
| 2026-12-31 | Phase 2A | Confined VM `ProcessOps.(fork\|execve\|exit_raw\|kill\|waitpid)` and `JobCtlOps.*` calls to `9` audited `vm.jobs` files (moved `eval_cmd_subst` → `cmd_subst_spawn.blood`, `expand_proc_subst*` → `proc_subst_exec.blood`, `spawn_and_wait_login_ext`/`exec_external_opts`/`run_external_forked_simple`/`exec_direct_tail_or_exit` → `spawn_fast.blood`) and added static ratchet `#13`. | Verified locally |
| 2026-12-31 | Phase 2B | Retired all `5` VM `*_slow`/`*_cold` overflow filenames into domain-named files (`assign_special`, `exec_builtin_hooks`, `exec_simple_helpers`, `param_ops_modifiers`, `vm_dispatch_ops`) and added static ratchet `#14` (overflow-filename ban + `vm.arith` purity gate). **Phase 2 complete.** | Verified locally |
| 2026-12-31 | Phase 3 | Added Blood-native `osr_assoc.blood` specialized executor for hot associative-array `while`/`for ((;;))` loops (`AssocSet`/`AssocGet`, zero FFI/unsafe). 7-round `err=0`: `Z5_20k` `5.93 -> 3.20 ms` (`1.86×`, beats `osh-rust` `4.97 ms` by `1.55×`), `Z5_100k_same_key` `17.05 -> 4.42 ms` (`3.86×`, matches Rust `4.39 ms`), `Z5_100k_distinct` `25.39 -> 14.36 ms` (`1.77×`). **Phase 3 complete.** | Verified locally |
| 2026-12-31 | Phase 4 | Moved the `7` shared conformance/PTY/benchmark harnesses into `conformance/`, added unified `conformance/run.py` and SHA-256 drift gate `conformance/sync.py` + `MANIFEST.sha256`, added explicit `EDITION_CAPS` gating in `test-mcp-contract.py` (`audit_truncated_post_cap`, `zsh_sysopen_numeric_fd`, `modern_mcp_tasks`), synced byte-identically to `oneshell-sh/osh`, and wired CI + `check-structure.sh` in both repos. **Phase 4 / Architecture v2 complete.** | Verified locally |
