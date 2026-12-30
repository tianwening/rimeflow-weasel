#pragma once

#include <d2d1.h>
#include <dwrite.h>

namespace weasel {

enum class RimeFlowModeGlyph { Chinese, English, FullWidth, HalfWidth };

bool DrawRimeFlowModeTip(ID2D1RenderTarget& target,
                        ID2D1Factory& geometry_factory,
                        IDWriteFactory& text_factory,
                        ID2D1SolidColorBrush& brush,
                        RimeFlowModeGlyph glyph,
                        const D2D1_RECT_F& bounds,
                        float dpi_scale,
                        bool dark);

}  // namespace weasel
