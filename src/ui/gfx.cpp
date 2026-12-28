#include "gfx.h"
#include <math.h>
#include <float.h>
#include <stdlib.h>

template <class T> static void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

Color Rgba(uint32_t v) {
    Color c = { ((v >> 24) & 255) / 255.0f, ((v >> 16) & 255) / 255.0f, ((v >> 8) & 255) / 255.0f, (v & 255) / 255.0f };
    return c;
}
Color Lerp(Color a, Color b, float t) {
    if (t <= 0) return a;
    if (t >= 1) return b;
    Color c = { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t };
    return c;
}
Color Alpha(Color c, float a) { c.a *= a; return c; }
RectF R(float x, float y, float w, float h) { RectF r = { x, y, w, h }; return r; }
RectF Inset(RectF r, float d) { return R(r.x + d, r.y + d, r.w - 2 * d, r.h - 2 * d); }
RectF Inset(RectF r, float dx, float dy) { return R(r.x + dx, r.y + dy, r.w - 2 * dx, r.h - 2 * dy); }

static const struct { float size, line; DWRITE_FONT_WEIGHT weight; } kStyles[TS_COUNT] = {
    { 11, 14, DWRITE_FONT_WEIGHT_REGULAR },   // micro
    { 12, 16, DWRITE_FONT_WEIGHT_REGULAR },   // caption
    { 12, 16, DWRITE_FONT_WEIGHT_SEMI_BOLD }, // caption strong
    { 14, 20, DWRITE_FONT_WEIGHT_REGULAR },   // body
    { 14, 20, DWRITE_FONT_WEIGHT_SEMI_BOLD }, // body strong
    { 16, 22, DWRITE_FONT_WEIGHT_SEMI_BOLD }, // subtitle
    { 20, 28, DWRITE_FONT_WEIGHT_SEMI_BOLD }, // title
    { 32, 40, DWRITE_FONT_WEIGHT_SEMI_BOLD }, // display
};
float LineHeight(TextStyle s) { return kStyles[s].line; }

static inline D2D1_COLOR_F DC(Color c) { D2D1_COLOR_F d = { c.r, c.g, c.b, c.a }; return d; }
static inline D2D1_RECT_F DR(RectF r) { D2D1_RECT_F d = { r.x, r.y, r.x + r.w, r.y + r.h }; return d; }
static inline D2D1_POINT_2F DP(float x, float y) { D2D1_POINT_2F p = { x, y }; return p; }

// ---------------------------------------------------------------- SVG path -> D2D geometry
namespace {
struct PathParser {
    const char* p;
    void ws() { while (*p == ' ' || *p == ',' || *p == '\t' || *p == '\n') p++; }
    bool num(float* out) {
        ws();
        const char* s = p;
        if (*p == '-' || *p == '+') p++;
        bool digits = false;
        while (*p >= '0' && *p <= '9') { p++; digits = true; }
        if (*p == '.') { p++; while (*p >= '0' && *p <= '9') { p++; digits = true; } }
        if (!digits) { p = s; return false; }
        if (*p == 'e' || *p == 'E') {
            const char* e = p++;
            if (*p == '-' || *p == '+') p++;
            if (*p >= '0' && *p <= '9') { while (*p >= '0' && *p <= '9') p++; } else p = e;
        }
        *out = (float)atof(s);
        return true;
    }
    bool flag(int* out) {
        ws();
        if (*p == '0' || *p == '1') { *out = *p - '0'; p++; return true; }
        return false;
    }
};
} // namespace

