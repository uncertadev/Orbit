#pragma once

#include "Common.h"

namespace orbit {

// Simge etiketi: koyu temada beyaz + soft halo; açık temada koyu yazı + hafif derinlik gölgesi
void DrawDesktopIconLabel(ID2D1RenderTarget* rt, const wchar_t* text, UINT32 length,
                          IDWriteTextFormat* format, const D2D1_RECT_F& layoutRect, bool darkTheme);

void InitDesktopLabelPainting();
void UninitDesktopLabelPainting();

}  // namespace orbit
