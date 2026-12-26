---- MODULE Obc1CacheCoherence ----
EXTENDS Integers

\* Bounded model of `OBC1` bytecode cache admission (`ver`, `dialect`, `aliasFp`, `mtime`).

CONSTANTS
    IgnoreVersionMismatch,
    IgnoreAliasFp

VARIABLES
    cacheVer,
    cacheDialect,
    cacheAliasFp,
    cacheMtime,
    curVer,
    curDialect,
    curAliasFp,
    curMtime,
    hit

vars == <<cacheVer, cacheDialect, cacheAliasFp, cacheMtime, curVer, curDialect, curAliasFp, curMtime, hit>>

TypeOK ==
    /\ cacheVer \in {3, 4}
    /\ curVer \in {3, 4}
    /\ cacheDialect \in {0, 1}
    /\ curDialect \in {0, 1}
    /\ cacheAliasFp \in {0, 1}
    /\ curAliasFp \in {0, 1}
    /\ cacheMtime \in {1, 2}
    /\ curMtime \in {1, 2}
    /\ hit \in BOOLEAN

Init ==
    /\ cacheVer = 4
    /\ cacheDialect = 0
    /\ cacheAliasFp = 0
    /\ cacheMtime = 1
    /\ curVer = 4
    /\ curDialect = 0
    /\ curAliasFp = 0
    /\ curMtime = 1
    /\ hit = FALSE

UpgradeVersion ==
    /\ curVer' = IF curVer = 4 THEN 3 ELSE 4
    /\ hit' = FALSE
    /\ UNCHANGED <<cacheVer, cacheDialect, cacheAliasFp, cacheMtime, curDialect, curAliasFp, curMtime>>

SwitchDialect ==
    /\ curDialect' = 1 - curDialect
    /\ hit' = FALSE
    /\ UNCHANGED <<cacheVer, cacheDialect, cacheAliasFp, cacheMtime, curVer, curAliasFp, curMtime>>

ChangeAlias ==
    /\ curAliasFp' = 1 - curAliasFp
    /\ hit' = FALSE
    /\ UNCHANGED <<cacheVer, cacheDialect, cacheAliasFp, cacheMtime, curVer, curDialect, curMtime>>

ModifyFile ==
    /\ curMtime' = IF curMtime = 1 THEN 2 ELSE 1
    /\ hit' = FALSE
    /\ UNCHANGED <<cacheVer, cacheDialect, cacheAliasFp, cacheMtime, curVer, curDialect, curAliasFp>>

ProbeCache ==
    /\ LET verOk == IgnoreVersionMismatch \/ (cacheVer = curVer)
           diaOk == cacheDialect = curDialect
           aliasOk == IgnoreAliasFp \/ (cacheAliasFp = curAliasFp)
           mtimeOk == cacheMtime = curMtime
       IN hit' = (verOk /\ diaOk /\ aliasOk /\ mtimeOk)
    /\ UNCHANGED <<cacheVer, cacheDialect, cacheAliasFp, cacheMtime, curVer, curDialect, curAliasFp, curMtime>>

Next ==
    \/ UpgradeVersion
    \/ SwitchDialect
    \/ ChangeAlias
    \/ ModifyFile
    \/ ProbeCache

Spec == Init /\ [][Next]_vars

NeverExecutesStaleCache ==
    hit => (cacheVer = curVer /\ cacheDialect = curDialect /\ cacheAliasFp = curAliasFp /\ cacheMtime = curMtime)
====
