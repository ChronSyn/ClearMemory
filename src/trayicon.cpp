// Tray glyph: a memory chip whose fill rises with memory in use (design/tray/*.svg).
// Rendered with a tiny supersampling rasterizer so no graphics stack is needed while the window is closed.
#include "trayicon.h"
#include <math.h>
#include <stdlib.h>

namespace {

struct Px { float r, g, b, a; };   // premultiplied

struct Canvas {
    int n;
    Px* px;
};

struct Rgba { float r, g, b; };

Rgba Hex(uint32_t rgb) {
    Rgba c = { ((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f, (rgb & 255) / 255.0f };
    return c;
}

// Shape tests on continuous coordinates.
struct Shape {
    enum Kind { RECT, RRECT, RING, TRI } kind;
    float x0, y0, x1, y1, r;         // RECT / RRECT / outer of RING
    float ix0, iy0, ix1, iy1, ir;    // inner of RING
    float tx[3], ty[3];              // TRI
};

bool InRRect(float px, float py, float x0, float y0, float x1, float y1, float r) {
    if (px < x0 || px > x1 || py < y0 || py > y1) return false;
    if (r <= 0) return true;
    float cx = px < x0 + r ? x0 + r : (px > x1 - r ? x1 - r : px);
    float cy = py < y0 + r ? y0 + r : (py > y1 - r ? y1 - r : py);
    float dx = px - cx, dy = py - cy;
    return dx * dx + dy * dy <= r * r;
}

bool InTri(const Shape& s, float px, float py) {
    float d1 = (px - s.tx[1]) * (s.ty[0] - s.ty[1]) - (s.tx[0] - s.tx[1]) * (py - s.ty[1]);
    float d2 = (px - s.tx[2]) * (s.ty[1] - s.ty[2]) - (s.tx[1] - s.tx[2]) * (py - s.ty[2]);
    float d3 = (px - s.tx[0]) * (s.ty[2] - s.ty[0]) - (s.tx[2] - s.tx[0]) * (py - s.ty[0]);
    bool neg = (d1 < 0) || (d2 < 0) || (d3 < 0);
    bool pos = (d1 > 0) || (d2 > 0) || (d3 > 0);
    return !(neg && pos);
}

bool Inside(const Shape& s, float px, float py) {
    switch (s.kind) {
    case Shape::RECT: return px >= s.x0 && px < s.x1 && py >= s.y0 && py < s.y1;
    case Shape::RRECT: return InRRect(px, py, s.x0, s.y0, s.x1, s.y1, s.r);
    case Shape::RING:
        return InRRect(px, py, s.x0, s.y0, s.x1, s.y1, s.r) && !InRRect(px, py, s.ix0, s.iy0, s.ix1, s.iy1, s.ir);
    case Shape::TRI: return InTri(s, px, py);
    }
    return false;
}

// clip: when > 0, samples with x >= clip && y >= clip are dropped (badge knockout).
void Draw(Canvas& c, const Shape& s, Rgba col, float alpha, float clip) {
    const int SS = 4;
    for (int y = 0; y < c.n; y++) {
        for (int x = 0; x < c.n; x++) {
            int hit = 0;
            for (int j = 0; j < SS; j++) {
                float py = y + (j + 0.5f) / SS;
                for (int i = 0; i < SS; i++) {
                    float px = x + (i + 0.5f) / SS;
                    if (clip > 0 && px >= clip && py >= clip) continue;
                    if (Inside(s, px, py)) hit++;
                }
            }
            if (!hit) continue;
            float a = alpha * hit / (float)(SS * SS);
            Px& d = c.px[y * c.n + x];
            d.r = col.r * a + d.r * (1 - a);
            d.g = col.g * a + d.g * (1 - a);
            d.b = col.b * a + d.b * (1 - a);
            d.a = a + d.a * (1 - a);
        }
    }
}

Shape Rect(float x, float y, float w, float h) {
    Shape s = {};
    s.kind = Shape::RECT; s.x0 = x; s.y0 = y; s.x1 = x + w; s.y1 = y + h;
    return s;
}

// A stroked rounded rectangle, like SVG rect + stroke centred on the edge.
Shape Ring(float x, float y, float w, float h, float rx, float sw) {
    Shape s = {};
    float hs = sw / 2;
    s.kind = Shape::RING;
    s.x0 = x - hs; s.y0 = y - hs; s.x1 = x + w + hs; s.y1 = y + h + hs; s.r = rx > 0 ? rx + hs : 0;
    s.ix0 = x + hs; s.iy0 = y + hs; s.ix1 = x + w - hs; s.iy1 = y + h - hs; s.ir = rx > hs ? rx - hs : 0;
    return s;
}

} // namespace

HICON MakeTrayIcon(int size, TrayState state, bool lightTaskbar, double level) {
    if (size < 16) size = 16;
    Canvas c;
    c.n = size;
    c.px = (Px*)calloc((size_t)size * size, sizeof(Px));
    if (!c.px) return nullptr;

    const float k = size / 16.0f, sw = k;
    Rgba fg = Hex(lightTaskbar ? 0x1B1B1B : 0xFFFFFF);
    Rgba accent = Hex(lightTaskbar ? 0x0B7A6F : 0x3CC4B0);
    Rgba warn = Hex(lightTaskbar ? 0xC27C00 : 0xF2B33D);
    Rgba ink = Hex(0x1B1B1B);

    if (level < 0) level = 0;
    if (level > 1) level = 1;
    float inner = 6 * k;
    float lp = floorf(inner * (float)level / k + 0.5f) * k;
    if (lp < k) lp = k;

    bool badge = state == TRAY_PAUSED || state == TRAY_WARNING;
    float clip = badge ? 8.5f * k : 0;

    Draw(c, Ring(3.5f * k, 3.5f * k, 9 * k, 9 * k, 1.5f * k, sw), fg, 1, clip);
    const float pinY[2] = { 6.5f * k, 9.5f * k };
    for (int i = 0; i < 2; i++) {
        Draw(c, Rect(1 * k, pinY[i] - sw / 2, 2 * k, sw), fg, 1, clip);
        Draw(c, Rect(13 * k, pinY[i] - sw / 2, 2 * k, sw), fg, 1, clip);
    }
    if (state == TRAY_PAUSED) {
        float h = lp - k;
        if (h > 0) Draw(c, Ring(5.5f * k, 11 * k - lp + 0.5f * k, 5 * k, h, 0, sw), fg, 0.7f, clip);
        else Draw(c, Rect(5 * k, 11 * k - k, 6 * k, k), fg, 0.7f, clip);
    } else {
        Draw(c, Rect(5 * k, 11 * k - lp, 6 * k, lp), state == TRAY_CLEARING ? accent : fg, 1, clip);
    }
    if (state == TRAY_PAUSED) {
        Draw(c, Rect(10 * k, 10 * k, 2 * k, 6 * k), fg, 1, 0);
        Draw(c, Rect(13.5f * k, 10 * k, 2 * k, 6 * k), fg, 1, 0);
    }
    if (state == TRAY_WARNING) {
        Shape t = {};
        t.kind = Shape::TRI;
        float e = 0.25f * k; // half of the 0.5 stroke
        t.tx[0] = 12.5f * k; t.ty[0] = 9 * k - e;
        t.tx[1] = 16 * k + e; t.ty[1] = 15.5f * k + e;
        t.tx[2] = 9 * k - e;  t.ty[2] = 15.5f * k + e;
        Draw(c, t, warn, 1, 0);
        Draw(c, Rect(12 * k, 11 * k, k, 2.5f * k), ink, 1, 0);
        Draw(c, Rect(12 * k, 14 * k, k, k), ink, 1, 0);
    }

    // Build a 32-bit icon (straight alpha).
    BITMAPV5HEADER bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = size;
    bi.bV5Height = -size;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;
    void* bits = nullptr;
    HDC dc = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(dc, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    if (!color) { free(c.px); return nullptr; }
    uint32_t* out = (uint32_t*)bits;
    for (int i = 0; i < size * size; i++) {
        const Px& p = c.px[i];
        uint32_t a = (uint32_t)(p.a * 255.0f + 0.5f);
        uint32_t r = 0, gg = 0, b = 0;
        if (p.a > 0) {
            r = (uint32_t)(p.r / p.a * 255.0f + 0.5f);
            gg = (uint32_t)(p.g / p.a * 255.0f + 0.5f);
            b = (uint32_t)(p.b / p.a * 255.0f + 0.5f);
            if (r > 255) r = 255;
            if (gg > 255) gg = 255;
            if (b > 255) b = 255;
        }
        out[i] = (a << 24) | (r << 16) | (gg << 8) | b;
    }
    free(c.px);
    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii;
    ZeroMemory(&ii, sizeof(ii));
    ii.fIcon = TRUE;
    ii.hbmColor = color;
    ii.hbmMask = mask;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    return icon;
}
