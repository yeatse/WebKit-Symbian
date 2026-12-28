#pragma once

#include <e32std.h>

// mediaclientvideo.dll, whose major version is 10 on some Symbian^3 phones
// and 12 on others, while an import names one. Loaded once and kept.
void LoadVideoLibraryL();
