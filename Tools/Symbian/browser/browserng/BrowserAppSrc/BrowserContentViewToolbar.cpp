/*
* Copyright (c) 2007-2008 Nokia Corporation and/or its subsidiary(-ies).
* All rights reserved.
* This component and the accompanying materials are made available
* under the terms of the License "Eclipse Public License v1.0"
* which accompanies this distribution, and is available
* at the URL "http://www.eclipse.org/legal/epl-v10.html".
*
* Initial Contributors:
* Nokia Corporation - initial contribution.
*
* Contributors:
*
* Description: 
*      Helper class that handles the toolbar
*      
*
*/


// INCLUDE FILES

#include "BrowserContentView.h"
#include "BrowserContentViewToolbar.h"
#include "BrowserContentViewContainer.h"
#include "BrowserWindowManager.h"
#include "BrowserWindow.h"
#include "ApiProvider.h"
#include "Preferences.h"
#include <AknToolbar.h>
#ifdef RD_SCALABLE_UI_V2 
#include "BrowserUiVariant.hrh"
#endif
#include <aknutils.h>
#include <brctlinterface.h>
#include "BrowserAppUi.h"
#include <gulicon.h>
#include <aknbutton.h>
#include <AknIconUtils.h>
#include <avkon.mbg>
#include <browser.mbg>
#include <data_caging_path_literals.hrh> 
#include <aknsutils.h> 

// ================= MEMBER FUNCTIONS =========================================

// ----------------------------------------------------------------------------
// CBrowserContentViewToolbar::CBrowserContentViewToolbar
// ----------------------------------------------------------------------------
//
CBrowserContentViewToolbar::CBrowserContentViewToolbar(CBrowserContentView* aBrowserContentView)
    {
    iBrowserContentView = aBrowserContentView;
    }

// ----------------------------------------------------------------------------
// CBrowserContentViewToolbar::ConstructL
// ----------------------------------------------------------------------------
//
void CBrowserContentViewToolbar::ConstructL()
    {
#ifdef RD_SCALABLE_UI_V2
    if ( iBrowserContentView->ApiProvider().Preferences().SearchFeature() )
        {
        iBrowserContentView->Toolbar()->HideItem( EWmlCmdGoToAddress, ETrue, EFalse );
        }
    else
        {
        iBrowserContentView->Toolbar()->HideItem( EWmlCmdGoToAddressAndSearch, ETrue, EFalse );
        }
    
#endif
    }

// ----------------------------------------------------------------------------
// CBrowserContentViewToolbar::NewL
// ----------------------------------------------------------------------------
//
CBrowserContentViewToolbar* CBrowserContentViewToolbar::NewL(CBrowserContentView* aBrowserContentView)
    {
    CBrowserContentViewToolbar *self = new CBrowserContentViewToolbar(aBrowserContentView);
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop();
    return self;
    }

// ----------------------------------------------------------------------------
// CBrowserContentViewToolbar::~CBrowserContentViewToolbar
// ----------------------------------------------------------------------------
//
CBrowserContentViewToolbar::~CBrowserContentViewToolbar()
    {
    }

// ----------------------------------------------------------------------------
// MirroredLC
// ----------------------------------------------------------------------------
//
static CFbsBitmap* MirroredLC( const CFbsBitmap& aSource, TDisplayMode aMode )
    {
    const TSize size = aSource.SizeInPixels();
    CFbsBitmap* result = new ( ELeave ) CFbsBitmap;
    CleanupStack::PushL( result );
    User::LeaveIfError( result->Create( size, aMode ) );
    const TInt pixel = aMode == EGray256 ? 1 : 4;
    HBufC8* line = HBufC8::NewLC( CFbsBitmap::ScanLineLength( size.iWidth, aMode ) );
    TPtr8 data = line->Des();
    for ( TInt y = 0; y < size.iHeight; y++ )
        {
        aSource.GetScanLine( data, TPoint( 0, y ), size.iWidth, aMode );
        TUint8* left = const_cast<TUint8*>( data.Ptr() );
        TUint8* right = left + ( size.iWidth - 1 ) * pixel;
        for ( ; left < right; left += pixel, right -= pixel )
            {
            for ( TInt i = 0; i < pixel; i++ )
                {
                const TUint8 value = left[i];
                left[i] = right[i];
                right[i] = value;
                }
            }
        result->SetScanLine( data, y );
        }
    CleanupStack::PopAndDestroy( line );
    return result;
    }

