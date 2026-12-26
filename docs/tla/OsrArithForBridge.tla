---- MODULE OsrArithForBridge ----
EXTENDS Integers

\* Bounded model of Tier-1 vs OSR `for (( init; cond; step ))` execution:
\* `continue` jumps to `step_bb`, `break` jumps to `exit_bb` skipping `step_bb`,
\* and `DeoptDivZero` discards all dirty slot writes before falling back to Tier-1.

CONSTANTS
    ContinueSkipsStep,
    WritebackOnDivZero

VARIABLES
    i,
    s,
    refI,
    refS,
    dirty,
    pc,
    steps,
    divZeroDeopt

vars == <<i, s, refI, refS, dirty, pc, steps, divZeroDeopt>>

MaxIter == 3

TypeOK ==
    /\ i \in 0..5
    /\ s \in 0..10
    /\ refI \in 0..5
    /\ refS \in 0..10
    /\ dirty \in BOOLEAN
    /\ pc \in {"Header", "Body", "Step", "Exit", "Deopt"}
    /\ steps \in 0..5
    /\ divZeroDeopt \in BOOLEAN

Init ==
    /\ i = 0
    /\ s = 0
    /\ refI = 0
    /\ refS = 0
    /\ dirty = FALSE
    /\ pc = "Header"
    /\ steps = 0
    /\ divZeroDeopt = FALSE

HeaderTrue ==
    /\ pc = "Header"
    /\ i < MaxIter
    /\ pc' = "Body"
    /\ UNCHANGED <<i, s, refI, refS, dirty, steps, divZeroDeopt>>

HeaderFalse ==
    /\ pc = "Header"
    /\ i >= MaxIter
    /\ pc' = "Exit"
    /\ UNCHANGED <<i, s, refI, refS, dirty, steps, divZeroDeopt>>

BodyNormal ==
    /\ pc = "Body"
    /\ s' = s + i
    /\ refS' = refS + refI
    /\ dirty' = TRUE
    /\ pc' = "Step"
    /\ UNCHANGED <<i, refI, steps, divZeroDeopt>>

BodyContinue ==
    /\ pc = "Body"
    /\ refI' = refI + 1
    /\ IF ContinueSkipsStep
       THEN /\ pc' = "Header"
            /\ UNCHANGED <<i, s, refS, dirty, steps, divZeroDeopt>>
       ELSE /\ pc' = "Step"
            /\ i' = i
            /\ UNCHANGED <<s, refS, dirty, steps, divZeroDeopt>>

BodyBreak ==
    /\ pc = "Body"
    /\ pc' = "Exit"
    /\ UNCHANGED <<i, s, refI, refS, dirty, steps, divZeroDeopt>>

BodyDivZero ==
    /\ pc = "Body"
    /\ dirty' = TRUE
    /\ divZeroDeopt' = TRUE
    /\ pc' = "Deopt"
    /\ IF WritebackOnDivZero
       THEN /\ s' = s + 1
            /\ UNCHANGED <<i, refI, refS, steps>>
       ELSE UNCHANGED <<i, s, refI, refS, steps>>

StepIter ==
    /\ pc = "Step"
    /\ i' = i + 1
    /\ refI' = IF refI = i THEN refI + 1 ELSE refI
    /\ steps' = steps + 1
    /\ dirty' = TRUE
    /\ pc' = "Header"
    /\ UNCHANGED <<s, refS, divZeroDeopt>>

Next ==
    \/ HeaderTrue
    \/ HeaderFalse
    \/ BodyNormal
    \/ BodyContinue
    \/ BodyBreak
    \/ BodyDivZero
    \/ StepIter

Spec == Init /\ [][Next]_vars

FinalStateMatchesTier1 ==
    pc = "Exit" => (i = refI /\ s = refS)

NoWritebackOnDivZero ==
    pc = "Deopt" => (i = refI /\ s = refS)
====
