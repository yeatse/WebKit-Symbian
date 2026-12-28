// A short record of what happens to the engine, in the program's own file.
#ifndef TRACE_H
#define TRACE_H

#include <e32std.h>

void Trace(const char* aText, TInt aValue = 0);
void TraceLine(const TDesC8& aLine);

#endif
