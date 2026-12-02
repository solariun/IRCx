' greeter.bas - greets people who join, answers !hello and !help.
' Load: /script load greeter   (or put it in script.dir to load at start)
' Events: ON JOIN, ON TEXT.  Natives: SAY, ME$.

SUB OnJoin(server$, channel$, nick$, userhost$)
    IF nick$ = ME$ THEN EXIT SUB          ' not ourselves
    SAY channel$, "welcome to " + channel$ + ", " + nick$ + "!"
END SUB

SUB OnText(server$, channel$, nick$, text$)
    SELECT CASE LCASE$(TRIM$(text$))
    CASE "!hello"
        SAY channel$, "hello " + nick$ + ", I am " + ME$ + " on " + server$
    CASE "!help"
        SAY channel$, "commands: !hello !help !roll NdM !seen NICK"
    END SELECT
END SUB

ON JOIN CALL OnJoin
ON TEXT CALL OnText
