/*
* Copyright (c) 2002 Nokia Corporation and/or its subsidiary(-ies).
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
*      Declaration of class CBrowserAppViewBase.
*
*
*/


#include <escapeutils.h>
#include "BrowserAppViewBase.h"
#include "BrowserLoadObserver.h"
#include "BrowserAppUi.h"
#include "ApiProvider.h"
#include <BrowserNG.rsg>
#include "CommonConstants.h"
#include "Browser.hrh"
#include "Preferences.h"
#include <aknviewappui.h>
#include <eikbtgpc.h>
#include <avkon.rsg>
#include <Layouts.h>
#include <aknenv.h>
#include <AknSgcc.h>
#include <StringLoader.h>
#include "BrowserUtil.h"
#include <browseruisdkcrkeys.h>
#include <UTF.h>
#include <charconv.h>
#include <AknIconUtils.h>
#include <AknsUtils.h>
#include <AknsConstants.h>
#include <avkon.mbg>
#include <eikbtgpc.h>
#include <eikimage.h>
#include <EikSoftkeyImage.h>
// ================= MEMBER FUNCTIONS =======================

// ---------------------------------------------------------
// TSKPair::TSKPair
// ---------------------------------------------------------
//
TSKPair::TSKPair():
	iCmdId(EWmlNoCmd),iQtnRsc(R_BROWSER_DYN_SK_NULL)
{
}	

// ---------------------------------------------------------
// TSKPair::TSKPair
// ---------------------------------------------------------
//
TSKPair::TSKPair(TInt aId,TInt aRsc):
	iCmdId(aId),iQtnRsc(aRsc)
{
}	

// ---------------------------------------------------------
// TSKPair::IsNotDefault
// ---------------------------------------------------------
//
TBool TSKPair::IsAssigned()
{
	return ( (iCmdId != EWmlNoCmd) && (iQtnRsc != R_BROWSER_DYN_SK_NULL) );
}

// ---------------------------------------------------------
// TSKPair::operator==
// ---------------------------------------------------------
//
TBool TSKPair::operator==(TSKPair aSkPair)
{
	return( (iCmdId == aSkPair.id()) && (iQtnRsc == aSkPair.qtn()) );
}

// ---------------------------------------------------------
// TSKPair::operator=
// ---------------------------------------------------------
//
void TSKPair::operator=(TSKPair aSKPair)
{
	iCmdId = aSKPair.id();
	iQtnRsc = aSKPair.qtn();
}

// ---------------------------------------------------------
// TSKPair::set
// ---------------------------------------------------------
//
void TSKPair::setPair(TInt aId, TInt aRsc)
{
	iCmdId = aId;
	iQtnRsc = aRsc;
}


// ================= MEMBER FUNCTIONS =======================

// ---------------------------------------------------------
// CBrowserViewBase::CBrowserViewBase
// ---------------------------------------------------------
//
CBrowserViewBase::CBrowserViewBase( MApiProvider& aApiProvider ):
    iApiProvider( aApiProvider ),
    iLastCommandSet( R_BROWSER_BUTTONS_CBA_NULL )
    {
    }

// ---------------------------------------------------------
// CBrowserViewBase::ApiProvider
// ---------------------------------------------------------
//
MApiProvider& CBrowserViewBase::ApiProvider()
    {
    return iApiProvider;
    }

