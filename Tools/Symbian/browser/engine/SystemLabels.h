// Texts of the phone's own user interface, in its language.
#pragma once

#include <WebKitSymbian.h>
#include <e32base.h>

HBufC* EditCommandLabelL(WebKitSymbian::EditCommand);
enum class PressLabel { ViewImage, SaveImage, CopyLink, AddBookmark, SelectText, OpenInNewWindow };
HBufC* PressLabelL(PressLabel);
