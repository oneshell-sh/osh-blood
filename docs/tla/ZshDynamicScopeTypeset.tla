---- MODULE ZshDynamicScopeTypeset ----
EXTENDS Integers

\* Bounded model of Zsh `typeset -g` (dynamic enclosing scope) vs
\* Bash `declare -g` (always frame 0), plus `local` isolation on frame pop.

CONSTANTS
    GlobalSkipsEnclosingZsh,
    LocalLeaksToGlobal

VARIABLES
    dialect,
    depth,
    frameVal

vars == <<dialect, depth, frameVal>>

Vals == {0, 1, 2}

\* frameVal[0] = global, frameVal[1] = outer fn local (-1 means absent), frameVal[2] = inner fn local
TypeOK ==
    /\ dialect \in {"Zsh", "Bash"}
    /\ depth \in 0..2
    /\ frameVal \in [0..2 -> {-1, 0, 1, 2}]

Init ==
    /\ dialect \in {"Zsh", "Bash"}
    /\ depth = 0
    /\ frameVal = [f \in 0..2 |-> IF f = 0 THEN 0 ELSE -1]

PushOuterLocal ==
    /\ depth = 0
    /\ depth' = 1
    /\ frameVal' = [frameVal EXCEPT ![1] = 1]
    /\ UNCHANGED dialect

PushInner ==
    /\ depth = 1
    /\ depth' = 2
    /\ UNCHANGED <<dialect, frameVal>>

DeclareLocalInner ==
    /\ depth = 2
    /\ frameVal' = IF LocalLeaksToGlobal
                   THEN [frameVal EXCEPT ![0] = 2, ![2] = 2]
                   ELSE [frameVal EXCEPT ![2] = 2]
    /\ UNCHANGED <<dialect, depth>>

AssignGlobalFlag ==
    /\ depth = 2
    /\ frameVal[2] = -1
    /\ LET target == IF dialect = "Zsh" /\ ~GlobalSkipsEnclosingZsh /\ frameVal[1] /= -1
                     THEN 1
                     ELSE 0
       IN frameVal' = [frameVal EXCEPT ![target] = 2]
    /\ UNCHANGED <<dialect, depth>>

PopInner ==
    /\ depth = 2
    /\ depth' = 1
    /\ frameVal' = [frameVal EXCEPT ![2] = -1]
    /\ UNCHANGED dialect

Next ==
    \/ PushOuterLocal
    \/ PushInner
    \/ DeclareLocalInner
    \/ AssignGlobalFlag
    \/ PopInner

Spec == Init /\ [][Next]_vars

LocalNeverMutatesOuterOnPop ==
    (depth = 1 /\ frameVal[1] /= -1) => (frameVal[0] = 0 \/ dialect = "Bash" \/ (dialect = "Zsh" /\ GlobalSkipsEnclosingZsh))

ZshTypesetGTargetsEnclosingDynamic ==
    (dialect = "Zsh" /\ frameVal[1] = 1 /\ frameVal[2] = -1) => (frameVal[0] = 0)

BashDeclareGTargetsFrameZero ==
    (dialect = "Bash" /\ frameVal[1] /= -1) => (frameVal[1] = 1)
====
