#include "RimeFlowModeTip.h"

#include <algorithm>
#include <wrl/client.h>

namespace weasel {
namespace {

using D2D1::Point2F;
using D2D1::QuadraticBezierSegment;
using Microsoft::WRL::ComPtr;

// The language glyphs match the approved 24-unit macOS SVGs.
void AddChineseGlyph(ID2D1GeometrySink& path) {
  path.BeginFigure(Point2F(3.74f, 7.77f), D2D1_FIGURE_BEGIN_FILLED);
  path.AddQuadraticBezier(
      QuadraticBezierSegment(Point2F(4.88f, 7.94f), Point2F(6.13f, 7.89f)));
  path.AddLine(Point2F(18.15f, 7.48f));
  path.AddQuadraticBezier(
      QuadraticBezierSegment(Point2F(19.4f, 7.41f), Point2F(20.23f, 7.04f)));
  path.AddLine(Point2F(20.13f, 15.93f));
  path.AddQuadraticBezier(
      QuadraticBezierSegment(Point2F(19.32f, 16.87f), Point2F(18.11f, 16.99f)));
  path.AddLine(Point2F(5.91f, 17.02f));
  path.AddQuadraticBezier(
      QuadraticBezierSegment(Point2F(4.87f, 17.02f), Point2F(3.88f, 17.33f)));
  path.EndFigure(D2D1_FIGURE_END_CLOSED);

  path.BeginFigure(Point2F(5.8f, 9.5f), D2D1_FIGURE_BEGIN_FILLED);
  path.AddLine(Point2F(5.92f, 15.41f));
  path.AddLine(Point2F(18.06f, 15.19f));
  path.AddLine(Point2F(18.24f, 9.09f));
  path.EndFigure(D2D1_FIGURE_END_CLOSED);

  path.BeginFigure(Point2F(10.95f, 3.58f), D2D1_FIGURE_BEGIN_FILLED);
  path.AddQuadraticBezier(
      QuadraticBezierSegment(Point2F(12.07f, 3.63f), Point2F(13.07f, 2.96f)));
  path.AddQuadraticBezier(
      QuadraticBezierSegment(Point2F(12.79f, 7.64f), Point2F(12.83f, 14.8f)));
  path.AddLine(Point2F(12.85f, 19.59f));
  path.AddQuadraticBezier(
      QuadraticBezierSegment(Point2F(12.67f, 20.45f), Point2F(11.4f, 20.88f)));
  path.AddLine(Point2F(11.19f, 20.96f));
  path.AddQuadraticBezier(
      QuadraticBezierSegment(Point2F(11.19f, 14.78f), Point2F(11.11f, 9.85f)));
  path.AddQuadraticBezier(
      QuadraticBezierSegment(Point2F(11.08f, 5.91f), Point2F(10.95f, 3.58f)));
  path.EndFigure(D2D1_FIGURE_END_CLOSED);
}

void AddEnglishGlyph(ID2D1GeometrySink& path) {
  path.BeginFigure(Point2F(3.29f, 19.18f), D2D1_FIGURE_BEGIN_FILLED);
  path.AddQuadraticBezier(
      QuadraticBezierSegment(Point2F(4.91f, 18.99f), Point2F(5.47f, 17.66f)));
  path.AddLine(Point2F(11.36f, 4.56f));
  path.AddLine(Point2F(12.96f, 4.03f));
  path.AddLine(Point2F(18.73f, 17.37f));
  path.AddQuadraticBezier(
      QuadraticBezierSegment(Point2F(19.39f, 18.8f), Point2F(20.71f, 19.06f)));
  path.AddLine(Point2F(20.68f, 19.84f));
  path.AddLine(Point2F(15.51f, 19.84f));
  path.AddLine(Point2F(15.42f, 19.12f));
  path.AddQuadraticBezier(
      QuadraticBezierSegment(Point2F(16.89f, 19.03f), Point2F(16.33f, 17.54f)));
  path.AddLine(Point2F(11.77f, 7.15f));
  path.AddLine(Point2F(7.04f, 17.97f));
  path.AddQuadraticBezier(
      QuadraticBezierSegment(Point2F(6.63f, 18.99f), Point2F(8.07f, 19.1f)));
  path.AddLine(Point2F(7.99f, 19.84f));
  path.AddLine(Point2F(3.27f, 19.84f));
  path.EndFigure(D2D1_FIGURE_END_CLOSED);

  path.BeginFigure(Point2F(8.14f, 13.9f), D2D1_FIGURE_BEGIN_FILLED);
  path.AddLine(Point2F(15.68f, 13.64f));
  path.AddLine(Point2F(16.13f, 15.14f));
  path.AddLine(Point2F(7.56f, 15.36f));
  path.EndFigure(D2D1_FIGURE_END_CLOSED);
}

}  // namespace

bool DrawRimeFlowModeTip(ID2D1RenderTarget& target,
                        ID2D1Factory& geometry_factory,
                        IDWriteFactory& text_factory,
                        ID2D1SolidColorBrush& brush,
                        RimeFlowModeGlyph glyph,
                        const D2D1_RECT_F& bounds,
                        float dpi_scale,
                        bool dark) {
  const float size = (std::min)({18.0f * dpi_scale, bounds.right - bounds.left,
                                bounds.bottom - bounds.top});
  if (size <= 0)
    return false;
  const float left = (bounds.left + bounds.right - size) / 2.0f;
  const float top = (bounds.top + bounds.bottom - size) / 2.0f;
  const bool chinese = glyph == RimeFlowModeGlyph::Chinese;
  const UINT32 ink = chinese ? (dark ? 0x9ac3b7 : 0x3b685f)
                             : (dark ? 0xf1e8dc : 0x29241f);

  if (glyph == RimeFlowModeGlyph::FullWidth ||
      glyph == RimeFlowModeGlyph::HalfWidth) {
    ComPtr<IDWriteTextFormat> format;
    if (FAILED(text_factory.CreateTextFormat(
            L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_MEDIUM,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            size * (14.0f / 18.0f), L"zh-CN", format.GetAddressOf())))
      return false;
    format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    const wchar_t* text = glyph == RimeFlowModeGlyph::FullWidth ? L"\u5168"
                                                               : L"\u534a";
    brush.SetColor(D2D1::ColorF(ink));
    target.DrawText(text, 1, format.Get(),
                    D2D1::RectF(left, top, left + size, top + size), &brush);
    return true;
  }

  ComPtr<ID2D1PathGeometry> geometry;
  if (FAILED(geometry_factory.CreatePathGeometry(geometry.GetAddressOf())))
    return false;
  ComPtr<ID2D1GeometrySink> sink;
  if (FAILED(geometry->Open(sink.GetAddressOf())))
    return false;
  sink->SetFillMode(D2D1_FILL_MODE_WINDING);
  if (chinese)
    AddChineseGlyph(*sink.Get());
  else
    AddEnglishGlyph(*sink.Get());
  if (FAILED(sink->Close()))
    return false;

  D2D1_MATRIX_3X2_F previous;
  target.GetTransform(&previous);
  const float scale = size / 24.0f;
  const auto glyph_transform = D2D1::Matrix3x2F::Scale(scale, scale) *
                               D2D1::Matrix3x2F::Translation(left, top);
  target.SetTransform(glyph_transform * previous);
  brush.SetColor(D2D1::ColorF(ink));
  target.FillGeometry(geometry.Get(), &brush);
  target.SetTransform(previous);
  return true;
}

}  // namespace weasel
