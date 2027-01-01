/*
* Copyright (c) 2009 Nokia Corporation and/or its subsidiary(-ies).
* All rights reserved.
* This component and the accompanying materials are made available
* under the terms of "Eclipse Public License v1.0"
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
*/

// The browser's functions of AVKON's generated layout headers (aknlayout.cdl.h,
// aknlayoutscalable_avkon.cdl.h, aknlayoutscalable_apps.cdl.h, applayout.cdl.h, skinlayout.cdl.h
// and layoutmetadata.cdl.h), which together have 8 MB of them.
#ifndef LAYOUTS_H
#define LAYOUTS_H

#include <AknLayout2Def.h>
#include <AknLayout2ScalableDef.h>
#include <CdlEngine.h>

namespace AknLayout {

const TUid KInterface = { 0x101fe1dd };

inline TAknWindowLineLayout popup_find_window()
{
    return reinterpret_cast<TAknWindowLineLayout (*)()>(CdlEngine::GetFunction(KInterface, 525))();
}

inline TAknWindowLineLayout find_pane()
{
    return reinterpret_cast<TAknWindowLineLayout (*)()>(CdlEngine::GetFunction(KInterface, 106))();
}

inline TAknWindowLineLayout list_gen_pane(TInt aIndex_H)
{
    return reinterpret_cast<TAknWindowLineLayout (*)(TInt)>(CdlEngine::GetFunction(KInterface, 105))(aIndex_H);
}

inline TAknWindowLineLayout Find_pane_elements_Line_4()
{
    return reinterpret_cast<TAknWindowLineLayout (*)()>(CdlEngine::GetFunction(KInterface, 315))();
}

inline TAknWindowLineLayout A_column()
{
    return reinterpret_cast<TAknWindowLineLayout (*)()>(CdlEngine::GetFunction(KInterface, 110))();
}

inline TAknWindowLineLayout main_pane(const TRect& aParentRect, TInt aCommon1, TInt aIndex_t, TInt aIndex_b)
{
    return reinterpret_cast<TAknWindowLineLayout (*)(const TRect&, TInt, TInt, TInt)>(CdlEngine::GetFunction(KInterface, 3))(aParentRect, aCommon1, aIndex_t, aIndex_b);
}

} // namespace AknLayout

namespace AknLayoutScalable_Avkon {

const TUid KInterface = { 0x1020384e };

inline TAknTextComponentLayout input_popup_find_pane_t1(TInt aVariety, TInt aCol = 0, TInt aRow = 0)
{
    return reinterpret_cast<TAknTextComponentLayout (*)(TInt, TInt, TInt)>(CdlEngine::GetFunction(KInterface, 1156))(aVariety, aCol, aRow);
}

inline TAknWindowComponentLayout list_single_graphic_pane_g1(TInt aVariety, TInt aCol = 0, TInt aRow = 0)
{
    return reinterpret_cast<TAknWindowComponentLayout (*)(TInt, TInt, TInt)>(CdlEngine::GetFunction(KInterface, 788))(aVariety, aCol, aRow);
}

inline TAknTextComponentLayout input_find_pane_t1(TInt aVariety, TInt aCol = 0, TInt aRow = 0)
{
    return reinterpret_cast<TAknTextComponentLayout (*)(TInt, TInt, TInt)>(CdlEngine::GetFunction(KInterface, 1137))(aVariety, aCol, aRow);
}

} // namespace AknLayoutScalable_Avkon

namespace AknLayoutScalable_Apps {

const TUid KInterface = { 0x1020384f };

inline TAknWindowComponentLayout list_single_graphic_popup_wml_pane_g1(TInt aVariety = 0, TInt aCol = 0, TInt aRow = 0)
{
    return reinterpret_cast<TAknWindowComponentLayout (*)(TInt, TInt, TInt)>(CdlEngine::GetFunction(KInterface, 860))(aVariety, aCol, aRow);
}

inline TAknWindowComponentLayout list_single_graphic_popup_wml_pane_g2(TInt aVariety = 0, TInt aCol = 0, TInt aRow = 0)
{
    return reinterpret_cast<TAknWindowComponentLayout (*)(TInt, TInt, TInt)>(CdlEngine::GetFunction(KInterface, 861))(aVariety, aCol, aRow);
}

inline TAknTextComponentLayout list_single_graphic_popup_wml_pane_t1(TInt aVariety = 0, TInt aCol = 0, TInt aRow = 0)
{
    return reinterpret_cast<TAknTextComponentLayout (*)(TInt, TInt, TInt)>(CdlEngine::GetFunction(KInterface, 864))(aVariety, aCol, aRow);
}

} // namespace AknLayoutScalable_Apps

namespace SkinLayout {

const TUid KInterface = { 0x01005c19 };

inline TAknWindowLineLayout Column_background_and_list_slice_skin_placing_Line_2()
{
    return reinterpret_cast<TAknWindowLineLayout (*)()>(CdlEngine::GetFunction(KInterface, 36))();
}

} // namespace SkinLayout

namespace AppLayout {

const TUid KInterface = { 0x101ff6c7 };

inline TAknWindowLineLayout list_single_graphic_popup_wml_pane(TInt aIndex_t)
{
    return reinterpret_cast<TAknWindowLineLayout (*)(TInt)>(CdlEngine::GetFunction(KInterface, 901))(aIndex_t);
}

} // namespace AppLayout

namespace Layout_Meta_Data {

const TUid KInterface = { 0x10204fc6 };

inline TBool IsLandscapeOrientation()
{
    return reinterpret_cast<TBool (*)()>(CdlEngine::GetFunction(KInterface, 0))();
}

} // namespace Layout_Meta_Data

#endif // LAYOUTS_H
