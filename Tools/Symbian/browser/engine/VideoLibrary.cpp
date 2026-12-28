#include "VideoLibrary.h"

// The functions MediaPlayers.cpp calls, by their ordinals in the library.
#define VIDEO_FUNCTIONS(F) \
    F(3, _ZN19CVideoPlayerUtility10SetVolumeLEi) \
    F(5, _ZN19CVideoPlayerUtility12SetPositionLERK25TTimeIntervalMicroSeconds) \
    F(22, _ZN19CVideoPlayerUtility4PlayEv) \
    F(24, _ZN19CVideoPlayerUtility5CloseEv) \
    F(25, _ZN19CVideoPlayerUtility6PauseLEv) \
    F(26, _ZN19CVideoPlayerUtility7PrepareEv) \
    F(61, _ZNK19CVideoPlayerUtility13AudioEnabledLEv) \
    F(67, _ZNK19CVideoPlayerUtility15VideoFrameSizeLER5TSize) \
    F(72, _ZNK19CVideoPlayerUtility9DurationLEv) \
    F(73, _ZNK19CVideoPlayerUtility9MaxVolumeEv) \
    F(74, _ZNK19CVideoPlayerUtility9PositionLEv) \
    F(101, _ZN19CVideoPlayerUtility9OpenFileLERK5RFile4TUid) \
    F(135, _ZN20CVideoPlayerUtility215SetVideoExtentLERK7RWindowRK5TRect) \
    F(137, _ZN20CVideoPlayerUtility217AddDisplayWindowLER10RWsSessionR15CWsScreenDeviceR7RWindowRK5TRectS8_) \
    F(138, _ZN20CVideoPlayerUtility218SetWindowClipRectLERK7RWindowRK5TRect) \
    F(139, _ZN20CVideoPlayerUtility219RemoveDisplayWindowER7RWindow) \
    F(140, _ZN20CVideoPlayerUtility24NewLER27MVideoPlayerUtilityObserverii) \
    F(156, _ZN20CVideoPlayerUtility211AddDisplayLER10RWsSessioniR23MMMFSurfaceEventHandler) \
    F(157, _ZN20CVideoPlayerUtility213RemoveDisplayEi)

extern "C" {
// A jump leaves the arguments and the stack as the caller put them.
#define DEFINE_FUNCTION(ordinal, name) \
    TLibraryFunction gVideoFunction##ordinal; \
    asm(".section .text." #name ", \"ax\", %progbits\n" \
        ".globl " #name "\n.type " #name ", %function\n.p2align 2\n.arm\n" \
        #name ":\n" \
        "ldr ip, 1f\n" \
        "ldr pc, [ip]\n" \
        "1: .word gVideoFunction" #ordinal "\n" \
        ".size " #name ", . - " #name "\n.previous\n");
VIDEO_FUNCTIONS(DEFINE_FUNCTION)
}

void LoadVideoLibraryL()
{
    static RLibrary library;
    if (library.Handle())
        return;
    User::LeaveIfError(library.Load(_L("mediaclientvideo.dll")));
#define LOOK_UP_FUNCTION(ordinal, name) \
    if (!(gVideoFunction##ordinal = library.Lookup(ordinal))) { \
        library.Close(); \
        User::Leave(KErrNotSupported); \
    }
    VIDEO_FUNCTIONS(LOOK_UP_FUNCTION)
}
