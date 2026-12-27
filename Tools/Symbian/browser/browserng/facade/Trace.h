// A short record of how the engine started, in c:\data\browserengine\facade.txt.
#ifndef FACADE_TRACE_H
#define FACADE_TRACE_H

#include <e32std.h>

void Trace(const char* aText, TInt aValue = 0);
// Which process this is, and what the phone has of the engine.
void TraceLoaded();
void TraceEngineFiles();

#endif
