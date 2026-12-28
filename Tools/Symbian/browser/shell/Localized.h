// The program's texts, in Chinese on a phone that speaks it.
#pragma once

#include <e32std.h>

inline TBool IsChinese()
{
    const TInt language = User::Language() & 0x3FF; // Without the dialect.
    return language == ELangTaiwanChinese || language == ELangHongKongChinese || language == ELangPrcChinese;
}

template<TInt ChineseSize, TInt EnglishSize>
inline TPtrC Localized(const char16_t (&aChinese)[ChineseSize], const char16_t (&aEnglish)[EnglishSize])
{
    return IsChinese() ? TPtrC(reinterpret_cast<const TText16*>(aChinese), ChineseSize - 1)
                       : TPtrC(reinterpret_cast<const TText16*>(aEnglish), EnglishSize - 1);
}
