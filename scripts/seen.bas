' seen.bas - remembers when each nick last spoke; "!seen NICK" answers.
' Shows DIM SHARED arrays that grow (ARRAY.PUSH) and a FUNCTION search.

DIM SHARED nicks$(), times$(), said$()

FUNCTION Find(nick$)
    Find = -1
    FOR i = 0 TO UBOUND(nicks$)
        IF LCASE$(nicks$(i)) = LCASE$(nick$) THEN Find = i : EXIT FOR
    NEXT
END FUNCTION

SUB Remember(nick$, text$)
    i = Find(nick$)
    IF i < 0 THEN
        ARRAY.PUSH nicks$, nick$
        ARRAY.PUSH times$, DATE$ + " " + TIME$
        ARRAY.PUSH said$, text$
    ELSE
        times$(i) = DATE$ + " " + TIME$
        said$(i) = text$
    END IF
END SUB

SUB OnText(server$, channel$, nick$, text$)
    IF STARTSWITH(LCASE$(text$), "!seen ") THEN
        who$ = TRIM$(MID$(text$, 7))
        i = Find(who$)
        IF i < 0 THEN
            SAY channel$, "I have not seen " + who$
        ELSE
            SAY channel$, who$ + " was last seen " + times$(i) + " saying: " + STRIP$(said$(i))
        END IF
        EXIT SUB
    END IF
    Remember nick$, text$
END SUB

ON TEXT CALL OnText