// ---------------------------------------------------------
// CBrowserViewBase::UpdateCbaL
// ---------------------------------------------------------
//
void CBrowserViewBase::UpdateCbaL()
{
    if ( !iApiProvider.ExitInProgress() )
        {
        TInt commandSet = CommandSetResourceIdL();
        TUid currViewId = Id();

		// Ask BrowserAppUi which view we were in when we last updated the CBA
		// this will help decide if we should do it again
        TUid previousCBAUpdateViewId = iApiProvider.GetLastCBAUpdateView();

        if ( commandSet )
        	{
        	// Don't perform updates to the CBA when
        	//
        	// - We're still in the same view we were just in AND
        	// - We're not dynamically setting CBA (do more checking below) AND
        	// - The command set is the same as the one we just set last time
        	//   this was called
        	// - We're currently in the content view (the update-cba is more complex here
        	//   and we should just do it when asked by ContentView class)
        	//
        	// NOTE that we rely on CommandSetResource to set the commandSet to
        	//  R_BROWSER_BUTTONS_CBA_DYNAMIC to signal a desire to update the keys
        	//  dynamically. 
			if(	currViewId == iPreviousViewID &&
				commandSet != R_BROWSER_BUTTONS_CBA_DYNAMIC &&
				currViewId == previousCBAUpdateViewId &&
				currViewId != KUidBrowserContentViewId)
				{
				return;
				}
        	
        	// If command set is our special dynamic cba set,
        	// now ask derived class for the resources dynamically.        	
        	if(commandSet == R_BROWSER_BUTTONS_CBA_DYNAMIC)
            	{
				TSKPair lsk,rsk,msk;					
				CommandSetResourceDynL(lsk,rsk,msk);

				// Similar exclusion as above:
				// Don't update the LSK, RSK, MSK dynamic assignments if:
				//
				// - We're still in the same view we were just in
				// - The lsk, rsk, msk are all the same settings we set last time
				if(currViewId == previousCBAUpdateViewId &&
					lsk == iLastLSK && 
					rsk == iLastRSK &&
					msk == iLastMSK)
				{
					return;
				}				
				
				// Save the settings
				iLastLSK = lsk;
				iLastRSK = rsk;
				iLastMSK = msk;
				
				//
				// Update each softkey in turn
				// 
				// If the CommandSetResourceDynL command assigned something to the key
				// (in other words, it changed the key assignment from its default - it does have the option not to do so), 
				// 
				// Update each key now.
				//
				// Each derived-class view should update them as a general rule, even if it is to some default value
				//	
				if( lsk.IsAssigned() )
					{
					HBufC* txt = StringLoader::LoadLC( lsk.qtn() );
            		Cba()->SetCommandL(CEikButtonGroupContainer::ELeftSoftkeyPosition, lsk.id(), *txt);
					CleanupStack::PopAndDestroy();  // txt
					}
				if( rsk.IsAssigned() )
					{
					HBufC* txt = StringLoader::LoadLC( rsk.qtn() );
            		Cba()->SetCommandL(CEikButtonGroupContainer::ERightSoftkeyPosition, rsk.id(), *txt);
					CleanupStack::PopAndDestroy();  // txt
					}
				if( msk.IsAssigned() )
					{
					HBufC* txt = StringLoader::LoadLC( msk.qtn() );
            		Cba()->SetCommandL(CEikButtonGroupContainer::EMiddleSoftkeyPosition, msk.id(), *txt);
					CleanupStack::PopAndDestroy();  // txt
					}
				SetSoftkeyIconsL( lsk.qtn() == R_BROWSER_BOOKMARKS_DYN_SK_QTN_IS_SOFTK_SEARCH );
				}
			else // Else - the exisiting case: set the softkeys as a block by assigning a pre-defined resource id
				{
	        	// The usual case is to set the command set to 
    	    	// whatever CommandSetResourceIdL has said
				SetCommandSetL( commandSet );
				}				
 			
 			// Save the last command set and set view id
 			iLastCommandSet = commandSet;
 			iApiProvider.SetLastCBAUpdateView(currViewId);
 			
	   		// DrawNow() doesn't refresh MSK properly
           	Cba()->DrawDeferred();
			}
        }    
}


// ---------------------------------------------------------
// The toolbar of Symbian^3 has its softkeys as buttons. Avkon finds the icons of
// some by their texts, which depends on the language, so they are set here.
// ---------------------------------------------------------
struct TSoftkeyIcon
    {
    TInt iCommand;
    TInt iBitmap;
    };

static const TSoftkeyIcon KSoftkeyIcons[] =
    {
        { EAknSoftkeyOptions, EMbmAvkonQtg_toolbar_options },
        { EWmlCmdGotoPaneGoTo, EMbmAvkonQtg_toolbar_play },
        { EWmlCmdGotoPaneSelect, EMbmAvkonQtg_toolbar_done },
        { EBrowserBookmarksCmdOpen, EMbmAvkonQtg_toolbar_done },
        { EWmlCmdMoveOk, EMbmAvkonQtg_toolbar_done },
        { EAknSoftkeyOk, EMbmAvkonQtg_toolbar_done },
        { EAknSoftkeySelect, EMbmAvkonQtg_toolbar_done },
        { EWmlCmdCancelFetch, EMbmAvkonQgn_indi_button_preview_close },
        { EWmlCmdBack, EMbmAvkonQtg_toolbar_back },
        { EWmlCmdGotoPaneCancel, EMbmAvkonQtg_toolbar_back },
        { EWmlCmdFindKeywordPaneClose, EMbmAvkonQtg_toolbar_back },
        { EBrowserBookmarksCmdBack, EMbmAvkonQtg_toolbar_back },
        { EBrowserBookmarksCmdCancel, EMbmAvkonQtg_toolbar_back },
        { EAknSoftkeyBack, EMbmAvkonQtg_toolbar_back },
        { EAknSoftkeyClose, EMbmAvkonQtg_toolbar_back },
        { EAknSoftkeyCancel, EMbmAvkonQtg_toolbar_back },
        { EAknSoftkeyExit, EMbmAvkonQtg_toolbar_back }
    };

