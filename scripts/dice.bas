' dice.bas - "!roll 2d6" in a channel rolls dice and says the result.
' Shows SPLIT, VAL, RND, string building and TRY / CATCH.

RANDOMIZE

FUNCTION Roll$(spec$)
    DIM parts
    parts = SPLIT(LCASE$(spec$), "d")
    IF ARRAY.SIZE(parts) <> 2 THEN ERROR "write NdM, e.g. 2d6"
    n = VAL(parts(0)) : sides = VAL(parts(1))
    IF n < 1 OR n > 20 OR sides < 2 OR sides > 1000 THEN ERROR "1-20 dice of 2-1000 sides"
    total = 0 : shown$ = ""
    FOR i = 1 TO n
        r = RND(sides)
        total = total + r
        IF i > 1 THEN shown$ = shown$ + " + "
        shown$ = shown$ + STR$(r)
    NEXT
    Roll$ = shown$ + " = " + STR$(total)
END FUNCTION

SUB OnText(server$, channel$, nick$, text$)
    IF NOT STARTSWITH(LCASE$(text$), "!roll") THEN EXIT SUB
    spec$ = TRIM$(MID$(text$, 6))
    IF spec$ = "" THEN spec$ = "1d6"
    TRY
        SAY channel$, nick$ + " rolls " + spec$ + ": " + Roll$(spec$)
    CATCH e$
        SAY channel$, nick$ + ": " + e$
    END TRY
END SUB

ON TEXT CALL OnText
