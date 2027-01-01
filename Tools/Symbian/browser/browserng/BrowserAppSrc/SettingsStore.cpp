#include "SettingsStore.h"

#include "Browser.hrh"
#include "BrowserUiPrivateCRKeys.h"

#include <BrowserUiSDKCRKeys.h>
#include <s32file.h>

static const struct
    {
    TUint32 iKey;
    TInt iValue;
    } KDefaults[] =
    {
    { KBrowserNGImagesEnabled, EWmlSettingsAutoloadAll },
    { KBrowserNGCookiesEnabled, 1 },
    { KBrowserNGECMAScriptSupport, 1 },
    { KBrowserSendReferrerHeader, 1 },
    { KBrowserNGFullScreen, 1 }, // the bars are shown
    { KBrowserNGHomepageType, EWmlSettingsHomePageBookmarks },
    { KBrowserNGAutoRefresh, 1 },
    { KBrowserNGPopupBlocking, 1 },
    { KBrowserNGZoomMin, 25 },
    { KBrowserNGZoomMax, 400 },
    { KBrowserNGZoomDefault, 100 },
    { KBrowserNGMaxRecentUrls, 5 },
    { KBrowserSearch, 1 },
    };

const TInt KMaxText = 2048;

CSettingsStore* CSettingsStore::NewL( RFs& aFs )
    {
    CSettingsStore* self = new (ELeave) CSettingsStore( aFs );
    CleanupStack::PushL( self );
    // Whatever is unreadable falls back to the defaults.
    TRAP_IGNORE( self->LoadL() );
    CleanupStack::Pop( self );
    return self;
    }

CSettingsStore::CSettingsStore( RFs& aFs )
    : iFs( aFs )
    {
    }

CSettingsStore::~CSettingsStore()
    {
    for ( TInt i = 0; i < iEntries.Count(); ++i )
        delete iEntries[i].iText;
    iEntries.Close();
    }

TInt CSettingsStore::Find( TUint32 aKey ) const
    {
    for ( TInt i = 0; i < iEntries.Count(); ++i )
        {
        if ( iEntries[i].iKey == aKey )
            return i;
        }
    return KErrNotFound;
    }

TInt CSettingsStore::Get( TUint32 aKey, TInt& aValue ) const
    {
    const TInt index = Find( aKey );
    if ( index >= 0 )
        {
        if ( iEntries[index].iText )
            return KErrArgument;
        aValue = iEntries[index].iValue;
        return KErrNone;
        }
    aValue = 0;
    for ( TUint i = 0; i < sizeof( KDefaults ) / sizeof( KDefaults[0] ); ++i )
        {
        if ( KDefaults[i].iKey == aKey )
            aValue = KDefaults[i].iValue;
        }
    return KErrNone;
    }

TInt CSettingsStore::Get( TUint32 aKey, TDes& aValue ) const
    {
    aValue.Zero();
    const TInt index = Find( aKey );
    if ( index < 0 || !iEntries[index].iText )
        return KErrNone;
    if ( iEntries[index].iText->Length() > aValue.MaxLength() )
        return KErrTooBig;
    aValue.Copy( *iEntries[index].iText );
    return KErrNone;
    }

TInt CSettingsStore::Set( TUint32 aKey, TInt aValue )
    {
    TInt before = 0;
    if ( Get( aKey, before ) == KErrNone && before == aValue )
        return KErrNone;
    TEntry entry = { aKey, aValue, NULL };
    TRAPD( error, SetL( entry ) );
    return error;
    }

TInt CSettingsStore::Set( TUint32 aKey, const TDesC& aValue )
    {
    if ( aValue.Length() > KMaxText )
        return KErrTooBig;
    TEntry entry = { aKey, 0, aValue.Alloc() };
    if ( !entry.iText )
        return KErrNoMemory;
    TRAPD( error, SetL( entry ) );
    return error;
    }

// Takes the entry's text, even if it then cannot be saved.
void CSettingsStore::SetL( const TEntry& aEntry )
    {
    const TInt index = Find( aEntry.iKey );
    if ( index >= 0 )
        {
        delete iEntries[index].iText;
        iEntries[index] = aEntry;
        }
    else if ( const TInt error = iEntries.Append( aEntry ) )
        {
        delete aEntry.iText;
        User::Leave( error );
        }
    SaveL();
    }

void CSettingsStore::LoadL()
    {
    _LIT( KName, "settings.dat" );
    User::LeaveIfError( iFs.CreatePrivatePath( EDriveC ) );
    User::LeaveIfError( iFs.PrivatePath( iFile ) );
    iFile.Insert( 0, _L( "c:" ) );
    iFile.Append( KName );

    RFileReadStream stream;
    User::LeaveIfError( stream.Open( iFs, iFile, EFileRead ) );
    CleanupClosePushL( stream );
    for ( TInt count = stream.ReadInt32L(); count > 0; --count )
        {
        TEntry entry = { stream.ReadUint32L(), 0, NULL };
        if ( stream.ReadInt8L() )
            entry.iText = HBufC::NewL( stream, KMaxText );
        else
            entry.iValue = stream.ReadInt32L();
        if ( const TInt error = iEntries.Append( entry ) )
            {
            delete entry.iText;
            User::Leave( error );
            }
        }
    CleanupStack::PopAndDestroy( &stream );
    }

void CSettingsStore::SaveL()
    {
    TFileName temporary( iFile );
    temporary.Append( '~' );
    RFileWriteStream stream;
    User::LeaveIfError( stream.Replace( iFs, temporary, EFileWrite ) );
    CleanupClosePushL( stream );
    stream.WriteInt32L( iEntries.Count() );
    for ( TInt i = 0; i < iEntries.Count(); ++i )
        {
        const TEntry& entry = iEntries[i];
        stream.WriteUint32L( entry.iKey );
        stream.WriteInt8L( entry.iText != NULL );
        if ( entry.iText )
            stream << *entry.iText;
        else
            stream.WriteInt32L( entry.iValue );
        }
    stream.CommitL();
    CleanupStack::PopAndDestroy( &stream );
    User::LeaveIfError( iFs.Replace( temporary, iFile ) );
    }
