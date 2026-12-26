---- MODULE ZleAsyncWatchBridge ----
EXTENDS Integers, FiniteSets

\* Bounded model of the Zsh `zle -F` watch registry bridge across
\* `st.session.zsh.zle_fd_watches`, `editor.fd_watches`, `poll_and_plan_fd_watches`,
\* and `dispatch_fd_watch_items` (prevents silent eviction leaving stale user FDs).

CONSTANTS
    PruneBeforeDispatch,
    DropEvictionSync

VARIABLES
    shellWatches,
    editorWatches,
    evicted,
    plannedHup,
    notified,
    userVarSet,
    cbSucceeded,
    phase

vars == <<shellWatches, editorWatches, evicted, plannedHup, notified, userVarSet, cbSucceeded, phase>>

Fds == {10}

TypeOK ==
    /\ shellWatches \in SUBSET Fds
    /\ editorWatches \in SUBSET Fds
    /\ evicted \in SUBSET Fds
    /\ plannedHup \in SUBSET Fds
    /\ notified \in SUBSET Fds
    /\ userVarSet \in BOOLEAN
    /\ cbSucceeded \in BOOLEAN
    /\ phase \in {"Active", "Polled", "Planned", "Dispatched", "Done"}

Init ==
    /\ shellWatches = {10}
    /\ editorWatches = {10}
    /\ evicted = {}
    /\ plannedHup = {}
    /\ notified = {}
    /\ userVarSet = TRUE
    /\ cbSucceeded = TRUE
    /\ phase = "Active"

PollEvict ==
    /\ phase = "Active"
    /\ evicted' = {10}
    /\ phase' = "Polled"
    /\ IF PruneBeforeDispatch
       THEN editorWatches' = {}
       ELSE UNCHANGED editorWatches
    /\ UNCHANGED <<shellWatches, plannedHup, notified, userVarSet, cbSucceeded>>

PlanDispatch ==
    /\ phase = "Polled"
    /\ plannedHup' = evicted \intersect editorWatches
    /\ editorWatches' = editorWatches \ evicted
    /\ phase' = "Planned"
    /\ UNCHANGED <<shellWatches, evicted, notified, userVarSet, cbSucceeded>>

\* Callback receives `$1=fd $2=hup` and runs `zle -F $1` to unregister and clear user state.
DispatchWithUnregister ==
    /\ phase = "Planned"
    /\ IF 10 \in plannedHup
       THEN /\ notified' = notified \union {10}
            /\ IF 10 \in shellWatches
               THEN /\ shellWatches' = shellWatches \ {10}
                    /\ userVarSet' = FALSE
                    /\ cbSucceeded' = TRUE
               ELSE /\ cbSucceeded' = FALSE
                    /\ UNCHANGED <<shellWatches, userVarSet>>
       ELSE UNCHANGED <<notified, shellWatches, userVarSet, cbSucceeded>>
    /\ phase' = "Dispatched"
    /\ UNCHANGED <<editorWatches, evicted, plannedHup>>

\* Callback receives `$1=fd $2=hup` but leaves shellWatches unchanged.
DispatchWithoutUnregister ==
    /\ phase = "Planned"
    /\ IF 10 \in plannedHup
       THEN /\ notified' = notified \union {10}
            /\ userVarSet' = FALSE
       ELSE UNCHANGED <<notified, userVarSet>>
    /\ phase' = "Dispatched"
    /\ UNCHANGED <<shellWatches, editorWatches, evicted, plannedHup, cbSucceeded>>

\* Post-dispatch eviction sync removes any still-evicted fd not re-registered in editorWatches.
SyncEvictions ==
    /\ phase = "Dispatched"
    /\ IF DropEvictionSync
       THEN UNCHANGED shellWatches
       ELSE shellWatches' = shellWatches \ (evicted \ editorWatches)
    /\ phase' = "Done"
    /\ UNCHANGED <<editorWatches, evicted, plannedHup, notified, userVarSet, cbSucceeded>>

Next ==
    \/ PollEvict
    \/ PlanDispatch
    \/ DispatchWithUnregister
    \/ DispatchWithoutUnregister
    \/ SyncEvictions

Spec == Init /\ [][Next]_vars

EvictedFdMustNotifyHandler ==
    phase \in {"Dispatched", "Done"} => (evicted \subseteq notified)

CallbackUnregisterSucceeds ==
    cbSucceeded = TRUE

PostStepRegistryCoherent ==
    phase = "Done" => (shellWatches = editorWatches)
====
