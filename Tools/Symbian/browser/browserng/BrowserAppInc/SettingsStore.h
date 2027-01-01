#ifndef SETTINGS_STORE_H
#define SETTINGS_STORE_H

#include <e32base.h>
#include <f32file.h>

// The browser's settings, by the numbers of BrowserUiSDKCRKeys.h. They are not
// in the phone browser's repository, whose values differ between releases.
class CSettingsStore : public CBase
    {
public:
    static CSettingsStore* NewL( RFs& aFs );
    ~CSettingsStore();

    TInt Get( TUint32 aKey, TInt& aValue ) const;
    TInt Get( TUint32 aKey, TDes& aValue ) const;
    TInt Set( TUint32 aKey, TInt aValue );
    TInt Set( TUint32 aKey, const TDesC& aValue );

private:
    struct TEntry
        {
        TUint32 iKey;
        TInt iValue;
        HBufC* iText; // NULL for a number
        };

    CSettingsStore( RFs& aFs );
    void LoadL();
    void SaveL();
    void SetL( const TEntry& aEntry );
    TInt Find( TUint32 aKey ) const;

    RFs& iFs;
    TFileName iFile;
    RArray<TEntry> iEntries;
    };

#endif
