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
*
*
*/


// INCLUDE FILES

#include <AknAppUi.h>
#include <e32math.h>
#include <BrowserNG.rsg>
#include <FeatMgr.h>
#include <stringloader.h>

// USER INCLUDES

#include "Display.h"
#include "ApiProvider.h"
#include "CommonConstants.h"  // for View Ids
#include "BrowserProgressIndicator.h"
#include "Logger.h"
#include "AknUtils.h"

// CONSTANTS

const TInt KGranularity = 4;

// ================= MEMBER FUNCTIONS =======================

// ---------------------------------------------------------
// CBrowserProgressIndicator::NewL
// ---------------------------------------------------------
//
CBrowserProgressIndicator* CBrowserProgressIndicator::NewL(
        MApiProvider& aApiProvider )
	{
	CBrowserProgressIndicator* self = new (ELeave)
	    CBrowserProgressIndicator( aApiProvider );
    CleanupStack::PushL( self );
    self->ConstructL();
    CleanupStack::Pop();
    return self;
	}

// ---------------------------------------------------------
// CBrowserProgressIndicator::ConstructL
// ---------------------------------------------------------
//
void CBrowserProgressIndicator::ConstructL()
    {
    iProgressData = new(ELeave) CArrayFixFlat<TProgressData>( KGranularity );
    }

// ---------------------------------------------------------
// CBrowserProgressIndicator::CBrowserProgressIndicator
// ---------------------------------------------------------
//
CBrowserProgressIndicator::CBrowserProgressIndicator(
        MApiProvider& aApiProvider ) : 
    iIsRunning( EFalse ),
    iApiProvider( aApiProvider ),
    iLastMaxEstimate( 0 ),
    iLastReceivedData( 0 )
	{
	}

// ---------------------------------------------------------
// CBrowserProgressIndicator::~CBrowserProgressIndicator
// ---------------------------------------------------------
//
CBrowserProgressIndicator::~CBrowserProgressIndicator()
	{
    delete iProgressData;
	}

// ---------------------------------------------------------
// CBrowserProgressIndicator::AddTransActIdL
// ---------------------------------------------------------
//
void CBrowserProgressIndicator::AddTransActIdL( TUint16 aId )
	{
    //Format each id at start point.
    AddProgressDataL(aId, 0, 0);
	}

// ---------------------------------------------------------
// CBrowserProgressIndicator::DeleteProgressDataItem
// ---------------------------------------------------------
//
void CBrowserProgressIndicator::DeleteProgressDataItem( TUint16 aId )
	{
    TKeyArrayFix key(0, ECmpTUint16);	
	TInt pos = 0;
	TProgressData data;
	data.iId = aId;
	TInt retVal = iProgressData->Find( data,key,pos );
    if ( retVal == KErrNone )
        {
        iProgressData->Delete( pos );
        }		

	}

// ---------------------------------------------------------
// CBrowserProgressIndicator::TransActIdAmount()
// ---------------------------------------------------------
//
TInt CBrowserProgressIndicator::TransActIdAmount() const
	{
    return iProgressData->Count();
	}

// ---------------------------------------------------------
// CBrowserProgressIndicator::TransActIdAmountCompleted()
// ---------------------------------------------------------
//
TInt CBrowserProgressIndicator::TransActIdAmountCompleted() const
    {
    TInt numOfCompleted( 0 );
    TInt i;
    for( i=0; i<TransActIdAmount(); ++i )
    {
        if( iProgressData->At( i ).iComplete )
            ++numOfCompleted;
    }
    return numOfCompleted;
    }

// ---------------------------------------------------------
// CBrowserProgressIndicator::ResetValues()
// ---------------------------------------------------------
//
void CBrowserProgressIndicator::ResetValues()
	{
	iProgressData->Reset();
    iProgressEstimate = 0;
	}

// ---------------------------------------------------------
// CBrowserProgressIndicator::ReceivedData()
// ---------------------------------------------------------
//
TUint32 CBrowserProgressIndicator::ReceivedData()
	{
	TUint32 recvdData = 0;
	for (TInt i = 0; i < iProgressData->Count();i++)
		{
		TProgressData data = iProgressData->At( i );
		recvdData += data.iRecvdData;
		}
	return recvdData;
	}

// ---------------------------------------------------------
// CBrowserProgressIndicator::EstimateMaxData()
// ---------------------------------------------------------
//
TUint32 CBrowserProgressIndicator::EstimateMaxData()
	{
	TUint32 maxData = 0;
    TInt count = 0;
    TUint32 estimation = 0;
	for ( TInt i = 0; i < iProgressData->Count();i++ )
		{
		TProgressData data = iProgressData->At( i );
        if( data.iMaxData )
            {
            maxData += data.iMaxData;
            count++;
            }
		}
     // estimate maximum data what will be received
     if ( count )
         {
         return estimation = ((maxData/count)* iProgressData->Count());
         }

	return estimation;

	}