// SVG elliptical arc -> cubic Béziers (endpoint parameterisation, SVG spec F.6).
static void AddSvgArc(ID2D1GeometrySink* sink, float x1, float y1, float rx, float ry, float phiDeg,
                      int large, int sweep, float x2, float y2) {
    if (rx == 0 || ry == 0 || (x1 == x2 && y1 == y2)) { sink->AddLine(DP(x2, y2)); return; }
    const double PI = 3.14159265358979323846;
    double phi = phiDeg * PI / 180.0, cp = cos(phi), sp = sin(phi);
    double dx = (x1 - x2) / 2.0, dy = (y1 - y2) / 2.0;
    double x1p = cp * dx + sp * dy, y1p = -sp * dx + cp * dy;
    double rxa = fabs(rx), rya = fabs(ry);
    double lam = (x1p * x1p) / (rxa * rxa) + (y1p * y1p) / (rya * rya);
    if (lam > 1) { double k = sqrt(lam); rxa *= k; rya *= k; }
    double num = rxa * rxa * rya * rya - rxa * rxa * y1p * y1p - rya * rya * x1p * x1p;
    double den = rxa * rxa * y1p * y1p + rya * rya * x1p * x1p;
    double co = den > 0 ? sqrt(num > 0 ? num / den : 0) : 0;
    if (large == sweep) co = -co;
    double cxp = co * rxa * y1p / rya, cyp = -co * rya * x1p / rxa;
    double cx = cp * cxp - sp * cyp + (x1 + x2) / 2.0, cy = sp * cxp + cp * cyp + (y1 + y2) / 2.0;
    double ux = (x1p - cxp) / rxa, uy = (y1p - cyp) / rya, vx = (-x1p - cxp) / rxa, vy = (-y1p - cyp) / rya;
    double th1 = atan2(uy, ux);
    double dth = atan2(ux * vy - uy * vx, ux * vx + uy * vy);
    if (!sweep && dth > 0) dth -= 2 * PI;
    else if (sweep && dth < 0) dth += 2 * PI;
    int segs = (int)ceil(fabs(dth) / (PI / 2) - 1e-6);
    if (segs < 1) segs = 1;
    double delta = dth / segs;
    double t = 4.0 / 3.0 * tan(delta / 4);
    double a = th1;
    for (int i = 0; i < segs; i++) {
        double c1 = cos(a), s1 = sin(a), c2 = cos(a + delta), s2 = sin(a + delta);
        double e1x = c1 - t * s1, e1y = s1 + t * c1;   // unit-circle control points
        double e2x = c2 + t * s2, e2y = s2 - t * c2;
        D2D1_BEZIER_SEGMENT b;
        b.point1 = DP((float)(cx + cp * rxa * e1x - sp * rya * e1y), (float)(cy + sp * rxa * e1x + cp * rya * e1y));
        b.point2 = DP((float)(cx + cp * rxa * e2x - sp * rya * e2y), (float)(cy + sp * rxa * e2x + cp * rya * e2y));
        b.point3 = (i == segs - 1) ? DP(x2, y2) : DP((float)(cx + cp * rxa * c2 - sp * rya * s2), (float)(cy + sp * rxa * c2 + cp * rya * s2));
        sink->AddBezier(&b);
        a += delta;
    }
}

