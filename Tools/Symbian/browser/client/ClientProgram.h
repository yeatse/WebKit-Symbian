// What the client library asks the program, or the DLL, that contains it.
#ifndef CLIENT_PROGRAM_H
#define CLIENT_PROGRAM_H

#include <e32std.h>

// An EngineProtocol::TClient.
TInt ClientKind();
// Where Trace() writes.
TPtrC ClientTraceFile();

#endif
