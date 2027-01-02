// Writes where a thread of the engine faulted to crash.txt, next to log.txt:
// a browser only sees KERN-EXEC 3, and starts the engine again, which
// replaces the log. Tools/Symbian/scripts/symbolize-crash.py reads it.
#pragma once

void CrashReportStart(const char* aDirectory);
