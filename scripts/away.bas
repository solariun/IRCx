' away.bas - while you are away (/away), keeps the private messages and
' highlights you get; /missed shows them, /back clears the list.
' Shows ON QUERY, ON TEXT with your nick, ON OWN-free state, aliases.

DIM SHARED missed$(), isAway

SUB Note(where$, nick$, text$)
    IF isAway THEN ARRAY.PUSH missed$, TIME$ + " " + where$ + " <" + nick$ + "> " + STRIP$(text$)
END SUB

SUB OnQuery(server$, nick$, text$)
    Note server$, nick$, text$
END SUB

SUB OnText(server$, channel$, nick$, text$)
    IF INSTR(LCASE$(text$), LCASE$(ME$)) > 0 THEN Note channel$, nick$, text$
END SUB

SUB OnNumeric(server$, code$, text$)
    IF code$ = "306" THEN isAway = TRUE          ' RPL_NOWAWAY
    IF code$ = "305" THEN isAway = FALSE         ' RPL_UNAWAY
END SUB

SUB Missed(args$, window$)
    IF ARRAY.SIZE(missed$) = 0 THEN ECHO "nothing missed" : EXIT SUB
    FOR m$ IN missed$
        ECHO m$
    NEXT
    REDIM missed$(-1)
END SUB

ON QUERY CALL OnQuery
ON TEXT CALL OnText
ON NUMERIC CALL OnNumeric
ALIAS "missed", "Missed", "/missed: what was said to you while away"
