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
