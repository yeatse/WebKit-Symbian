#include "EngineTouches.h"

#include <e32event.h>
#include <w32std.h>

using namespace EngineProtocol;
using namespace WebKitSymbian;

TInt TEngineTouches::Open(TUint8* aShared)
{
    iTouches = reinterpret_cast<TTouches*>(aShared + KTouchesOffset);
    return iSemaphore.Open(ETouchSemaphoreSlot, EOwnerProcess);
}

void TEngineTouches::wait(int aMilliseconds)
{
    if (aMilliseconds < 0)
        iSemaphore.Wait();
    else
        iSemaphore.Wait(Max(1, aMilliseconds) * 1000);
}

bool TEngineTouches::next(TouchSample& aSample)
{
    const TUint32 written = iTouches->iWritten;
    if (written - iRead > TUint32(KTouchSlots))
        iRead = written - KTouchSlots;
    while (iRead != written) {
        const TTouch touch = iTouches->iTouches[iRead++ % KTouchSlots];
        switch (touch.iType) {
        case TPointerEvent::EButton1Down:
            aSample.type = TouchSample::Type::Down;
            break;
        case TPointerEvent::EDrag:
            aSample.type = TouchSample::Type::Move;
            break;
        case TPointerEvent::EButton1Up:
            aSample.type = TouchSample::Type::Up;
            break;
        case TPointerEvent::EOutOfRange:
            aSample.type = TouchSample::Type::Cancel;
            break;
        case KLeaveTouch:
            aSample.type = TouchSample::Type::Leave;
            break;
        default:
            continue;
        }
        aSample.view = touch.iView;
        aSample.pointer = touch.iPointer;
        aSample.gesture = Gesture(touch.iView, touch.iGesture);
        aSample.x = PackedX(touch.iPosition);
        aSample.y = PackedY(touch.iPosition);
        aSample.time = touch.iTime;
        return true;
    }
    return false;
}