// ---------------------------------------------------------
// CBrowserProgressIndicator::TransActId()
// ---------------------------------------------------------
//
TUint16 CBrowserProgressIndicator::TransActId( TInt aIndex )
	{
    return iProgressData->At( aIndex ).iId;
	}

// ---------------------------------------------------------
// CBrowserProgressIndicator::AddProgressDataL()
// ---------------------------------------------------------
//
void CBrowserProgressIndicator::AddProgressDataL( 
                     TUint16 aId, TUint32 aRecvdData, TUint32 aMaxData )
	{
	//Try to seek if current id exist in array
	TKeyArrayFix key(0, ECmpTUint16);
	TInt pos = 0;
	TProgressData data;
	data.iId = aId;
	TInt retVal = iProgressData->Find( data,key,pos );
	if ( retVal!=KErrNone ) //id was NOT found
		{
		//Add id, recvdData and maxData to array
		TProgressData data;
		data.iId = aId;
		data.iRecvdData = aRecvdData;		
        data.iMaxData = aMaxData;
        data.iComplete = EFalse;
        iProgressData->AppendL( data );
		}
	else
		{

        data = iProgressData->At( pos );
		if( ((data.iRecvdData != aRecvdData) && aRecvdData!=0 ) )
			{
			data.iRecvdData = aRecvdData;
            }
        if ( aMaxData!=0 ) 
            {
            data.iMaxData = aMaxData;
            }

        iProgressData->Delete( pos );
        iProgressData->InsertL( pos,data );	
		}
	}


// ---------------------------------------------------------
// CBrowserProgressIndicator::TransActIdCompleteL()
// ---------------------------------------------------------
//
void CBrowserProgressIndicator::TransActIdCompleteL( TUint16 aId )
    {
    TKeyArrayFix key( 0, ECmpTUint16 );	
	TInt pos = 0;
	TProgressData data;
	data.iId = aId;
	TInt retVal = iProgressData->Find( data,key,pos );
    if ( retVal == KErrNone && ! iProgressData->At(pos).iComplete )
        {
        data = iProgressData->At( pos );
        // we don't need this id anymore if both data values are empty
        if ( !data.iMaxData && !data.iRecvdData )
            {
            iProgressData->Delete( pos );
            }
        else 
            {
            data.iComplete = ETrue;
            if ( data.iMaxData > data.iRecvdData )
                {
                data.iRecvdData = data.iMaxData;
                }
            iProgressData->Delete( pos );
            iProgressData->InsertL( pos,data );
            }
       }
    }

// ---------------------------------------------------------
// CBrowserProgressIndicator::EnquireStatusL()
// ---------------------------------------------------------
//
void CBrowserProgressIndicator::EnquireStatusL()
	{
LOG_ENTERFN("EnquireStatusL");
    TUint32 receivedData = ReceivedData();
    TUint32 maxEstimate = EstimateMaxData();
    
    if (receivedData == 0 || maxEstimate == 0)
        {
        // fake initial progress to reflect 5% downloaded and 0 kb received. 
        receivedData    =  5;
        maxEstimate     =  100;
        }

    // progress animation should be shown only in content view (not in bookmarks)
    if( iApiProvider.LastActiveViewId() == KUidBrowserContentViewId )
        {
        iApiProvider.Display().UpdateFSProgressIndicator( maxEstimate, receivedData );
        }
    }

// ---------------------------------------------------------
// CBrowserProgressIndicator::StartL()
// ---------------------------------------------------------
//
void CBrowserProgressIndicator::StartL()
    {
    if ( !iIsRunning )
        {
        // clear progress bar data
        iLastMaxEstimate = 0;
        iLastReceivedData = 0;
                    
        // progress animation should be shown 
        // only in content view (not in bookmarks)
        if( iApiProvider.LastActiveViewId() == KUidBrowserContentViewId )
            {
            //Start progress bar
            NotifyProgress();
            }

        iIsRunning = ETrue;
        }
    }

// ---------------------------------------------------------
// CBrowserProgressIndicator::StopL()
// ---------------------------------------------------------
//
void CBrowserProgressIndicator::StopL()
    {
    if( iApiProvider.LastActiveViewId() == KUidBrowserContentViewId )
        {
        ResetValues();
        iApiProvider.Display().RestoreTitleL();
        }
    iIsRunning = EFalse;
    }

// ---------------------------------------------------------
// CBrowserProgressIndicator::NotifyProgress()
// ---------------------------------------------------------
//
void CBrowserProgressIndicator::NotifyProgress()
    {
    // Unfortunately we could not eliminate TRAP. The Engine cannot 
    // support a leavable NotifyProgressL() function.
    TRAP_IGNORE( EnquireStatusL() );
    }

//  End of File
