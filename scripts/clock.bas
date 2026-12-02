' clock.bas - a timer: every hour, prints the time in the ircx window, and
' /uptime tells how long the script has been running.
' Shows EVERY (a repeating trigger), TIMER and FUNCTION formatting.

DIM SHARED started
started = TIMER

FUNCTION Duration$(s)
    h = INT(s / 3600) : m = INT((s MOD 3600) / 60)
    Duration$ = STR$(h) + " h " + STR$(m) + " min"
END FUNCTION

SUB Hourly
    PRINT "it is " + TIME$ + " (up " + Duration$(TIMER - started) + ")"
END SUB

SUB Uptime(args$, window$)
    ECHO "clock.bas has been running for " + Duration$(TIMER - started)
END SUB

EVERY 3600000 CALL Hourly AS "hourly"
ALIAS "uptime", "Uptime", "/uptime: how long the clock script has run"
