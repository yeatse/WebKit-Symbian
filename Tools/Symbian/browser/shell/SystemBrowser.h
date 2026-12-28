// Puts the BrowserEngine.dll of this package (facade/) in place of the one the
// phone's own browser runs in, so that it shows its pages with this engine.
#pragma once

#include <e32std.h>

namespace SystemBrowser {

enum TState {
    EOwnEngine,
    EReplaced,
    // Replaced by the library of another version of this package.
    EOutdated
};
TState State();

// KErrNone if the phone's browser and the library fit each other, which
// depends on their interfaces and not on the model. aDetail names the check.
TInt CheckL(TInt& aDetail);

// These take effect as the phone's browser starts the next time; its library
// stays loaded until the phone restarts.
TInt Replace();
TInt Restore();

} // namespace SystemBrowser