static ID2D1PathGeometry* BuildPath(ID2D1Factory* f, const char* d) {
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(f->CreatePathGeometry(&geo))) return nullptr;
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink))) { geo->Release(); return nullptr; }
    sink->SetFillMode(D2D1_FILL_MODE_WINDING);
    PathParser ps = { d };
    float cx = 0, cy = 0, sx = 0, sy = 0, lcx = 0, lcy = 0;
    char cmd = 0, prev = 0;
    bool open = false;
    for (;;) {
        ps.ws();
        if (!*ps.p) break;
        char ch = *ps.p;
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')) { cmd = ch; ps.p++; }
        else if (!cmd) break;
        bool rel = cmd >= 'a';
        char C = (char)(rel ? cmd - 32 : cmd);
        float ox = rel ? cx : 0, oy = rel ? cy : 0;
        if (C == 'Z') {
            if (open) { sink->EndFigure(D2D1_FIGURE_END_CLOSED); open = false; }
            cx = sx; cy = sy;
            prev = 'Z';
            cmd = 0;
            continue;
        }
        float a[7];
        int fl[2];
        switch (C) {
        case 'M':
            if (!ps.num(&a[0]) || !ps.num(&a[1])) goto done;
            if (open) sink->EndFigure(D2D1_FIGURE_END_OPEN);
            cx = ox + a[0]; cy = oy + a[1]; sx = cx; sy = cy;
            sink->BeginFigure(DP(cx, cy), D2D1_FIGURE_BEGIN_FILLED);
            open = true;
            cmd = rel ? 'l' : 'L';
            break;
        case 'L':
            if (!ps.num(&a[0]) || !ps.num(&a[1])) goto done;
            cx = ox + a[0]; cy = oy + a[1];
            sink->AddLine(DP(cx, cy));
            break;
        case 'H':
            if (!ps.num(&a[0])) goto done;
            cx = ox + a[0];
            sink->AddLine(DP(cx, cy));
            break;
        case 'V':
            if (!ps.num(&a[0])) goto done;
            cy = oy + a[0];
            sink->AddLine(DP(cx, cy));
            break;
        case 'C': {
            for (int i = 0; i < 6; i++) if (!ps.num(&a[i])) goto done;
            D2D1_BEZIER_SEGMENT b = { DP(ox + a[0], oy + a[1]), DP(ox + a[2], oy + a[3]), DP(ox + a[4], oy + a[5]) };
            sink->AddBezier(&b);
            lcx = ox + a[2]; lcy = oy + a[3]; cx = ox + a[4]; cy = oy + a[5];
            break;
        }
        case 'S': {
            for (int i = 0; i < 4; i++) if (!ps.num(&a[i])) goto done;
            float c1x = cx, c1y = cy;
            if (prev == 'C' || prev == 'S') { c1x = 2 * cx - lcx; c1y = 2 * cy - lcy; }
            D2D1_BEZIER_SEGMENT b = { DP(c1x, c1y), DP(ox + a[0], oy + a[1]), DP(ox + a[2], oy + a[3]) };
            sink->AddBezier(&b);
            lcx = ox + a[0]; lcy = oy + a[1]; cx = ox + a[2]; cy = oy + a[3];
            break;
        }
        case 'Q': {
            for (int i = 0; i < 4; i++) if (!ps.num(&a[i])) goto done;
            D2D1_QUADRATIC_BEZIER_SEGMENT q = { DP(ox + a[0], oy + a[1]), DP(ox + a[2], oy + a[3]) };
            sink->AddQuadraticBezier(&q);
            lcx = ox + a[0]; lcy = oy + a[1]; cx = ox + a[2]; cy = oy + a[3];
            break;
        }
        case 'T': {
            for (int i = 0; i < 2; i++) if (!ps.num(&a[i])) goto done;
            float qx = cx, qy = cy;
            if (prev == 'Q' || prev == 'T') { qx = 2 * cx - lcx; qy = 2 * cy - lcy; }
            D2D1_QUADRATIC_BEZIER_SEGMENT q = { DP(qx, qy), DP(ox + a[0], oy + a[1]) };
            sink->AddQuadraticBezier(&q);
            lcx = qx; lcy = qy; cx = ox + a[0]; cy = oy + a[1];
            break;
        }
        case 'A': {
            if (!ps.num(&a[0]) || !ps.num(&a[1]) || !ps.num(&a[2]) || !ps.flag(&fl[0]) || !ps.flag(&fl[1]) || !ps.num(&a[3]) || !ps.num(&a[4])) goto done;
            float nx = ox + a[3], ny = oy + a[4];
            AddSvgArc(sink, cx, cy, a[0], a[1], a[2], fl[0], fl[1], nx, ny);
            cx = nx; cy = ny;
            break;
        }
        default:
            goto done;
        }
        prev = C;
    }
done:
    if (open) sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    sink->Release();
    return geo;
}

