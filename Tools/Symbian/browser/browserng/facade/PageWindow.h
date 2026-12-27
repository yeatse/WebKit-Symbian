// The window that shows a page, in a window group of its own behind the
// browser's, as the phone's own engine has: the surface, or without one the
// bitmap, that the engine process renders to. Below it a window for video.
#ifndef BROWSERNG_PAGE_WINDOW_H
#define BROWSERNG_PAGE_WINDOW_H

#include <coecntrl.h>

class CFbsBitmap;

class MPageWindowObserver
    {
public:
    virtual void HandlePagePointer(const TPointerEvent& aEvent) = 0;
    };

class CPageWindow : public CCoeControl
    {
public:
    static CPageWindow* NewL(MPageWindowObserver& aObserver, RWindowGroup& aGroup, const TRect& aRect);
    ~CPageWindow();

    // The texts hold an EngineProtocol::TSurface.
    void SetSurface(const TDesC& aSurface);
    void SetBitmap(TInt aHandle, const TRect& aPainted);
    void SetVideoVisible(TBool aVisible);
    void SetVideoSurface(const TDesC& aSurface);
    void Clear();

    // CCoeControl
    void MakeVisible(TBool aVisible);

private:
    CPageWindow(MPageWindowObserver& aObserver);
    void ConstructL(RWindowGroup& aGroup, const TRect& aRect);
    RWindow& PageWindow() const { return static_cast<RWindow&>(*DrawableWindow()); }
    void RemoveSurface();

    // CCoeControl
    void Draw(const TRect& aRect) const;
    void SizeChanged();
    void PositionChanged();
    void HandlePointerEventL(const TPointerEvent& aEvent);

    MPageWindowObserver& iObserver;
    TBool iHasSurface;
    CFbsBitmap* iBitmap;
    CCoeControl* iVideo;
    TBool iVideoVisible;
    TBool iHasVideoSurface;
    };

#endif