void CBrowserViewBase::SetSoftkeyIconsL( TBool aSearch )
    {
    // The same in both orientations, and about that of the icons of the toolbar
    const TSize screen = iEikonEnv->ScreenDevice()->SizeInPixels();
    const TInt size = Min( screen.iWidth, screen.iHeight ) / 12;
    TBool set[2] = { EFalse, EFalse };
    for ( TInt i = 0; i < TInt( sizeof( KSoftkeyIcons ) / sizeof( KSoftkeyIcons[0] ) ); ++i )
        {
        const TInt position = Cba()->PositionById( KSoftkeyIcons[i].iCommand );
        const TBool left = position == CEikButtonGroupContainer::ELeftSoftkeyPosition;
        if ( ( !left && position != CEikButtonGroupContainer::ERightSoftkeyPosition ) || set[left] )
            {
            continue;
            }
        TInt id = KSoftkeyIcons[i].iBitmap;
        if ( aSearch && KSoftkeyIcons[i].iCommand == EWmlCmdGotoPaneGoTo )
            {
            id = EMbmAvkonQtg_toolbar_search;
            }
        CFbsBitmap* bitmap = NULL;
        CFbsBitmap* mask = NULL;
        AknIconUtils::CreateIconLC( bitmap, mask, AknIconUtils::AvkonIconFileName(), id, id + 1 );
        AknIconUtils::SetSize( bitmap, TSize( size, size ) );
        CEikImage* image = new (ELeave) CEikImage;
        image->SetPicture( bitmap, mask );
        CleanupStack::Pop( 2 ); // mask, bitmap
        EikSoftkeyImage::SetImage( Cba(), *image, left );
        set[left] = ETrue;
        }
    // The image would stay over the text of a key that has none.
    for ( TInt left = 0; left < 2; ++left )
        {
        if ( iSoftkeyIcons[left] && !set[left] )
            {
            EikSoftkeyImage::SetLabel( Cba(), left );
            }
        iSoftkeyIcons[left] = set[left];
        }
    }

void CBrowserViewBase::SetCommandSetL( TInt aCommandSet )
    {
    Cba()->SetCommandSetL( aCommandSet );
    SetSoftkeyIconsL( aCommandSet == R_BROWSER_BOOKMARKS_CBA_SEARCH_PANE_SEARCH_CANCEL );
    }

// ---------------------------------------------------------
// CBrowserViewBase::MakeCbaVisible
// ---------------------------------------------------------
//
void CBrowserViewBase::MakeCbaVisible(TBool aVisible)
    {
    // don't turn off the cba in landscape mode since it will still be visible and
    // calling MakeVisible(EFalse) will just make it not update correctly

    TBool vis = aVisible;
    if (!vis)
        {
        CEikStatusPaneBase* statusPane = CEikStatusPaneBase::Current();
        TInt currentStatusPaneLayoutResId = 0;
        if (statusPane)
            {
            currentStatusPaneLayoutResId = statusPane->CurrentLayoutResId();
            }
        else
            {
            // If this CBA:s owner does not have statuspane, then we ask the layout from AknCapServer.
            currentStatusPaneLayoutResId = AVKONENV->StatusPaneResIdForCurrentLayout(CAknSgcClient::CurrentStatuspaneResource());
            }

        TBool staconPane = ((currentStatusPaneLayoutResId == R_AVKON_STACON_PANE_LAYOUT_USUAL_SOFTKEYS_RIGHT) ||
                      (currentStatusPaneLayoutResId == R_AVKON_STACON_PANE_LAYOUT_USUAL_SOFTKEYS_LEFT)  ||
                      (currentStatusPaneLayoutResId == R_AVKON_STACON_PANE_LAYOUT_EMPTY_SOFTKEYS_RIGHT) ||
                      (currentStatusPaneLayoutResId == R_AVKON_STACON_PANE_LAYOUT_EMPTY_SOFTKEYS_LEFT)  ||
                      (currentStatusPaneLayoutResId == R_AVKON_STACON_PANE_LAYOUT_IDLE_SOFTKEYS_RIGHT) ||
                      (currentStatusPaneLayoutResId == R_AVKON_STACON_PANE_LAYOUT_IDLE_SOFTKEYS_LEFT));
        vis = staconPane;
        }
    Cba()->MakeVisible( vis );
    }

// ---------------------------------------------------------
// CBrowserViewBase::UpdateGotoPaneL
// ---------------------------------------------------------
//
void CBrowserViewBase::UpdateGotoPaneL()
    {
    }

// ---------------------------------------------------------
// CBrowserViewBase::ClearCbaL
// ---------------------------------------------------------
//
void CBrowserViewBase::ClearCbaL()
    {
    SetCommandSetL( R_AVKON_SOFTKEYS_EMPTY );
    Cba()->DrawNow();
    }
	
// -----------------------------------------------------------------------------
// CBrowserContentView::LaunchSearchApplicationL
// -----------------------------------------------------------------------------
//
void CBrowserViewBase::LaunchSearchApplicationL( const TDesC& aSearchString )
    {
    // Reachable everywhere, and light without scripts
    _LIT8( KSearch, "https://www.bing.com/search?q=" );
    HBufC8* text = CnvUtfConverter::ConvertFromUnicodeToUtf8L( aSearchString );
    CleanupStack::PushL( text );
    HBufC8* escaped = EscapeUtils::EscapeEncodeL( *text, EscapeUtils::EEscapeQuery );
    CleanupStack::PushL( escaped );
    HBufC* url = HBufC::NewLC( KSearch().Length() + escaped->Length() );
    TPtr address = url->Des();
    address.Copy( KSearch );
    for ( TInt i = 0; i < escaped->Length(); ++i )
        {
        address.Append( (*escaped)[i] );
        }
    iApiProvider.FetchL( *url, CBrowserLoadObserver::ELoadUrlTypeOther );
    CleanupStack::PopAndDestroy( 3, text ); // url, escaped
    }
// End of File