// ---------------------------------------------------------------- lifecycle
bool Gfx::InitFactories() {
    if (factory) return true;
    D2D1_FACTORY_OPTIONS opt = { D2D1_DEBUG_LEVEL_NONE };
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), &opt, (void**)&factory))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&dw))) return false;

    for (int i = 0; i < TS_COUNT; i++) {
        if (FAILED(dw->CreateTextFormat(L"Segoe UI", nullptr, kStyles[i].weight, DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL, kStyles[i].size, L"en-us", &fmt[i]))) return false;
        fmt[i]->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, kStyles[i].line, kStyles[i].line * 0.78f);
        fmt[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        dw->CreateEllipsisTrimmingSign(fmt[i], &ellipsis[i]);
    }
    if (SUCCEEDED(dw->CreateTypography(&tnum))) {
        DWRITE_FONT_FEATURE ff = { DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1 };
        tnum->AddFontFeature(ff);
    }

    D2D1_STROKE_STYLE_PROPERTIES sp = { D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                        D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f };
    factory->CreateStrokeStyle(&sp, nullptr, 0, &round);
    // Dashes are in multiples of the stroke width.
    {
        D2D1_STROKE_STYLE_PROPERTIES p = { D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
                                           D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_CUSTOM, 0.0f };
        float d[2] = { 4.0f / 1.5f, 3.0f / 1.5f };
        factory->CreateStrokeStyle(&p, d, 2, &dashStandby);
        float d2[2] = { 1.0f, 1.0f };
        factory->CreateStrokeStyle(&p, d2, 2, &dash2);
        float d3[4] = { 5.0f, 1.5f, 1.0f, 1.5f };
        factory->CreateStrokeStyle(&p, d3, 4, &dashPage);
    }
    {
        D2D1_STROKE_STYLE_PROPERTIES p = { D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                           D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_CUSTOM, 0.0f };
        float d[2] = { 0.0f, 3.5f / 2.0f };
        factory->CreateStrokeStyle(&p, d, 2, &dotModified);
        float pend[2] = { 2.2f / 1.5f, 2.2f / 1.5f };
        factory->CreateStrokeStyle(&p, pend, 2, &iconDash[0]);
        float mk[2] = { 1.0f, 1.0f };
        factory->CreateStrokeStyle(&p, mk, 2, &iconDash[1]);
    }
    for (int i = 0; i < IC_COUNT; i++)
        for (int j = 0; j < kIcons[i].count && j < 4; j++)
            iconGeo[i][j] = BuildPath(factory, kIcons[i].parts[j].d);

    // Spinner arc: the top quarter of a circle of radius 7 around (8, 8).
    {
        const float PI = 3.14159265f, r = 7.0f;
        float a0 = -135 * PI / 180, a1 = -45 * PI / 180;
        if (SUCCEEDED(factory->CreatePathGeometry(&spinArc))) {
            ID2D1GeometrySink* s = nullptr;
            if (SUCCEEDED(spinArc->Open(&s))) {
                s->BeginFigure(DP(8 + r * cosf(a0), 8 + r * sinf(a0)), D2D1_FIGURE_BEGIN_HOLLOW);
                AddSvgArc(s, 8 + r * cosf(a0), 8 + r * sinf(a0), r, r, 0, 0, 1, 8 + r * cosf(a1), 8 + r * sinf(a1));
                s->EndFigure(D2D1_FIGURE_END_OPEN);
                s->Close();
                s->Release();
            }
        }
    }
    return true;
}

void Gfx::DiscardDevice() {
    for (int i = 0; i < 4; i++) SafeRelease(layers[i]);
    SafeRelease(brush);
    SafeRelease(rt);
}

void Gfx::Shutdown() {
    DiscardDevice();
    for (int i = 0; i < IC_COUNT; i++) for (int j = 0; j < 4; j++) SafeRelease(iconGeo[i][j]);
    SafeRelease(iconDash[0]);
    SafeRelease(iconDash[1]);
    SafeRelease(spinArc);
    SafeRelease(round);
    SafeRelease(dashStandby);
    SafeRelease(dotModified);
    SafeRelease(dash2);
    SafeRelease(dashPage);
    SafeRelease(tnum);
    for (int i = 0; i < TS_COUNT; i++) { SafeRelease(ellipsis[i]); SafeRelease(fmt[i]); }
    SafeRelease(dw);
    SafeRelease(factory);
}

