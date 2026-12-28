#pragma once

#include <e32def.h>
#include <e32std.h>

// The installer refuses a file with the name of one in the ROM, so the package
// has the library under another.
_LIT(KBundledLibrary, "c:\\sys\\bin\\BrowserWebKit.dll");
_LIT(KInstalledLibrary, "c:\\sys\\bin\\BrowserEngine.dll");
_LIT(KInstallCommand, "install");
_LIT(KRemoveCommand, "remove");
