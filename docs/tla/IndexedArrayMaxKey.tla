---- MODULE IndexedArrayMaxKey ----
EXTENDS Integers, FiniteSets

\* Bounded model of `VarCell.{indexed_hint_len, indexed_max_key}` coherence
\* across `Insert`, `Append`, `Unset`, `SetIndexed`, `Clear`, and `QueryMax`.

CONSTANTS
    SkipInvalidateOnMaxUnset,
    SkipUpdateOnInsert,
    SkipResetOnSetIndexed

VARIABLES
    elems,
    hintLen,
    maxKey

vars == <<elems, hintLen, maxKey>>

Keys == 0..4

MaxOf(S) ==
    CHOOSE m \in S : \A k \in S : k <= m

TypeOK ==
    /\ elems \in SUBSET Keys
    /\ hintLen \in 0..5
    /\ maxKey \in 0..5

Init ==
    /\ elems = {}
    /\ hintLen = 0
    /\ maxKey = 0

Insert(k) ==
    /\ k \in Keys
    /\ LET oldLen == Cardinality(elems)
           wasValid == (oldLen = 0) \/ (hintLen = oldLen)
           newElems == elems \union {k}
       IN
       /\ elems' = newElems
       /\ IF SkipUpdateOnInsert
          THEN /\ hintLen' = Cardinality(newElems)
               /\ UNCHANGED maxKey
          ELSE IF wasValid
               THEN /\ maxKey' = IF oldLen = 0 \/ k > maxKey THEN k ELSE maxKey
                    /\ hintLen' = Cardinality(newElems)
               ELSE /\ hintLen' = 0
                    /\ maxKey' = 0

Append ==
    /\ LET nextK == IF elems = {} THEN 0
                    ELSE IF hintLen = Cardinality(elems) /\ hintLen > 0
                         THEN maxKey + 1
                         ELSE MaxOf(elems) + 1
       IN
       /\ nextK \in Keys
       /\ elems' = elems \union {nextK}
       /\ maxKey' = nextK
       /\ hintLen' = Cardinality(elems \union {nextK})

Unset(k) ==
    /\ k \in elems
    /\ LET newElems == elems \ {k}
           newLen == Cardinality(newElems)
       IN
       /\ elems' = newElems
       /\ IF SkipInvalidateOnMaxUnset
          THEN /\ hintLen' = newLen
               /\ UNCHANGED maxKey
          ELSE IF newLen = 0 \/ k = maxKey
               THEN /\ hintLen' = 0
                    /\ maxKey' = 0
               ELSE IF hintLen = newLen + 1
                    THEN /\ hintLen' = newLen
                         /\ UNCHANGED maxKey
                    ELSE /\ hintLen' = 0
                         /\ maxKey' = 0

SetIndexed(S) ==
    /\ S \in SUBSET Keys
    /\ elems' = S
    /\ IF SkipResetOnSetIndexed
       THEN UNCHANGED <<hintLen, maxKey>>
       ELSE /\ hintLen' = 0
            /\ maxKey' = 0

Clear ==
    /\ elems' = {}
    /\ hintLen' = 0
    /\ maxKey' = 0

QueryMax ==
    /\ IF elems = {}
       THEN /\ hintLen' = 0
            /\ maxKey' = 0
       ELSE /\ hintLen' = Cardinality(elems)
            /\ maxKey' = MaxOf(elems)
    /\ UNCHANGED elems

Next ==
    \/ (\E k \in Keys : Insert(k))
    \/ Append
    \/ (\E k \in Keys : Unset(k))
    \/ (\E S \in SUBSET {0, 1, 2} : SetIndexed(S))
    \/ Clear
    \/ QueryMax

Spec == Init /\ [][Next]_vars

CacheCoherent ==
    (hintLen > 0 /\ hintLen = Cardinality(elems)) => (elems /= {} /\ maxKey = MaxOf(elems))

NegIndexMatchesSpec ==
    LET cachedOpt == IF elems = {} THEN -1
                     ELSE IF hintLen = Cardinality(elems) /\ hintLen > 0
                          THEN maxKey
                          ELSE MaxOf(elems)
        specOpt == IF elems = {} THEN -1 ELSE MaxOf(elems)
    IN cachedOpt = specOpt
====
