#include "VolumeKeys.h"

#include "EngineClient.h"
#include "Trace.h"

#include <coecntrl.h>
#include <coemain.h>
#include <eikappui.h>
#include <eikenv.h>
#include <gdi.h>
#include <remconcoreapitarget.h>
#include <remconinterfaceselector.h>

using EngineProtocol::KVolumeSteps;

const TInt KBarWidth = 220;
const TInt KBarHeight = 44;
const TInt KBarTopMargin = 24;
const TInt KBarShownMicroseconds = 1500000;
const TInt KRepeatDelayMicroseconds = 400000;
const TInt KRepeatIntervalMicroseconds = 150000;

// A small window in front of the page: a speaker mark and one segment for
// each step, filled up to the level. It goes away by itself.
class CVolumeBar : public CCoeControl
    {
public:
    ENGINE_CHANNEL_DELETE
    ~CVolumeBar() { delete iHide; }

    void ConstructL()
        {
        CreateWindowL();
        // A touch on it hides it; it does not keep the pointer after that.
        Window().SetPointerGrab(EFalse);
        Window().SetNonFading(ETrue);
        MakeVisible(EFalse);
        ActivateL();
        iHide = CPeriodic::NewL(CActive::EPriorityStandard);
        }

    void Show(TInt aLevel)
        {
        iLevel = aLevel;
        const TRect client = CEikonEnv::Static()->EikAppUi()->ClientRect();
        SetExtent(TPoint(client.iTl.iX + (client.Width() - KBarWidth) / 2, client.iTl.iY + KBarTopMargin), TSize(KBarWidth, KBarHeight));
        Window().SetOrdinalPosition(0);
        MakeVisible(ETrue);
        DrawNow();
        iHide->Cancel();
        iHide->Start(KBarShownMicroseconds, KBarShownMicroseconds, TCallBack(Hide, this));
        }

private:
    static TInt Hide(TAny* aSelf)
        {
        CVolumeBar* self = static_cast<CVolumeBar*>(aSelf);
        self->iHide->Cancel();
        self->MakeVisible(EFalse);
        return KErrNone;
        }

    void HandlePointerEventL(const TPointerEvent& aEvent)
        {
        if (aEvent.iType == TPointerEvent::EButton1Down)
            Hide(this);
        }

    void Draw(const TRect&) const
        {
        CWindowGc& gc = SystemGc();
        const TRect rect = Rect();
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(TRgb(40, 40, 40));
        gc.DrawRect(rect);

        // The speaker: a box and a cone, then a slash through it when silent.
        const TInt middle = rect.Height() / 2;
        gc.SetBrushColor(KRgbWhite);
        gc.DrawRect(TRect(10, middle - 5, 18, middle + 5));
        TPoint cone[] = { TPoint(18, middle - 5), TPoint(28, middle - 13), TPoint(28, middle + 13), TPoint(18, middle + 5) };
        gc.DrawPolygon(cone, 4);
        if (!iLevel)
            {
            gc.SetPenStyle(CGraphicsContext::ESolidPen);
            gc.SetPenColor(TRgb(230, 80, 60));
            gc.SetPenSize(TSize(3, 3));
            gc.DrawLine(TPoint(8, middle + 13), TPoint(32, middle - 13));
            gc.SetPenStyle(CGraphicsContext::ENullPen);
            }

        // Segments growing taller to the right.
        const TInt left = 40;
        const TInt right = rect.Width() - 10;
        const TInt gap = 3;
        const TInt width = (right - left - gap * (KVolumeSteps - 1)) / KVolumeSteps;
        const TInt bottom = rect.Height() - 10;
        const TInt tallest = rect.Height() - 20;
        for (TInt i = 0; i < KVolumeSteps; ++i)
            {
            const TInt height = tallest * (i + 3) / (KVolumeSteps + 2);
            const TInt x = left + i * (width + gap);
            gc.SetBrushColor(i < iLevel ? TRgb(80, 170, 255) : TRgb(90, 90, 90));
            gc.DrawRect(TRect(x, bottom - height, x + width, bottom));
            }
        }

    CPeriodic* iHide;
    TInt iLevel;
    };

CVolumeKeys* CVolumeKeys::NewL(CEngineClient& aClient)
    {
    CVolumeKeys* self = new (ELeave) CVolumeKeys(aClient);
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
    }

void CVolumeKeys::ConstructL()
    {
    iBar = new (ELeave) CVolumeBar;
    iBar->ConstructL();
    iRepeat = CPeriodic::NewL(CActive::EPriorityStandard);
    TRAPD(error, OpenTargetL());
    if (error)
        {
        Trace("no volume keys", error);
        delete iSelector;
        iSelector = NULL;
        }
    }

void CVolumeKeys::OpenTargetL()
    {
    iSelector = CRemConInterfaceSelector::NewL();
    iTarget = CRemConCoreApiTarget::NewL(*iSelector, *this);
    iSelector->OpenTargetL();
    }

CVolumeKeys::~CVolumeKeys()
    {
    delete iSelector;
    delete iRepeat;
    delete iBar;
    }

void CVolumeKeys::MrccatoCommand(TRemConCoreApiOperationId aOperation, TRemConCoreApiButtonAction aAction)
    {
    if (aOperation != ERemConCoreApiVolumeUp && aOperation != ERemConCoreApiVolumeDown)
        return;
    const TInt delta = aOperation == ERemConCoreApiVolumeUp ? 1 : -1;
    switch (aAction)
        {
    case ERemConCoreApiButtonClick:
        Step(delta);
        break;
    case ERemConCoreApiButtonPress:
        Step(delta);
        iRepeatDelta = delta;
        iRepeat->Cancel();
        iRepeat->Start(KRepeatDelayMicroseconds, KRepeatIntervalMicroseconds, TCallBack(Repeat, this));
        break;
    case ERemConCoreApiButtonRelease:
        iRepeat->Cancel();
        break;
        }

    // The remote control server expects an answer to each command.
    TRequestStatus status;
    if (delta > 0)
        iTarget->VolumeUpResponse(status, KErrNone);
    else
        iTarget->VolumeDownResponse(status, KErrNone);
    User::WaitForRequest(status);
    }

TBool CVolumeKeys::Step(TInt aDelta)
    {
    const TInt previous = iClient.Volume();
    const TInt level = Max(0, Min(previous + aDelta, KVolumeSteps));
    if (level != previous)
        iClient.Channel().Send(EngineProtocol::ESetVolume, 0, level);
    iBar->Show(level);
    return level != previous;
    }

TInt CVolumeKeys::Repeat(TAny* aSelf)
    {
    // Also stops at either end, should the release not come.
    CVolumeKeys* self = static_cast<CVolumeKeys*>(aSelf);
    if (!self->Step(self->iRepeatDelta))
        self->iRepeat->Cancel();
    return KErrNone;
    }