// ----------------------------------------------------------------------------
// CBrowserContentViewToolbar::UpdateForwardIconL
// ----------------------------------------------------------------------------
//
void CBrowserContentViewToolbar::UpdateForwardIconL()
    {
    CAknToolbar* toolbar = iBrowserContentView->Toolbar();
    CAknButton* forward = static_cast<CAknButton*>( toolbar->ControlOrNull( EWmlCmdHistoryForward ) );
    CAknButton* pattern = static_cast<CAknButton*>( toolbar->ControlOrNull( EWmlCmdFavourites ) );
    const CGulIcon* icon = pattern && pattern->State() ? pattern->State()->Icon() : NULL;
    if ( !forward || !icon || !icon->Bitmap() )
        {
        return;
        }
    const TSize size = icon->Bitmap()->SizeInPixels();
    if ( size == iForwardIconSize || size.iWidth <= 0 || size.iHeight <= 0 )
        {
        return;
        }

    CFbsBitmap* back = NULL;
    CFbsBitmap* backMask = NULL;
    AknIconUtils::CreateIconLC( back, backMask, AknIconUtils::AvkonIconFileName(),
        EMbmAvkonQtg_toolbar_back, EMbmAvkonQtg_toolbar_back_mask );
    User::LeaveIfError( AknIconUtils::SetSize( back, size ) );
    CFbsBitmap* bitmap = MirroredLC( *back, EColor16MU );
    CFbsBitmap* mask = MirroredLC( *backMask, EGray256 );
    CGulIcon* mirrored = CGulIcon::NewL( bitmap, mask );
    CleanupStack::Pop( 2, bitmap );
    forward->State( 0 )->SetIcon( mirrored );
    CleanupStack::PopAndDestroy( 2 ); // back, backMask
    iForwardIconSize = size;
    forward->DrawDeferred();
    }

// ----------------------------------------------------------------------------
// CBrowserContentViewToolbar::UpdateButtonsStateBasicL
// ----------------------------------------------------------------------------
//
void CBrowserContentViewToolbar::UpdateButtonsStateL()
    {
    TBool findKeywordPane = iBrowserContentView->Container()->FindKeywordPane()->IsVisible();
    TBool pageOverview = iBrowserContentView->IsMiniatureViewUp();
    TBool zoomSlider = iBrowserContentView->ZoomSliderVisible();
    TBool contentDisplayed = iBrowserContentView->ApiProvider().ContentDisplayed();
    TBool wmlMode = iBrowserContentView->ApiProvider().WindowMgr().CurrentWindow()->WMLMode();
    TBool searchMode = iBrowserContentView->ApiProvider().Preferences().SearchFeature();

    UpdateForwardIconL();
    iBrowserContentView->Toolbar()->SetItemDimmed( EWmlCmdHistoryForward,
        !iBrowserContentView->ApiProvider().BrCtlInterface().NavigationAvailable( TBrCtlDefs::ENavigationForward ), ETrue );
    iBrowserContentView->Toolbar()->HideItem( EWmlCmdHistoryForward, findKeywordPane, ETrue );

    // Goto Url & search
    if ( searchMode )
        {
        iBrowserContentView->Toolbar()->SetItemDimmed( EWmlCmdGoToAddressAndSearch, 
                 (pageOverview), ETrue );
        iBrowserContentView->Toolbar()->HideItem( EWmlCmdGoToAddressAndSearch, 
                findKeywordPane, ETrue );
        }
    // Goto Url
    else
        {
        iBrowserContentView->Toolbar()->SetItemDimmed( EWmlCmdGoToAddress, 
                    (pageOverview), ETrue );
        iBrowserContentView->Toolbar()->HideItem( EWmlCmdGoToAddress, 
                findKeywordPane, ETrue );
        }
    

    // Zoom Slider button
    iBrowserContentView->Toolbar()->SetItemDimmed( EWmlCmdZoomSliderShow, 
                ( !contentDisplayed || pageOverview || wmlMode ), ETrue );

    // Find keyword buttons     
    iBrowserContentView->Toolbar()->HideItem( EWmlCmdFindNext, !findKeywordPane, ETrue ); 
    iBrowserContentView->Toolbar()->HideItem( EWmlCmdFindPrevious, !findKeywordPane, ETrue );   

    iBrowserContentView->Toolbar()->SetItemDimmed( EWmlNoCmd, ETrue, ETrue );
    iBrowserContentView->Toolbar()->HideItem( EWmlNoCmd, !findKeywordPane, ETrue );
    }
  
//  End of File
