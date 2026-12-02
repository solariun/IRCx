' autoop.bas - gives operator status to trusted masks when they join, if we
' are an operator there.  /autoop lists them, /autoop add MASK adds one.
' Shows ALIAS, ISOP, MODE, WILDMATCH and SETTING$-free state in a script.

DIM SHARED trusted$()
ARRAY.PUSH trusted$, "*!*@trusted.example"

SUB OnJoin(server$, channel$, nick$, userhost$)
    IF nick$ = ME$ OR NOT ISOP(channel$, ME$) THEN EXIT SUB
    FOR m$ IN trusted$
        IF WILDMATCH(nick$ + "!" + userhost$, m$) THEN
            MODE channel$, "+o " + nick$
            EXIT SUB
        END IF
    NEXT
END SUB

SUB AutoOp(args$, window$)
    IF STARTSWITH(args$, "add ") THEN
        ARRAY.PUSH trusted$, TRIM$(MID$(args$, 5))
        ECHO "autoop: added " + TRIM$(MID$(args$, 5))
    ELSE
        ECHO "autoop masks: " + JOIN$(trusted$, ", ")
    END IF
END SUB

ON JOIN CALL OnJoin
ALIAS "autoop", "AutoOp", "/autoop [add MASK]: masks that get +o on join"
