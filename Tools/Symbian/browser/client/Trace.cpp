#include "Trace.h"

#include "ClientProgram.h"

#include <e32debug.h>
#include <f32file.h>

const TInt KMaximumSize = 32 * 1024;

void TraceLine(const TDesC8& aLine)
    {
    RFs fs;
    if (fs.Connect() != KErrNone)
        return;
    const TPtrC path = ClientTraceFile();
    fs.MkDirAll(path);
    RFile file;
    TInt error = file.Open(fs, path, EFileWrite | EFileShareAny);
    if (error == KErrNotFound)
        error = file.Create(fs, path, EFileWrite | EFileShareAny);
    if (!error)
        {
        TInt position = 0;
        file.Size(position);
        if (position > KMaximumSize)
            file.SetSize(0);
        position = 0;
        file.Seek(ESeekEnd, position);
        TTime now;
        now.HomeTime();
        TDateTime time = now.DateTime();
        TBuf8<32> stamp;
        stamp.Format(_L8("%02d:%02d:%02d "), time.Hour(), time.Minute(), time.Second());
        file.Write(stamp);
        file.Write(aLine);
        file.Write(_L8("\r\n"));
        file.Close();
        }
    fs.Close();
    }

void Trace(const char* aText, TInt aValue)
    {
    TBuf8<160> line;
    line.Copy(TPtrC8(reinterpret_cast<const TUint8*>(aText)).Left(120));
    line.AppendFormat(_L8(" %d"), aValue);
    RDebug::RawPrint(line);
    TraceLine(line);
    }
