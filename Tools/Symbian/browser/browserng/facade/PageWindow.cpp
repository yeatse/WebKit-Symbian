#include "PageWindow.h"

#include "EngineProtocol.h"
#include "Trace.h"

#include <fbs.h>
#include <hal.h>
#include <w32std.h>

using EngineProtocol::TSurface;

// What it drew would cover its surface: only the background colour shows
// where the video does not.
class CVideoWindow : public CCoeControl
    {
public:
    void ConstructL(RWindowGroup& aGroup, const TRect& aRect)
        {
        CreateWindowL(&aGroup);
        static_cast<RWindow&>(Window()).SetBackgroundColor(KRgbBlack);
        Window().SetPointerGrab(EFalse);
        CCoeControl::MakeVisible(EFalse);
        SetRect(aRect);
        ActivateL();
        }

private:
    void Draw(const TRect&) const { }
    };

static TInt SetBackgroundSurface(RWindow& aWindow, const TDesC& aSurface)
    {
    if (aSurface.Size() != sizeof(TSurface))
        return KErrArgument;
    TSurface surface;
    Mem::Copy(&surface, aSurface.Ptr(), sizeof(surface));
    return aWindow.SetBackgroundSurface(reinterpret_cast<const TSurfaceConfiguration&>(surface), ETrue);
    }

CPageWindow* CPageWindow::NewL(MPageWindowObserver& aObserver, RWindowGroup& aGroup, const TRect& aRect)
    {
    CPageWindow* self = new (ELeave) CPageWindow(aObserver);
    CleanupStack::PushL(self);
    self->ConstructL(aGroup, aRect);
    CleanupStack::Pop(self);
    return self;
    }

CPageWindow::CPageWindow(MPageWindowObserver& aObserver)
    : iObserver(aObserver)
    {
    }

void CPageWindow::ConstructL(RWindowGroup& aGroup, const TRect& aRect)
    {
    CVideoWindow* video = new (ELeave) CVideoWindow;
    iVideo = video;
    video->ConstructL(aGroup, aRect);

    CreateWindowL(&aGroup); // in front of its siblings
    Window().SetRequiredDisplayMode(EColor16MA);
    PageWindow().SetBackgroundColor(KRgbWhite);
    EnableDragEvents();
    Window().SetPointerGrab(ETrue);
    TInt pointers = 0;
    if (HAL::Get(HALData::EPointerNumberOfPointers, pointers) == KErrNone && pointers > 1)
        Window().EnableAdvancedPointers();
    CCoeControl::MakeVisible(EFalse);
    SetRect(aRect);
    ActivateL();
    }

CPageWindow::~CPageWindow()
    {
    delete iVideo;
    delete iBitmap;
    }

void CPageWindow::SetSurface(const TDesC& aSurface)
    {
    const TInt error = SetBackgroundSurface(PageWindow(), aSurface);
    Trace("page surface shown:", error);
    if (error)
        return;
    iHasSurface = ETrue;
    delete iBitmap;
    iBitmap = NULL;
    // What was drawn is over the surface.
    DrawDeferred();
    }

void CPageWindow::RemoveSurface()
    {
    if (iHasSurface)
        PageWindow().RemoveBackgroundSurface(ETrue);
    iHasSurface = EFalse;
    }

void CPageWindow::SetBitmap(TInt aHandle, const TRect& aPainted)
    {
    TRect painted(aPainted);
    if (!iBitmap || iBitmap->Handle() != aHandle)
        {
        CFbsBitmap* bitmap = new CFbsBitmap;
        if (!bitmap || bitmap->Duplicate(aHandle) != KErrNone)
            {
            // The engine has already replaced it.
            delete bitmap;
            return;
            }
        delete iBitmap;
        iBitmap = bitmap;
        painted = Rect();
        Trace("page shown from a bitmap");
        }
    RemoveSurface();
    Window().Invalidate(painted);
    }

void CPageWindow::SetVideoVisible(TBool aVisible)
    {
    if (aVisible && !iTransparent)
        {
        // The compositor drops the windows behind an opaque one. A window cannot
        // become opaque again: from now on the video window backs the page.
        iTransparent = ETrue;
        PageWindow().SetTransparencyAlphaChannel();
        }
    // The alpha of the page's surface then lets the video through.
    PageWindow().SetSurfaceTransparency(aVisible);
    if (!aVisible)
        SetVideoSurface(KNullDesC);
    iVideo->MakeVisible(iTransparent && IsVisible());
    }

void CPageWindow::SetVideoSurface(const TDesC& aSurface)
    {
    RWindow& window = static_cast<RWindow&>(*iVideo->DrawableWindow());
    if (aSurface.Length())
        {
        const TInt error = SetBackgroundSurface(window, aSurface);
        if (!iHasVideoSurface || error)
            Trace("video surface shown:", error);
        iHasVideoSurface = iHasVideoSurface || !error;
        }
    else if (iHasVideoSurface)
        {
        window.RemoveBackgroundSurface(ETrue);
        iHasVideoSurface = EFalse;
        }
    }

void CPageWindow::Clear()
    {
    SetVideoVisible(EFalse);
    RemoveSurface();
    delete iBitmap;
    iBitmap = NULL;
    DrawDeferred();
    }

void CPageWindow::MakeVisible(TBool aVisible)
    {
    CCoeControl::MakeVisible(aVisible);
    iVideo->MakeVisible(aVisible && iTransparent);
    // The engine makes a new surface when the page is shown again.
    if (!aVisible)
        {
        SetVideoVisible(EFalse);
        RemoveSurface();
        }
    }

void CPageWindow::Draw(const TRect& aRect) const
    {
    if (!iBitmap)
        return;
    CWindowGc& gc = SystemGc();
    gc.SetDrawMode(CGraphicsContext::EDrawModeWriteAlpha);
    gc.BitBlt(aRect.iTl, iBitmap, aRect);
    }

void CPageWindow::SizeChanged()
    {
    iVideo->SetRect(TRect(Position(), Size()));
    }

void CPageWindow::PositionChanged()
    {
    iVideo->SetRect(TRect(Position(), Size()));
    }

void CPageWindow::HandlePointerEventL(const TPointerEvent& aEvent)
    {
    iObserver.HandlePagePointer(aEvent);
    }