bool Gfx::BeginFrame(HWND h, float d) {
    hwnd = h;
    dpi = d;
    scale = d / 96.0f;
    if (!rt) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        D2D1_RENDER_TARGET_PROPERTIES rp;
        ZeroMemory(&rp, sizeof(rp));
        rp.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;
        rp.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
        rp.pixelFormat.alphaMode = D2D1_ALPHA_MODE_IGNORE;
        rp.dpiX = dpi;
        rp.dpiY = dpi;
        D2D1_HWND_RENDER_TARGET_PROPERTIES hp;
        hp.hwnd = hwnd;
        hp.pixelSize.width = (UINT32)(rc.right - rc.left);
        hp.pixelSize.height = (UINT32)(rc.bottom - rc.top);
        hp.presentOptions = D2D1_PRESENT_OPTIONS_NONE;
        if (FAILED(factory->CreateHwndRenderTarget(&rp, &hp, &rt))) { rt = nullptr; return false; }
        D2D1_COLOR_F black = { 0, 0, 0, 1 };
        rt->CreateSolidColorBrush(&black, nullptr, &brush);
        for (int i = 0; i < 4; i++) rt->CreateLayer(nullptr, &layers[i]);
    }
    rt->SetDpi(dpi, dpi);
    rt->BeginDraw();
    tx = ty = 0;
    layerDepth = 0;
    ApplyTransform();
    return true;
}

bool Gfx::EndFrame() {
    HRESULT hr = rt->EndDraw();
    if (hr == (HRESULT)D2DERR_RECREATE_TARGET) { DiscardDevice(); return false; }
    return true;
}

void Gfx::Resize(UINT w, UINT h) {
    if (rt) {
        D2D1_SIZE_U s = { w, h };
        rt->Resize(&s);
    }
}

float Gfx::Snap(float v) const { return floorf(v * scale + 0.5f) / scale; }
float Gfx::Hair() const { return (scale >= 1.75f ? 2.0f : 1.0f) / scale; }

void Gfx::ApplyTransform() {
    D2D1_MATRIX_3X2_F m = { 1, 0, 0, 1, tx, ty };
    rt->SetTransform(&m);
}
void Gfx::Translate(float dx, float dy) { tx += dx; ty += dy; ApplyTransform(); }
void Gfx::ResetTransform() { tx = ty = 0; ApplyTransform(); }

// ---------------------------------------------------------------- primitives
void Gfx::Clear(Color c) { D2D1_COLOR_F d = DC(c); rt->Clear(&d); }

void Gfx::Fill(RectF r, Color c) {
    if (r.w <= 0 || r.h <= 0 || c.a <= 0) return;
    brush->SetColor(DC(c));
    D2D1_RECT_F d = DR(r);
    rt->FillRectangle(&d, brush);
}

void Gfx::FillRR(RectF r, float rad, Color c) {
    if (r.w <= 0 || r.h <= 0 || c.a <= 0) return;
    if (rad <= 0) { Fill(r, c); return; }
    brush->SetColor(DC(c));
    float m = r.w < r.h ? r.w : r.h;
    if (rad > m / 2) rad = m / 2;
    D2D1_ROUNDED_RECT rr = { DR(r), rad, rad };
    rt->FillRoundedRectangle(&rr, brush);
}

