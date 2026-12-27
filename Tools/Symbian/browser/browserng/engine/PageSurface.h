// The surface that a page is rendered to: EGL's of a window without the window
// server, REglStandAloneWindow of eglwindow.dll, as the phone's own engine has.
// Its identifier is what another process shows it with.
#pragma once

#include "NativeHeapDelete.h"

#include <e32base.h>

class CEngineWindows;
namespace EngineProtocol {
struct TSurface;
}

class MPageSurfaceObserver {
public:
    virtual void PageSurfaceChanged(const EngineProtocol::TSurface& aSurface) = 0;

protected:
    ~MPageSurfaceObserver() = default;
};

// eglwindow.h's, which no public SDK has.
class MEglStandAloneWindowObserver {
public:
    virtual void ColorWasSetForWindow(const TAny* aWindow, TBool aTriggerRedraw) = 0;
    virtual TInt SurfaceWasSetForWindow(const TAny* aWindow, TBool aTriggerRedraw) = 0;
    virtual void SurfaceWillBeRemovedForWindow(const TAny* aWindow, TBool aTriggerRedraw) = 0;
};

class CPageSurface final : public CBase, private MEglStandAloneWindowObserver {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    static CPageSurface* NewL(CEngineWindows& aWindows, MPageSurfaceObserver& aObserver, const TSize& aSize);
    ~CPageSurface();
    // For eglCreateWindowSurface().
    TAny* NativeWindow() { return iWindow; }
    // Of the surfaces to come.
    void SetSize(const TSize& aSize);

private:
    CPageSurface(CEngineWindows& aWindows, MPageSurfaceObserver& aObserver);
    void ConstructL(const TSize& aSize);
    void Unregister();

    // MEglStandAloneWindowObserver
    void ColorWasSetForWindow(const TAny*, TBool) override { }
    TInt SurfaceWasSetForWindow(const TAny*, TBool) override;
    void SurfaceWillBeRemovedForWindow(const TAny*, TBool) override;

    CEngineWindows& iWindows;
    MPageSurfaceObserver& iObserver;
    RLibrary iLibrary;
    TUint32 iWindow[4]; // REglStandAloneWindow
    TBool iCreated { EFalse };
    TUint32 iSurface[4]; // the TSurfaceId registered
    TBool iRegistered { EFalse };
};
