// The players for <audio> and <video>: the MMF audio player utility, and the
// video player utility showing its video in a window under the page.
#pragma once

#include <WebKitSymbian.h>
#include <e32std.h>

class CWsScreenDevice;
class RWindow;
class RWsSession;

class MNativeVideoWindow {
public:
    virtual RWindow& VideoWindow() = 0;
    // Called before MMF can attach a background surface. Unless the video
    // window is under a composited page, the embedding first retires its page
    // surface, then makes the page window transparent where it has alpha.
    virtual TInt PrepareNativeVideoWindow() = 0;
    virtual RWsSession& VideoSession() = 0;
    virtual CWsScreenDevice& VideoDevice() = 0;
    // The player may have moved its surface or taken it off the window.
    virtual void VideoWindowChanged() { }
protected:
    ~MNativeVideoWindow() = default;
};

WebKitSymbian::MediaPlayer* CreateMediaPlayer(MNativeVideoWindow& aWindow, WebKitSymbian::MediaPlayerClient& aClient, bool aHasVideo);

// The browser's media volume, which the volume keys set: every player plays
// at the page's volume scaled by it, and Web Audio at it, from 0 (silent) to
// KMediaVolumeSteps (the device's full volume). It is kept in C:\Data\WebKit\media-volume.
const TInt KMediaVolumeSteps = 10;
TInt MediaVolumeLevel();
// Sets the level, clamped to 0..KMediaVolumeSteps, for the players playing
// now and later; returns the level set.
TInt SetMediaVolumeLevel(TInt aLevel);
