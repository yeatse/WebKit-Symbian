#ifndef LOAD_PROGRESS_LINE_H
#define LOAD_PROGRESS_LINE_H

#include <coecntrl.h>

// The load progress as a line along the top edge of the page: the status pane
// of Symbian^3 has no room for a progress bar.
class CLoadProgressLine : public CCoeControl
    {
public:
    static CLoadProgressLine* NewL();
    void SetArea( const TRect& aArea );
    // Nothing is shown at 0.
    void SetProgress( TInt aPercent );

private:
    void Draw( const TRect& aRect ) const;
    void Update();

    TRect iArea;
    TInt iPercent;
    };

#endif