void Gfx::StrokeRR(RectF r, float rad, Color c, float width) {
    if (r.w <= 0 || r.h <= 0 || c.a <= 0) return;
    brush->SetColor(DC(c));
    RectF in = Inset(r, width / 2);
    float rr_ = rad - width / 2;
    if (rr_ < 0) rr_ = 0;
    float m = in.w < in.h ? in.w : in.h;
    if (rr_ > m / 2) rr_ = m / 2;
    if (rr_ <= 0) {
        D2D1_RECT_F d = DR(in);
        rt->DrawRectangle(&d, brush, width, nullptr);
    } else {
        D2D1_ROUNDED_RECT rr = { DR(in), rr_, rr_ };
        rt->DrawRoundedRectangle(&rr, brush, width, nullptr);
    }
}

void Gfx::Line(float x0, float y0, float x1, float y1, Color c, float width, ID2D1StrokeStyle* style) {
    if (c.a <= 0) return;
    brush->SetColor(DC(c));
    rt->DrawLine(DP(x0, y0), DP(x1, y1), brush, width, style);
}

void Gfx::FillCircle(float cx, float cy, float rad, Color c) {
    brush->SetColor(DC(c));
    D2D1_ELLIPSE e = { DP(cx, cy), rad, rad };
    rt->FillEllipse(&e, brush);
}

void Gfx::StrokeCircle(float cx, float cy, float rad, Color c, float width) {
    brush->SetColor(DC(c));
    D2D1_ELLIPSE e = { DP(cx, cy), rad, rad };
    rt->DrawEllipse(&e, brush, width, nullptr);
}

void Gfx::FillGeometry(ID2D1Geometry* geo, Color c) {
    brush->SetColor(DC(c));
    rt->FillGeometry(geo, brush, nullptr);
}

void Gfx::StrokeGeometry(ID2D1Geometry* geo, Color c, float width, ID2D1StrokeStyle* style) {
    brush->SetColor(DC(c));
    rt->DrawGeometry(geo, brush, width, style);
}

void Gfx::Shadow(RectF r, float rad, float blur, float dy, Color c) {
    // Approximates a CSS box-shadow with stacked rounded rectangles (works on plain Windows 7).
    const int N = 6;
    RectF base = R(r.x, r.y + dy, r.w, r.h);
    for (int i = N; i >= 1; i--) {
        float grow = blur * 0.5f * i / N;
        FillRR(Inset(base, -grow), rad + grow, Alpha(c, 1.0f / N));
    }
}

ID2D1PathGeometry* Gfx::NewPath() {
    ID2D1PathGeometry* g = nullptr;
    factory->CreatePathGeometry(&g);
    return g;
}

