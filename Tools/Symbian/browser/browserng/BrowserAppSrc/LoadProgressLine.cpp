#include "LoadProgressLine.h"

CLoadProgressLine* CLoadProgressLine::NewL()
    {
    CLoadProgressLine* self = new (ELeave) CLoadProgressLine;
    CleanupStack::PushL( self );
    self->CreateWindowL();
    self->SetPointerCapture( EFalse );
    self->MakeVisible( EFalse );
    self->ActivateL();
    CleanupStack::Pop( self );
    return self;
    }

void CLoadProgressLine::SetArea( const TRect& aArea )
    {
    iArea = aArea;
    Update();
    }

void CLoadProgressLine::SetProgress( TInt aPercent )
    {
    if ( aPercent == iPercent )
        return;
    iPercent = aPercent;
    Update();
    }

void CLoadProgressLine::Update()
    {
    if ( iPercent > 0 )
        SetExtent( iArea.iTl, TSize( iArea.Width() * Min( iPercent, 100 ) / 100, iArea.Height() ) );
    if ( IsVisible() != ( iPercent > 0 ) )
        MakeVisible( iPercent > 0 );
    }

void CLoadProgressLine::Draw( const TRect& aRect ) const
    {
    CWindowGc& gc = SystemGc();
    gc.SetPenStyle( CGraphicsContext::ENullPen );
    gc.SetBrushStyle( CGraphicsContext::ESolidBrush );
    gc.SetBrushColor( TRgb( 0x30, 0x7c, 0xf0 ) );
    gc.DrawRect( aRect );
    }
