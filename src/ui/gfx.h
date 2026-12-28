// Thin Direct2D / DirectWrite wrapper. All coordinates are DIPs.
#pragma once
#include "../app.h"
#include <d2d1.h>
#include <dwrite.h>
#include "icons_gen.h"

struct Color { float r, g, b, a; };
Color Rgba(uint32_t rgba);
Color Lerp(Color a, Color b, float t);
Color Alpha(Color c, float a);

struct RectF {
    float x, y, w, h;
    float r() const { return x + w; }
    float b() const { return y + h; }
    bool contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};
RectF R(float x, float y, float w, float h);
RectF Inset(RectF r, float d);
RectF Inset(RectF r, float dx, float dy);

enum TextStyle { TS_MICRO, TS_CAPTION, TS_CAPTION_STRONG, TS_BODY, TS_BODY_STRONG, TS_SUBTITLE, TS_TITLE, TS_DISPLAY, TS_COUNT };
float LineHeight(TextStyle s);

enum TextFlags : unsigned {
    TF_LEFT = 0, TF_CENTER = 1, TF_RIGHT = 2,
    TF_VTOP = 0, TF_VCENTER = 4,
    TF_TABULAR = 8,
    TF_ELLIPSIS = 16,
    TF_WRAP = 32,
    TF_MEASURE = 64,   // don't draw
};

struct TextSize { float w, h; };

class Gfx {
public:
    bool InitFactories();
    void Shutdown();
    bool BeginFrame(HWND hwnd, float dpi);
    bool EndFrame();               // false if the device was lost
    void Resize(UINT w, UINT h);
    void DiscardDevice();
    bool HasTarget() const { return rt != nullptr; }

    float Snap(float v) const;
    float Hair() const;            // 1 px (2 px at 200 %+) in DIPs

    void Clear(Color c);
    void Fill(RectF r, Color c);
    void FillRR(RectF r, float rad, Color c);
    void StrokeRR(RectF r, float rad, Color c, float width);   // stroke drawn inside r
    void Line(float x0, float y0, float x1, float y1, Color c, float width, ID2D1StrokeStyle* style = nullptr);
    void FillCircle(float cx, float cy, float rad, Color c);
    void StrokeCircle(float cx, float cy, float rad, Color c, float width);
    void FillGeometry(ID2D1Geometry* geo, Color c);
    void StrokeGeometry(ID2D1Geometry* geo, Color c, float width, ID2D1StrokeStyle* style);
    void Shadow(RectF r, float rad, float blur, float dy, Color c);   // stacked approximation

    TextSize Text(const wchar_t* s, RectF box, TextStyle st, Color c, unsigned flags);
    TextSize Measure(const wchar_t* s, TextStyle st, float maxW = 10000, unsigned flags = 0);

    void Icon(int icon, float x, float y, float size, Color c);
    void Spinner(float x, float y, float size, float angleDeg, Color track, Color arc, float width);

    void PushClip(RectF r);
    void PopClip();
    void PushOpacity(float opacity);
    void PopOpacity();
    void Translate(float dx, float dy);   // adds to the current transform
    void ResetTransform();

    ID2D1PathGeometry* NewPath();          // caller releases
    ID2D1StrokeStyle* round = nullptr;     // round caps and joins
    ID2D1StrokeStyle* dashStandby = nullptr;
    ID2D1StrokeStyle* dotModified = nullptr;
    ID2D1StrokeStyle* dash2 = nullptr;
    ID2D1StrokeStyle* dashPage = nullptr;  // dash-dot, for the page file line
    ID2D1Factory* factory = nullptr;

private:
    void ApplyTransform();
    IDWriteTextLayout* Layout(const wchar_t* s, TextStyle st, float w, float h, unsigned flags);

    IDWriteFactory* dw = nullptr;
    ID2D1HwndRenderTarget* rt = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;
    IDWriteTextFormat* fmt[TS_COUNT] = {};
    IDWriteTypography* tnum = nullptr;
    IDWriteInlineObject* ellipsis[TS_COUNT] = {};
    ID2D1PathGeometry* iconGeo[IC_COUNT][4] = {};
    ID2D1StrokeStyle* iconDash[2] = {};
    ID2D1PathGeometry* spinArc = nullptr;
    ID2D1Layer* layers[4] = {};
    int layerDepth = 0;
    HWND hwnd = nullptr;
    float dpi = 96, scale = 1;
    float tx = 0, ty = 0;
};