// ---------------------------------------------------------------- text
IDWriteTextLayout* Gfx::Layout(const wchar_t* s, TextStyle st, float w, float h, unsigned flags) {
    IDWriteTextLayout* l = nullptr;
    UINT32 n = (UINT32)lstrlenW(s);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (FAILED(dw->CreateTextLayout(s, n, fmt[st], w, h, &l))) return nullptr;
    l->SetTextAlignment((flags & TF_CENTER) ? DWRITE_TEXT_ALIGNMENT_CENTER : (flags & TF_RIGHT) ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
    l->SetParagraphAlignment((flags & TF_VCENTER) ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER : DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    if (flags & TF_WRAP) l->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    if ((flags & TF_TABULAR) && tnum) {
        DWRITE_TEXT_RANGE all = { 0, n };
        l->SetTypography(tnum, all);
    }
    if (flags & TF_ELLIPSIS) {
        DWRITE_TRIMMING t = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
        l->SetTrimming(&t, ellipsis[st]);
    }
    return l;
}

TextSize Gfx::Text(const wchar_t* s, RectF box, TextStyle st, Color c, unsigned flags) {
    TextSize ts = { 0, 0 };
    if (!s || !*s) return ts;
    IDWriteTextLayout* l = Layout(s, st, box.w, box.h, flags);
    if (!l) return ts;
    DWRITE_TEXT_METRICS m;
    if (SUCCEEDED(l->GetMetrics(&m))) { ts.w = m.widthIncludingTrailingWhitespace; ts.h = m.height; }
    if (!(flags & TF_MEASURE) && rt) {
        brush->SetColor(DC(c));
        rt->DrawTextLayout(DP(box.x, box.y), l, brush, D2D1_DRAW_TEXT_OPTIONS_NONE);
    }
    l->Release();
    return ts;
}

TextSize Gfx::Measure(const wchar_t* s, TextStyle st, float maxW, unsigned flags) {
    Color none = { 0, 0, 0, 0 };
    return Text(s, R(0, 0, maxW, 10000), st, none, flags | TF_MEASURE);
}

// ---------------------------------------------------------------- icons
void Gfx::Icon(int icon, float x, float y, float size, Color c) {
    if (icon < 0 || icon >= IC_COUNT) return;
    float s = size / 16.0f;
    D2D1_MATRIX_3X2_F m = { s, 0, 0, s, x + tx, y + ty };
    rt->SetTransform(&m);
    const IconDef& def = kIcons[icon];
    for (int j = 0; j < def.count && j < 4; j++) {
        const IconPart& p = def.parts[j];
        ID2D1PathGeometry* geo = iconGeo[icon][j];
        if (!geo) continue;
        Color pc = Alpha(c, p.opacity);
        brush->SetColor(DC(pc));
        if (p.fill) rt->FillGeometry(geo, brush, nullptr);
        if (p.stroke) {
            ID2D1StrokeStyle* style = round;
            if (p.dash > 0) style = (p.dash > 2.0f) ? iconDash[0] : iconDash[1];
            rt->DrawGeometry(geo, brush, p.strokeWidth, style);
        }
    }
    ApplyTransform();
}

void Gfx::Spinner(float x, float y, float size, float angleDeg, Color track, Color arc, float width) {
    float s = size / 16.0f;
    const float PI = 3.14159265f;
    float a = angleDeg * PI / 180.0f, ca = cosf(a), sa = sinf(a);
    // rotate about (8, 8), then scale, then translate
    D2D1_MATRIX_3X2_F m;
    m._11 = ca * s; m._12 = sa * s;
    m._21 = -sa * s; m._22 = ca * s;
    m._31 = (8 - 8 * ca + 8 * sa) * s + x + tx;
    m._32 = (8 - 8 * sa - 8 * ca) * s + y + ty;
    rt->SetTransform(&m);
    float w = width / s;
    brush->SetColor(DC(track));
    D2D1_ELLIPSE e = { DP(8, 8), 7, 7 };
    rt->DrawEllipse(&e, brush, w, nullptr);
    if (spinArc) {
        brush->SetColor(DC(arc));
        rt->DrawGeometry(spinArc, brush, w, nullptr);
    }
    ApplyTransform();
}

// ---------------------------------------------------------------- clip / layers
void Gfx::PushClip(RectF r) {
    D2D1_RECT_F d = DR(r);
    rt->PushAxisAlignedClip(&d, D2D1_ANTIALIAS_MODE_ALIASED);
}
void Gfx::PopClip() { rt->PopAxisAlignedClip(); }

void Gfx::PushOpacity(float opacity) {
    if (layerDepth >= 4 || !layers[layerDepth]) { layerDepth++; return; }
    D2D1_LAYER_PARAMETERS lp;
    lp.contentBounds.left = -FLT_MAX; lp.contentBounds.top = -FLT_MAX;
    lp.contentBounds.right = FLT_MAX; lp.contentBounds.bottom = FLT_MAX;
    lp.geometricMask = nullptr;
    lp.maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
    D2D1_MATRIX_3X2_F id = { 1, 0, 0, 1, 0, 0 };
    lp.maskTransform = id;
    lp.opacity = opacity;
    lp.opacityBrush = nullptr;
    lp.layerOptions = D2D1_LAYER_OPTIONS_NONE;
    rt->PushLayer(&lp, layers[layerDepth]);
    layerDepth++;
}

void Gfx::PopOpacity() {
    if (layerDepth <= 0) return;
    layerDepth--;
    if (layerDepth < 4 && layers[layerDepth]) rt->PopLayer();
}
