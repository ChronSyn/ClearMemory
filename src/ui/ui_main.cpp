// Main view: memory summary, graph, clearing status and the automation footer.
#include "ui_internal.h"
#include <math.h>
#include <string.h>

namespace {

// Graph ranges: span in seconds and axis labels (oldest, middle).
const int RANGE_SPAN[GRAPH_RANGES] = { 60, 300, 900, 3600, 21600, 43200, 86400 };
const wchar_t* const RANGE_AXIS[GRAPH_RANGES][2] = {
    { L"\x2212" L"60 s", L"\x2212" L"30 s" },
    { L"\x2212" L"5 min", L"\x2212" L"2.5 min" },
    { L"\x2212" L"15 min", L"\x2212" L"7.5 min" },
    { L"\x2212" L"60 min", L"\x2212" L"30 min" },
    { L"\x2212" L"6 h", L"\x2212" L"3 h" },
    { L"\x2212" L"12 h", L"\x2212" L"6 h" },
    { L"\x2212" L"24 h", L"\x2212" L"12 h" },
};

// A graph point; t is how many seconds ago it was measured. gap: no data between this and the previous point.
struct GPoint { float v[CH_COUNT]; float t; bool gap; };
enum { MAX_POINTS = FINE_LEN + 160 };

// Lines on the graph (Channel order). The last two only appear with the page file view on.
const wchar_t* const LINE_NAMES[CH_LINES] = { L"In use", L"Standby", L"Modified", L"Committed", L"Page file" };
const wchar_t* const LINE_TIPS[CH_LINES] = {
    L"RAM in use by apps and Windows. Click to show or hide.",
    L"Cached data, free to reuse. Click to show or hide.",
    L"Waiting to be written to disk. Click to show or hide.",
    L"Memory promised to apps, from RAM and page file together",
    L"In use in the page file on disk. Click to show or hide.",
};
// Order used in the readout and under the chart.
const int LINE_ORDER_PF[CH_LINES] = { CH_COMMIT, CH_PAGEFILE, CH_INUSE, CH_STANDBY, CH_MODIFIED };
const int LINE_ORDER[3] = { CH_INUSE, CH_STANDBY, CH_MODIFIED };

Color PageFileColor() { return C(g.lightTheme ? 0x9A2FB0FF : 0xD48CEBFF); }

Color LineColor(int ch) {
    const ThemeColors& t = u.tc;
    switch (ch) {
    case CH_INUSE: return C(t.series_inuse);
    case CH_STANDBY: return C(t.series_standby);
    case CH_MODIFIED: return C(t.series_modified);
    case CH_COMMIT: return C(t.text);
    default: return PageFileColor();
    }
}

// Whether the graph shows the page file area: switched on, and the PC has a page file.
bool ShowPageFile() { return g.set.pageFile && g.mem.pfSizeGB > 0; }

// "69.0 of 192 GB"
void FormatOf(double v, double total, wchar_t* out, int cap) {
    if (total < 1) { FormatGB(v, out, cap); return; }
    if (v < 1) Fmt(out, cap, L"%d MB of %.*f GB", (int)(v * 1024 + 0.5), total < 10 ? 1 : 0, total);
    else Fmt(out, cap, L"%.1f of %.*f GB", v, total < 10 ? 1 : 0, total);
}

void LineValue(const float* v, int ch, wchar_t* out, int cap) {
    if (ch == CH_COMMIT) FormatOf(v[ch], v[CH_COMMIT_MAX], out, cap);
    else if (ch == CH_PAGEFILE) FormatOf(v[ch], v[CH_PF_MAX], out, cap);
    else FormatGB(v[ch], out, cap);
}

// ---------------------------------------------------------------- banner
float Banner(float x, float y, float w) {
    const ThemeColors& t = u.tc;
    const wchar_t* label = L"Restart as admin";
    float bw = ButtonWidth(label, -1, true, false);
    float textW = w - 12 - 20 - 12 - 12 - bw - 12;
    TextSize body = u.gfx.Measure(L"Clearing is off until Clear Memory restarts elevated.", TS_CAPTION, textW, TF_WRAP);
    float inner = 20 + body.h;
    if (inner < 28) inner = 28;
    float h = inner + 20;
    RectF r = R(x, y, w, h);
    DFillRR(r, 8, C(t.warning_soft));
    DStroke(r, 8, C(t.warning_border), u.gfx.Hair());
    DIcon(IC_SHIELD, x + 12, y + (h - 20) / 2, 20, C(t.warning_icon));
    float tx = x + 12 + 20 + 12;
    DText(L"Administrator rights needed", R(tx, y + 10, textW, 20), TS_BODY_STRONG, C(t.text), TF_ELLIPSIS);
    DText(L"Clearing is off until Clear Memory restarts elevated.", R(tx, y + 30, textW, body.h + 2), TS_CAPTION, C(t.text_2), TF_WRAP);
    Button(R(x + w - 12 - bw, u.gfx.Snap(y + (h - 28) / 2), bw, 28), MakeId(K_ELEVATE), label, -1, BTN_SECONDARY, true, false, nullptr);
    return y + h;
}

// ---------------------------------------------------------------- usage bar and stats
void UsageBar(RectF r) {
    const ThemeColors& t = u.tc;
    double total = g.mem.totalGB > 0 ? g.mem.totalGB : 1;
    double parts[4] = { g.mem.inUseGB, g.mem.modifiedGB, g.mem.standbyGB, 0 };
    Color cols[4] = { C(t.series_inuse), C(t.series_modified), C(t.series_standby), C(t.track) };
    float avail = r.w - 3 * 2;
    float wds[4];
    float used = 0;
    for (int i = 0; i < 3; i++) {
        float w = (float)(parts[i] / total) * avail;
        if (w < 2) w = 2;
        wds[i] = u.gfx.Snap(w);
        used += wds[i];
    }
    wds[3] = avail - used;
    if (wds[3] < 2) wds[3] = 2;
    float x = r.x;
    for (int i = 0; i < 4; i++) {
        RectF s = R(x, r.y, wds[i], r.h);
        if (i == 0) { DFillRR(s, 4, cols[i]); if (s.w > 4) DFill(R(s.x + s.w / 2, s.y, s.w / 2, s.h), cols[i]); }
        else if (i == 3) { DFillRR(s, 4, cols[i]); if (s.w > 4) DFill(R(s.x, s.y, s.w / 2, s.h), cols[i]); }
        else DFill(s, cols[i]);
        x += wds[i] + 2;
    }
}

void Stats(float x, float y, float w) {
    const ThemeColors& t = u.tc;
    float cw = (w - 3 * 8) / 4;
    const wchar_t* labels[4] = { L"In use", L"Modified", L"Standby", L"Available" };
    double vals[4] = { g.mem.inUseGB, g.mem.modifiedGB, g.mem.standbyGB, g.mem.availGB };
    Color keys[4] = { C(t.series_inuse), C(t.series_modified), C(t.series_standby), C(t.track) };
    for (int i = 0; i < 4; i++) {
        float cx = x + i * (cw + 8);
        RectF key = R(cx, y + 4, 8, 8);
        DFillRR(key, 2, keys[i]);
        if (i == 3) DStroke(key, 2, C(t.border_strong), 1);
        DText(labels[i], R(cx + 14, y, cw - 14, 16), TS_CAPTION, C(t.text_2), TF_ELLIPSIS);
        wchar_t v[32];
        FormatGB(vals[i], v, 32);
        DText(v, R(cx, y + 18, cw, 20), TS_BODY_STRONG, C(t.text), TF_TABULAR | TF_ELLIPSIS);
    }
}

// ---------------------------------------------------------------- graph
void AddPoint(GPoint* pts, int* n, const float* v, float t) {
    if (*n >= MAX_POINTS) return;
    // Keep points in time order (oldest first) and skip anything not newer than the last one.
    if (*n > 0 && t >= pts[*n - 1].t) return;
    GPoint& p = pts[(*n)++];
    memcpy(p.v, v, sizeof(p.v));
    p.t = t;
    p.gap = false;
}

// Groups samples into buckets of bucketMs by their timestamps. Fed newest first.
struct Bucketer {
    GPoint* out;      // newest first
    int n, cap;
    ULONGLONG bucketMs, key;
    double sum[CH_COUNT];
    int c;
    float t;          // age of the newest sample in the bucket
    void Flush() {
        if (c && n < cap) {
            GPoint& p = out[n++];
            for (int i = 0; i < CH_COUNT; i++) p.v[i] = (float)(sum[i] / c);
            p.t = t;
            p.gap = false;
        }
        c = 0;
        for (int i = 0; i < CH_COUNT; i++) sum[i] = 0;
    }
    void Add(ULONGLONG tick, const float* v, float age) {
        ULONGLONG k = tick / bucketMs;
        if (c && k != key) Flush();
        if (!c) { key = k; t = age; }
        for (int i = 0; i < CH_COUNT; i++) sum[i] += v[i];
        c++;
    }
};

// Collects the points to draw for a range, oldest first, placed by the time each sample was taken.
int BuildPoints(GPoint* pts, int range, ULONGLONG now) {
    const History& h = g.hist;
    int n = 0;
    float span = (float)RANGE_SPAN[range];
    static GPoint rev[MAX_POINTS];   // newest first, before reversing
    int rn = 0;

    // The 100 ms samples (smooth graph) cover the recent part; find where they start.
    float fineOldest = 1e9f;
    int fineStart = (u.fineHead - u.fineCount + FINE_LEN) % FINE_LEN;
    if (u.fineCount >= 2) fineOldest = (float)(now - u.fine[fineStart].tick) / 1000.0f;
    bool useFine = range == 0 && u.fineCount >= 2;

    long long T = (long long)h.count - 1;
    long long oldest = h.count > HISTORY_LEN ? (long long)(h.count - HISTORY_LEN) : 0;
    Bucketer bk;
    ZeroMemory(&bk, sizeof(bk));
    bk.out = rev;
    bk.cap = MAX_POINTS;
    float bucketSec;

    if (RANGE_SPAN[range] <= 3600) {
        // 1-second samples in buckets of span/60 seconds.
        int step = RANGE_SPAN[range] / 60;
        bucketSec = (float)step;
        bk.bucketMs = (ULONGLONG)step * 1000;
        for (long long k = T; k >= oldest; k--) {
            int i = (int)(k % HISTORY_LEN);
            if (h.tk[i] > now) continue;
            float age = (float)(now - h.tk[i]) / 1000.0f;
            if (age > span + step) break;
            if (useFine && age < fineOldest + 0.05f) continue;   // the 100 ms samples cover this part
            bk.Add(h.tk[i], h.v[i], age);
        }
        bk.Flush();
    } else {
        // The seconds of the minute in progress, then 1-minute averages in buckets of span/60.
        int stepMin = RANGE_SPAN[range] / 3600;
        bucketSec = (float)stepMin * 60;
        bk.bucketMs = 1000;
        for (long long k = T; k >= oldest && k > T - h.accN; k--) {
            int i = (int)(k % HISTORY_LEN);
            if (h.tk[i] > now) continue;
            bk.Add(h.tk[i], h.v[i], (float)(now - h.tk[i]) / 1000.0f);
        }
        bk.Flush();
        bk.bucketMs = (ULONGLONG)stepMin * 60000;
        long long M = (long long)h.minuteCount - 1;
        long long mOldest = h.minuteCount > MINUTE_LEN ? (long long)(h.minuteCount - MINUTE_LEN) : 0;
        for (long long k = M; k >= mOldest; k--) {
            int i = (int)(k % MINUTE_LEN);
            if (h.mtk[i] > now) continue;
            float age = (float)(now - h.mtk[i]) / 1000.0f;
            if (age > span + bucketSec) break;
            bk.Add(h.mtk[i], h.mv[i], age);
        }
        bk.Flush();
    }
    rn = bk.n;
    for (int i = rn - 1; i >= 0; i--) AddPoint(pts, &n, rev[i].v, rev[i].t);

    // Recent 100 ms samples: all of them on the 1-minute range, otherwise just the newest as a live end point.
    if (u.fineCount >= 1) {
        int first = useFine ? 0 : u.fineCount - 1;
        for (int i = first; i < u.fineCount; i++) {
            const FineSample& f = u.fine[(fineStart + i) % FINE_LEN];
            AddPoint(pts, &n, f.v, (float)(now - f.tick) / 1000.0f);
        }
    }

    // Mark gaps: more than a few buckets (and at least 5 s) between neighbouring points.
    float gapSec = bucketSec * 3;
    if (range > 3) gapSec = bucketSec * 2.5f;
    if (gapSec < 5) gapSec = 5;
    for (int i = 1; i < n; i++) pts[i].gap = pts[i - 1].t - pts[i].t > gapSec;
    return n;
}

// One unbroken piece of a series (no gaps inside); each piece is its own geometry.
ID2D1PathGeometry* SeriesPath(const GPoint* pts, int n, int ch, float pw, float span, float padT, float ph, float ymax, bool area) {
    if (n < 1) return nullptr;
    ID2D1PathGeometry* geo = u.gfx.NewPath();
    if (!geo) return nullptr;
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink))) { geo->Release(); return nullptr; }
    float base = padT + ph, lastX = 0;
    float py = 0, ny = 0;
    for (int i = 0; i < n; i++) {
        float v = pts[i].v[ch];
        float x = pw * (1 - pts[i].t / span);
        float y = padT + ph * (1 - v / ymax);
        if (y < padT) y = padT;
        // Skip points in the middle of a flat run: they add nothing to the shape.
        if (i > 0 && i < n - 1) {
            float nv = pts[i + 1].v[ch];
            ny = padT + ph * (1 - nv / ymax);
            if (ny < padT) ny = padT;
            if (fabsf(y - py) < 0.05f && fabsf(ny - y) < 0.05f) { lastX = x; continue; }
        }
        py = y;
        D2D1_POINT_2F p = { x, y };
        if (i == 0) {
            if (area) {
                D2D1_POINT_2F b0 = { x, base };
                sink->BeginFigure(b0, D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(p);
            } else {
                sink->BeginFigure(p, D2D1_FIGURE_BEGIN_HOLLOW);
            }
        } else {
            sink->AddLine(p);
        }
        lastX = x;
    }
    if (area) {
        D2D1_POINT_2F b1 = { lastX, base };
        sink->AddLine(b1);
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    } else {
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
    }
    sink->Close();
    sink->Release();
    return geo;
}

void FormatAgoShort(float t, wchar_t* out, int cap) {
    int s = (int)(t + 0.5f);
    if (s < 1) lstrcpynW(out, L"now", cap);
    else if (s < 60) Fmt(out, cap, L"%d s ago", s);
    else if (s < 3600) Fmt(out, cap, L"%d min ago", (s + 30) / 60);
    else Fmt(out, cap, L"%d h %d min ago", s / 3600, (s % 3600) / 60);
}

// How each line is drawn: its pattern tells it apart as well as its colour.
void LineStyle(int ch, float* width, ID2D1StrokeStyle** style) {
    *width = ch == CH_INUSE || ch == CH_STANDBY ? 1.5f : 2.0f;
    *style = ch == CH_STANDBY ? u.gfx.dashStandby : ch == CH_MODIFIED ? u.gfx.dotModified
           : ch == CH_PAGEFILE ? u.gfx.dashPage : u.gfx.round;
}

void Swatch(float x, float y, int ch, float alpha = 1) {
    float w;
    ID2D1StrokeStyle* st;
    LineStyle(ch, &w, &st);
    float yy = y + 4;
    if (ch == CH_INUSE) {
        yy = y + 2.5f;
        u.gfx.Fill(R(x, yy, 20, 5.5f), Alpha(C(u.tc.series_inuse_fill), alpha));
    }
    u.gfx.Line(x + (ch == CH_MODIFIED ? 1 : 0), yy, x + 20, yy, Alpha(LineColor(ch), alpha), w, ch == CH_INUSE ? nullptr : st);
}

// The graph's vertical scale. With the page file view it covers all RAM plus the maximum page file
// size; ram marks where RAM ends.
struct Axis {
    float top;     // GB at the top of the plot
    float step;    // GB between labels
    float ram;     // GB of RAM when the page file area is shown, else 0
};

Axis MakeAxis(const GPoint* pts, int n, float span, float ph) {
    Axis a;
    float ram = g.mem.totalGB > 0 ? (float)g.mem.totalGB : 16.0f;
    float ramTop = ceilf(ram / 4.0f) * 4.0f;
    if (ramTop < 4) ramTop = 4;
    a.top = ramTop;
    a.step = ramTop / 4;
    a.ram = 0;
    if (!ShowPageFile()) return a;
    float peak = 0;
    for (int i = 0; i < n; i++) {
        if (pts[i].t > span) continue;
        if (g.set.lines[CH_COMMIT] && pts[i].v[CH_COMMIT] > peak) peak = pts[i].v[CH_COMMIT];
        if (g.set.lines[CH_PAGEFILE] && pts[i].v[CH_PAGEFILE] > peak) peak = pts[i].v[CH_PAGEFILE];
    }
    // The top is RAM plus the maximum page file size set in Windows, so it only moves when that does.
    a.ram = ram;
    a.top = (float)g.mem.commitMaxGB;
    if (a.top < peak) a.top = peak;   // the maximum was lowered while older, higher values are still showing
    while (a.step / a.top * ph < 20) a.step *= 2;
    return a;
}

void AxisLabel(float v, float yy, float x, float w, bool gb, TextStyle st, Color c) {
    wchar_t lab[16];
    Fmt(lab, 16, gb ? L"%.0f GB" : L"%.0f", v);
    u.gfx.Text(lab, R(x, yy - 8, w, 16), st, c, TF_VCENTER);
}

void DrawAxis(const Axis& a, float pw, float ph, float padT, float padR) {
    const ThemeColors& t = u.tc;
    float hair = u.gfx.Hair();
    if (a.ram <= 0) {
        for (int i = 0; i <= 4; i++) {
            float v = a.top * i / 4, yy = u.gfx.Snap(padT + ph * (1 - v / a.top));
            u.gfx.Fill(R(0, yy, pw, hair), i == 0 ? C(t.border) : C(t.gridline));
            AxisLabel(v, yy, pw + 6, padR - 6, i == 4, TS_MICRO, C(t.text_3));
        }
        return;
    }
    Color pf = PageFileColor();
    float yRam = u.gfx.Snap(padT + ph * (1 - a.ram / a.top));
    u.gfx.Fill(R(0, padT, pw, yRam - padT), Alpha(pf, g.lightTheme ? 0.08f : 0.10f));
    // Labels need 14 px each; RAM's limit and the top always win.
    for (float v = 0; v < a.top; v += a.step) {
        float yy = u.gfx.Snap(padT + ph * (1 - v / a.top));
        bool above = v > a.ram;
        if (fabsf(yy - yRam) < 14 || (above && yy - padT < 14)) continue;
        u.gfx.Fill(R(0, yy, pw, hair), v <= 0 ? C(t.border) : above ? Alpha(pf, 0.35f) : C(t.gridline));
        AxisLabel(v, yy, pw + 6, padR - 6, false, TS_MICRO, above ? pf : C(t.text_3));
    }
    u.gfx.Fill(R(0, u.gfx.Snap(padT), pw, hair), Alpha(pf, 0.35f));
    if (yRam - padT >= 13) AxisLabel(a.top, u.gfx.Snap(padT), pw + 6, padR - 6, true, TS_MICRO, pf);
    // Where RAM ends and the page file area starts.
    for (float x = 0; x < pw; x += 10) u.gfx.Fill(R(x, yRam - 0.5f, x + 6 > pw ? pw - x : 6, 1.5f), C(t.warning_icon));
    AxisLabel(a.ram, yRam, pw + 6, padR - 6, false, TS_MICRO, C(t.warning));
    if (yRam - padT >= 18) u.gfx.Text(L"Page file", R(4, padT + 1, 80, 16), TS_MICRO, pf, TF_VCENTER);
    u.gfx.Text(L"RAM", R(4, yRam + 2, 80, 16), TS_MICRO, C(t.warning), TF_VCENTER);
}

void Chart(RectF r) {
    const ThemeColors& t = u.tc;
    int range = g.set.range;
    float span = (float)RANGE_SPAN[range];
    bool pf = ShowPageFile();
    const float padR = pf ? 42.0f : 34.0f, padT = 10, padB = 20;
    float pw = r.w - padR, ph = r.h - padT - padB;
    if (pw < 40 || ph < 20) return;

    ULONGLONG now = GetTickCount64();
    static GPoint pts[MAX_POINTS];
    int n = u.measuring ? 0 : BuildPoints(pts, range, now);

    // Focus and hover region is the plot.
    AddHit(R(r.x, r.y, r.w, r.h), MakeId(K_GRAPH), 4, false, nullptr, g.hist.count >= 2);
    if (u.measuring) return;
    u.graphPlotW = pw;

    Axis axis = MakeAxis(pts, n, span, ph);
    float ymax = axis.top;
    const int* order = pf ? LINE_ORDER_PF : LINE_ORDER;
    int lines = pf ? (int)CH_LINES : 3;

    u.gfx.Translate(r.x, r.y);
    DrawAxis(axis, pw, ph, padT, padR);
    u.gfx.Text(RANGE_AXIS[range][0], R(0, r.h - 16, 80, 16), TS_MICRO, C(t.text_3), TF_VCENTER);
    u.gfx.Text(RANGE_AXIS[range][1], R(pw / 2 - 40, r.h - 16, 80, 16), TS_MICRO, C(t.text_3), TF_VCENTER | TF_CENTER);
    u.gfx.Text(L"Now", R(pw - 80, r.h - 16, 80, 16), TS_MICRO, C(t.text_3), TF_VCENTER | TF_RIGHT);

    if (n < 2) {
        float cx = pw / 2, cy = padT + ph / 2;
        u.gfx.Icon(IC_CHART, cx - 10, cy - 34, 20, C(t.text_3));
        u.gfx.Text(L"Collecting data", R(0, cy - 10, pw, 20), TS_BODY_STRONG, C(t.text_2), TF_CENTER | TF_VCENTER);
        u.gfx.Text(L"The graph fills in as memory is sampled.", R(8, cy + 10, pw - 16, 32), TS_CAPTION, C(t.text_3), TF_CENTER | TF_WRAP);
        u.gfx.Translate(-r.x, -r.y);
        return;
    }

    u.gfx.PushClip(R(0, 0, pw + 1, padT + ph + 1));
    // Gaps (PC asleep or app not running): a faint band with no line.
    for (int i = 1; i < n; i++) {
        if (!pts[i].gap) continue;
        float x0 = pw * (1 - pts[i - 1].t / span), x1 = pw * (1 - pts[i].t / span);
        if (x0 < 0) x0 = 0;
        if (x1 <= x0) continue;
        u.gfx.Fill(R(x0, padT, x1 - x0, ph), Alpha(C(t.track), 0.35f));
        if (x1 - x0 >= 56) u.gfx.Text(L"No data", R(x0, padT, x1 - x0, ph), TS_MICRO, C(t.text_3), TF_CENTER | TF_VCENTER);
    }
    // Draw each unbroken piece (between gaps) as its own shape.
    for (int start = 0; start < n;) {
        int end = start + 1;
        while (end < n && !pts[end].gap) end++;
        const GPoint* seg = pts + start;
        int len = end - start;
        if (g.set.lines[CH_INUSE]) {
            ID2D1PathGeometry* area = SeriesPath(seg, len, CH_INUSE, pw, span, padT, ph, ymax, true);
            if (area) { u.gfx.FillGeometry(area, C(t.series_inuse_fill)); area->Release(); }
        }
        // Last in the order is drawn first, so the main lines end up on top.
        for (int k = lines - 1; k >= 0; k--) {
            int ch = order[k];
            if (!g.set.lines[ch]) continue;
            ID2D1PathGeometry* line = SeriesPath(seg, len, ch, pw, span, padT, ph, ymax, false);
            if (!line) continue;
            float lw;
            ID2D1StrokeStyle* st;
            LineStyle(ch, &lw, &st);
            u.gfx.StrokeGeometry(line, LineColor(ch), lw, st);
            line->Release();
        }
        start = end;
    }

    // Hovered point: the one nearest the pointer (or the keyboard position).
    int hp = -1;
    if (u.graphHoverF >= 0) {
        float want = span * (1 - u.graphHoverF);
        float best = 1e9f;
        for (int i = 0; i < n; i++) {
            if (pts[i].t > span) continue;
            float d = fabsf(pts[i].t - want);
            if (d < best) { best = d; hp = i; }
        }
        // Pointing into a gap or before the first sample: no readout.
        if (hp >= 0 && best > span / 30.0f) hp = -1;
    }
    float hx = hp >= 0 ? pw * (1 - pts[hp].t / span) : -1;

    // Clear markers
    int hoverMark = -1;
    for (int i = 0; i < g.hist.markCount; i++) {
        const ClearMark& mk = g.hist.marks[i];
        float mt = (float)(now - mk.tick) / 1000.0f;
        if (mt > span || mk.tick > now) continue;
        float cx = u.gfx.Snap(pw * (1 - mt / span)) + 0.5f;
        u.gfx.Line(cx, padT, cx, padT + ph, C(t.text_3), 1, u.gfx.dash2);
        ID2D1PathGeometry* tri = u.gfx.NewPath();
        if (tri) {
            ID2D1GeometrySink* sk = nullptr;
            if (SUCCEEDED(tri->Open(&sk))) {
                D2D1_POINT_2F a = { cx - 4, padT - 9 }, b = { cx + 4, padT - 9 }, c = { cx, padT - 3 };
                sk->BeginFigure(a, D2D1_FIGURE_BEGIN_FILLED);
                sk->AddLine(b);
                sk->AddLine(c);
                sk->EndFigure(D2D1_FIGURE_END_CLOSED);
                sk->Close();
                sk->Release();
            }
            u.gfx.FillGeometry(tri, C(t.text_2));
            tri->Release();
        }
        if (hp >= 0 && fabsf(cx - hx) <= pw / 60.0f) hoverMark = i;
    }
    u.gfx.PopClip();

    // Crosshair and readout
    if (hp >= 0) {
        const GPoint& p = pts[hp];
        hx = u.gfx.Snap(hx) + 0.5f;
        u.gfx.Line(hx, padT, hx, padT + ph, C(t.text_2), 1);
        int shown[CH_LINES], shownN = 0;
        for (int k = 0; k < lines; k++) if (g.set.lines[order[k]]) shown[shownN++] = order[k];
        for (int k = shownN - 1; k >= 0; k--) {
            float yy = padT + ph * (1 - p.v[shown[k]] / ymax);
            if (yy < padT) yy = padT;
            u.gfx.FillCircle(hx, yy, 3, C(t.surface));
            u.gfx.StrokeCircle(hx, yy, 3, LineColor(shown[k]), 1.5f);
        }
        wchar_t clock[16], ago[40], when[64];
        {
            FILETIME ft;
            GetSystemTimeAsFileTime(&ft);
            ULARGE_INTEGER q;
            q.LowPart = ft.dwLowDateTime;
            q.HighPart = ft.dwHighDateTime;
            q.QuadPart -= (ULONGLONG)(p.t * 10000000.0);
            ft.dwLowDateTime = q.LowPart;
            ft.dwHighDateTime = q.HighPart;
            FILETIME lft;
            SYSTEMTIME st;
            FileTimeToLocalFileTime(&ft, &lft);
            FileTimeToSystemTime(&lft, &st);
            Fmt(clock, 16, L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
        }
        FormatAgoShort(p.t, ago, 40);
        Fmt(when, 64, L"%s \x00B7 %s", clock, ago);

        // Wide enough for every row, always with a clear gap between the name and the value.
        const float nameX = 28, valueGap = 24;
        float inner = u.gfx.Measure(when, TS_CAPTION, 10000, TF_TABULAR).w;
        wchar_t vals[CH_LINES][40];
        for (int k = 0; k < shownN; k++) {
            LineValue(p.v, shown[k], vals[k], 40);
            float rw = nameX + u.gfx.Measure(LINE_NAMES[shown[k]], TS_CAPTION).w + valueGap
                     + u.gfx.Measure(vals[k], TS_CAPTION_STRONG, 10000, TF_TABULAR).w;
            if (rw > inner) inner = rw;
        }
        float th = 8 + 16 + 2 + shownN * 18 + 8;
        wchar_t freed[64] = L"";
        if (hoverMark >= 0) {
            wchar_t gb[32];
            FormatGB(g.hist.marks[hoverMark].freedGB, gb, 32);
            Fmt(freed, 64, L"Cleared \x00B7 freed %s", gb);
            th += 4 + 6 + 16;
            float fw = 18 + u.gfx.Measure(freed, TS_CAPTION).w;
            if (fw > inner) inner = fw;
        }
        // Whole steps of 8, so the width doesn't twitch as the figures change.
        float tw = ceilf((inner + 2 + 20) / 8) * 8;
        if (tw < 168) tw = 168;
        // To the right of the pointer, or the left. When neither side has room, the wider side.
        float left = hx + 12;
        if (left + tw > r.w) left = hx - 12 - tw >= 0 || hx > r.w / 2 ? hx - 12 - tw : r.w - tw;
        if (left < 0) left = 0;
        RectF tr = R(u.gfx.Snap(left), 4, tw, th);
        u.gfx.Shadow(tr, 6, 24, 8, Alpha(C(0x10161CFF), g.lightTheme ? 0.14f : 0.45f));
        u.gfx.FillRR(tr, 6, C(t.surface));
        u.gfx.StrokeRR(tr, 6, C(t.border), u.gfx.Hair());
        float yy = tr.y + 8;
        u.gfx.Text(when, R(tr.x + 10, yy, tw - 20, 16), TS_CAPTION, C(t.text_2), TF_TABULAR);
        yy += 18;
        for (int k = 0; k < shownN; k++) {
            int ch = shown[k];
            Swatch(tr.x + 10, yy + 5, ch);
            u.gfx.Text(LINE_NAMES[ch], R(tr.x + 10 + nameX, yy, tw - 20 - nameX, 18), TS_CAPTION, C(t.text), TF_VCENTER);
            u.gfx.Text(vals[k], R(tr.x + 10, yy, tw - 20, 18), TS_CAPTION_STRONG, C(t.text), TF_VCENTER | TF_RIGHT | TF_TABULAR);
            yy += 18;
        }
        if (freed[0]) {
            yy += 4;
            u.gfx.Fill(R(tr.x + 10, yy, tw - 20, u.gfx.Hair()), C(t.border));
            yy += 6;
            u.gfx.Icon(IC_MARKER, tr.x + 10, yy + 2, 12, C(t.text_2));
            u.gfx.Text(freed, R(tr.x + 28, yy, tw - 38, 16), TS_CAPTION, C(t.text), TF_VCENTER);
        }
    }
    u.gfx.Translate(-r.x, -r.y);
}

float RangeButtonWidth() {
    float w = 0;
    for (int i = 0; i < GRAPH_RANGES; i++) {
        float m = u.gfx.Measure(kRangeNames[i], TS_CAPTION_STRONG).w;
        if (m > w) w = m;
    }
    return ceilf(w) + 10 + 6 + 12 + 8;
}

// The names under the chart. Click one to hide or show its line. With the page file view on, each
// has its current value. Wraps to as many rows as needed; returns the height.
float Legend(float x, float y, float w) {
    const ThemeColors& t = u.tc;
    bool pf = ShowPageFile();
    const int* order = pf ? LINE_ORDER_PF : LINE_ORDER;
    int lines = pf ? (int)CH_LINES : 3;
    const float rowH = 20;
    float cur[CH_COUNT] = { (float)g.mem.inUseGB, (float)g.mem.standbyGB, (float)g.mem.modifiedGB, (float)g.mem.commitGB,
                            (float)g.mem.pfUsedGB, (float)g.mem.commitMaxGB, (float)g.mem.pfMaxGB };
    float cx = x, cy = y, gap = pf ? 12.0f : 14.0f;
    for (int k = 0; k <= lines; k++) {
        bool marker = k == lines;
        int ch = marker ? -1 : order[k];
        const wchar_t* name = marker ? L"Clear" : LINE_NAMES[ch];
        wchar_t v[40] = L"";
        if (pf && !marker) LineValue(cur, ch, v, 40);
        float sw = marker ? 18.0f : 26.0f;
        float nw = u.gfx.Measure(name, TS_CAPTION).w;
        float vw = v[0] ? u.gfx.Measure(v, TS_CAPTION_STRONG, 10000, TF_TABULAR).w + 5 : 0;
        float iw = sw + nw + vw;
        if (cx > x && cx + iw > x + w) { cx = x; cy += rowH; }
        if (marker) {
            DIcon(IC_MARKER, cx, cy + 4, 12, C(t.text_2));
            DText(name, R(cx + sw, cy + 2, nw + 4, 16), TS_CAPTION, C(t.text_2), 0);
        } else {
            int id = MakeId(K_LINE, ch);
            bool on = g.set.lines[ch];
            RectF hit = R(cx - 4, cy, iw + 8, rowH);
            AddHit(hit, id, 4, false, LINE_TIPS[ch], true);
            if (!u.measuring) {
                float hv = HoverT(id);
                if (hv > 0) u.gfx.FillRR(hit, 4, Alpha(C(t.surface_2), hv));
                Swatch(cx, cy + 6, ch, on ? 1.0f : 0.35f);
                Color nc = on ? C(t.text_2) : C(t.disabled_text);
                u.gfx.Text(name, R(cx + sw, cy + 2, nw + 4, 16), TS_CAPTION, nc, 0);
                if (v[0]) u.gfx.Text(v, R(cx + sw + nw + 5, cy + 2, vw + 4, 16), TS_CAPTION_STRONG, on ? C(t.text) : C(t.disabled_text), TF_TABULAR);
                if (!on) u.gfx.Fill(R(cx + sw, u.gfx.Snap(cy + 11), nw, 1), nc);   // struck through when hidden
            }
        }
        cx += iw + gap;
    }
    return cy - y + rowH;
}

// Tick box beside the range dropdown.
float PageFileButtonWidth() { return 8 + 14 + 6 + ceilf(u.gfx.Measure(L"Page file", TS_CAPTION_STRONG).w) + 10; }

void PageFileButton(RectF b) {
    const ThemeColors& t = u.tc;
    int id = MakeId(K_PF_BTN);
    bool none = g.mem.pfSizeGB <= 0;
    AddHit(b, id, 6, none, none ? L"This PC has no page file" : L"Show the page file on the graph", true);
    if (u.measuring) return;
    float hv = none ? 0 : HoverT(id);
    bool down = !none && u.pressed == id && u.hover == id;
    bool on = ShowPageFile();
    u.gfx.FillRR(b, 6, none ? C(t.disabled_bg) : down ? C(t.surface_3) : Lerp(C(t.surface), C(t.surface_2), hv));
    u.gfx.StrokeRR(b, 6, none ? C(t.disabled_border) : C(t.control_border), u.gfx.Hair());
    RectF box = R(b.x + 8, b.y + 7, 14, 14);
    if (on) {
        u.gfx.FillRR(box, 3, C(t.accent));
        u.gfx.Icon(IC_CHECK, box.x + 2, box.y + 2, 10, C(t.on_accent));
    } else {
        u.gfx.StrokeRR(box, 3, none ? C(t.disabled_text) : C(t.border_strong), 1);
    }
    u.gfx.Text(L"Page file", R(box.r() + 6, b.y, b.r() - box.r() - 6, b.h), TS_CAPTION_STRONG, none ? C(t.disabled_text) : C(t.text), TF_VCENTER);
}

void GraphCard(RectF r) {
    const ThemeColors& t = u.tc;
    DFillRR(r, 8, C(t.surface));
    DStroke(r, 8, C(t.border), u.gfx.Hair());
    float x = r.x + 12, w = r.w - 24, y = r.y + 12;

    // Range dropdown button
    float bw = RangeButtonWidth();
    RectF b = R(x + w - bw, y, bw, 28);
    float pbw = PageFileButtonWidth();
    DText(L"Usage over time", R(x, y, w - bw - pbw - 16, 28), TS_SUBTITLE, C(t.text), TF_VCENTER | TF_ELLIPSIS);
    PageFileButton(R(b.x - 8 - pbw, y, pbw, 28));
    int id = MakeId(K_RANGE_BTN);
    AddHit(b, id, 6, false, L"Graph range", true);
    u.rangeBtn = R(b.x + u.ox, b.y + u.oy, b.w, b.h);
    if (!u.measuring) {
        float hv = HoverT(id);
        bool down = (u.pressed == id && u.hover == id) || u.rangeOpen;
        u.gfx.FillRR(b, 6, down ? C(t.surface_3) : Lerp(C(t.surface), C(t.surface_2), hv));
        u.gfx.StrokeRR(b, 6, C(t.control_border), u.gfx.Hair());
        u.gfx.Text(kRangeNames[g.set.range], R(b.x + 10, b.y, bw - 10 - 22, 28), TS_CAPTION_STRONG, C(t.text), TF_VCENTER);
        u.gfx.Icon(u.rangeOpen ? IC_CHEVRON_UP : IC_CHEVRON_DOWN, b.r() - 8 - 12, b.y + 8, 12, C(t.text_2));
    }

    float chartY = y + 28 + 8;
    bool saved = u.measuring;
    u.measuring = true;
    float lh = Legend(x, 0, w);
    u.measuring = saved;
    float ly = r.b() - 10 - lh;
    Chart(R(x, chartY, w, ly - 6 - chartY));
    Legend(x, ly, w);
}

// ---------------------------------------------------------------- status card
float ResultRow(float x, float y, float w, int icon, Color iconColor, const wchar_t* title, const wchar_t* caption,
                int btnId, const wchar_t* btnLabel, int btnIcon, BtnKind btnKind, bool btnDisabled) {
    const ThemeColors& t = u.tc;
    float bw = btnLabel ? ButtonWidth(btnLabel, btnIcon, true, false) : 0;
    float textX = x + 20 + 12;
    float textW = w - 20 - 12 - (btnLabel ? bw + 12 : 0);
    TextSize cs = u.gfx.Measure(caption, TS_CAPTION, textW, TF_WRAP);
    float h = 20 + cs.h;
    if (h < 36) h = 36;
    DIcon(icon, x, y + 2, 20, iconColor);
    DText(title, R(textX, y, textW, 20), TS_BODY_STRONG, C(t.text), TF_ELLIPSIS);
    DText(caption, R(textX, y + 20, textW, cs.h + 2), TS_CAPTION, C(t.text_3), TF_WRAP);
    if (btnLabel) Button(R(x + w - bw, u.gfx.Snap(y + (h - 28) / 2), bw, 28), btnId, btnLabel, btnIcon, btnKind, true, btnDisabled, nullptr);
    return h;
}

float StatusCard(RectF r) {
    const ThemeColors& t = u.tc;
    float x = r.x + 12, w = r.w - 24, y = r.y + 12;
    float h;
    if (g.clearing.active) {
        const ClearingState& c = g.clearing;
        int done = 0, run = -1;
        for (int i = 0; i < STEP_COUNT; i++) {
            if (c.steps[i].state == SS_RUNNING) run = i;
            else if (c.steps[i].state != SS_PENDING) done++;
        }
        float p = (done + (run >= 0 ? 0.5f : 0)) / (float)STEP_COUNT;
        int stepNo = run >= 0 ? run + 1 : (done + 1 > STEP_COUNT ? STEP_COUNT : done + 1);
        h = 12 + 20 + 8 + 4 + 8 + STEP_COUNT * 28 + 12;
        if (!u.measuring) {
            DFillRR(R(r.x, r.y, r.w, h), 8, C(t.surface));
            DStroke(R(r.x, r.y, r.w, h), 8, C(t.border), u.gfx.Hair());
            Spinner(x, y + 2, 16);
            wchar_t sn[32];
            Fmt(sn, 32, L"Step %d of %d", stepNo, STEP_COUNT);
            TextSize ts = u.gfx.Text(sn, R(x, y, w, 20), TS_CAPTION, C(t.text_3), TF_RIGHT | TF_VCENTER | TF_TABULAR);
            u.gfx.Text(L"Clearing memory\x2026", R(x + 26, y, w - 26 - ts.w - 8, 20), TS_BODY_STRONG, C(t.text), TF_VCENTER);
            if (p != (float)u.progressTo) { u.progressFrom = u.progressShown; u.progressTo = p; u.progressStart = u.now; }
            float k = EaseOut(AnimT(u.progressStart, 0.25));
            u.progressShown = (float)(u.progressFrom + (u.progressTo - u.progressFrom) * k);
            RectF bar = R(x, y + 28, w, 4);
            u.gfx.FillRR(bar, 2, C(t.track));
            if (u.progressShown > 0) u.gfx.FillRR(R(bar.x, bar.y, bar.w * u.progressShown, 4), 2, C(t.accent));
        }
        Steps(R(x, y + 40, w, STEP_COUNT * 28), c.steps);
        return h;
    }
    u.progressShown = 0;
    u.progressFrom = u.progressTo = 0;

    const LastResult& L = g.last;
    wchar_t title[96], cap[160], gb[32], ago[32];
    float rowH = 0;
    bool details = false;
    bool draw = !u.measuring;
    // Measure first so the card background can be drawn behind the content.
    for (int pass = 0; pass < 2; pass++) {
        bool real = pass == 1;
        if (real && !draw) break;
        bool saved = u.measuring;
        u.measuring = !real || saved;
        if (real) {
            float hh = 12 + rowH + 12 + (details ? 8 + 1 + 8 + STEP_COUNT * 28 : 0);
            DFillRR(R(r.x, r.y, r.w, hh), 8, C(t.surface));
            DStroke(R(r.x, r.y, r.w, hh), 8, C(t.border), u.gfx.Hair());
        }
        FormatAgo(GetTickCount64() - L.tick, ago, 32);
        switch (L.type) {
        case RES_NONE:
            rowH = ResultRow(x, y, w, IC_INFO, C(t.text_3), L"No clears yet",
                             g.elevated ? L"Press Clear now, or turn on automatic clearing in Settings."
                                        : L"Restart as administrator to clear memory.",
                             0, nullptr, -1, BTN_GHOST, false);
            details = false;
            break;
        case RES_SKIPPED:
            Fmt(title, 96, L"Skipped: %s running", L.proc);
            Fmt(cap, 160, L"%s \x00B7 %s", ago, SourceName(L.src));
            rowH = ResultRow(x, y, w, IC_SKIP, C(t.warning_icon), title, cap, MakeId(K_FORCE), L"Clear anyway", -1, BTN_SECONDARY, !ClearEnabled());
            details = false;
            break;
        case RES_PARTIAL: {
            int failed = 0, first = -1;
            for (int i = 0; i < STEP_COUNT; i++) if (L.steps[i].state == SS_FAILED) { failed++; if (first < 0) first = i; }
            FormatGB(L.freedGB, gb, 32);
            Fmt(title, 96, L"Freed %s \x00B7 %d step%s failed", gb, failed, failed == 1 ? L"" : L"s");
            if (first >= 0) Fmt(cap, 160, L"%s: %s", kStepLabels[first], L.steps[first].detail);
            else Fmt(cap, 160, L"%s \x00B7 %s", ago, SourceName(L.src));
            rowH = ResultRow(x, y, w, IC_WARNING, C(t.warning_icon), title, cap, MakeId(K_RETRY), L"Retry", IC_RETRY, BTN_SECONDARY, !ClearEnabled());
            details = true;
            break;
        }
        default:
            FormatGB(L.freedGB, gb, 32);
            Fmt(title, 96, L"Freed %s", gb);
            {
                wchar_t pfc[64];
                FormatPageFileChange(L.pfDeltaGB, L" \x00B7 page file ", pfc, 64);
                Fmt(cap, 160, L"%s \x00B7 %s%s", ago, SourceName(L.src), pfc);
            }
            rowH = ResultRow(x, y, w, IC_CHECK_CIRCLE, C(t.success), title, cap, MakeId(K_DETAILS), L"Details",
                             u.details ? IC_CHEVRON_UP : IC_CHEVRON_DOWN, BTN_GHOST, false);
            details = u.details && L.hasSteps;
            break;
        }
        if (details) {
            float dy = y + rowH + 8;
            DHLine(x, x + w, dy, C(t.border));
            Steps(R(x, dy + 1 + 8, w, STEP_COUNT * 28), L.steps);
        }
        u.measuring = saved;
    }
    h = 12 + rowH + 12 + (details ? 8 + 1 + 8 + STEP_COUNT * 28 : 0);
    return h;
}

// ---------------------------------------------------------------- footer
float Chip(float x, float cy, int id, int icon, bool on, const wchar_t* value, const wchar_t* name, const wchar_t* tip) {
    const ThemeColors& t = u.tc;
    float tw = u.gfx.Measure(value, TS_CAPTION_STRONG).w;
    float nw = u.gfx.Measure(name, TS_CAPTION).w;
    float w = ceilf(8 + 16 + 8 + (tw > nw ? tw : nw) + 8);
    RectF r = R(x, cy - 20, w, 40);
    AddHit(r, id, 6, false, tip, true);
    if (u.measuring) return w;
    float hv = HoverT(id);
    bool down = u.pressed == id && u.hover == id;
    if (down) u.gfx.FillRR(r, 6, C(t.surface_3));
    else if (hv > 0) u.gfx.FillRR(r, 6, Alpha(C(t.surface_2), hv));
    u.gfx.Icon(icon, r.x + 8, cy - 8, 16, on ? C(t.accent) : C(t.text_3));
    u.gfx.Text(value, R(r.x + 32, cy - 16, w - 36, 16), TS_CAPTION_STRONG, C(t.text), TF_TABULAR);
    u.gfx.Text(name, R(r.x + 32, cy, w - 36, 16), TS_CAPTION, C(t.text_3), 0);
    return w;
}

void Footer(RectF r) {
    const ThemeColors& t = u.tc;
    DFill(r, C(t.bg));
    DHLine(r.x, r.r(), r.y, C(t.border));
    float cy = r.y + r.h / 2;
    if (!g.elevated) {
        DIcon(IC_SHIELD, r.x + 16, cy - 8, 16, C(t.warning_icon));
        DText(L"Automatic clearing unavailable", R(r.x + 44, cy - 16, r.w - 56, 16), TS_CAPTION_STRONG, C(t.text), 0);
        DText(L"Needs administrator rights", R(r.x + 44, cy, r.w - 56, 16), TS_CAPTION, C(t.text_3), 0);
        return;
    }
    if (g.set.paused) {
        const wchar_t* label = L"Resume";
        float bw = ButtonWidth(label, IC_PLAY, true, false);
        DIcon(IC_PAUSE, r.x + 16, cy - 8, 16, C(t.warning_icon));
        float tw = r.w - 44 - bw - 24;
        DText(L"Automatic clearing paused", R(r.x + 44, cy - 16, tw, 16), TS_CAPTION_STRONG, C(t.text), TF_ELLIPSIS);
        DText(L"Timer and low-memory triggers won\x2019t run", R(r.x + 44, cy, tw, 16), TS_CAPTION, C(t.text_3), TF_ELLIPSIS);
        Button(R(r.r() - 12 - bw, u.gfx.Snap(cy - 14), bw, 28), MakeId(K_RESUME), label, IC_PLAY, BTN_SECONDARY, true, false, nullptr);
        return;
    }
    const Settings& s = g.set;
    wchar_t v1[48], n1[48], v2[48];
    if (s.timerOn) {
        ULONGLONG now = GetTickCount64();
        ULONGLONG rem = g.nextTimerDue > now ? g.nextTimerDue - now : 0;
        wchar_t clock[16];
        FormatClock(rem, clock, 16, false);
        Fmt(v1, 48, L"Next %s", clock);
        if (s.timerUnit) Fmt(n1, 48, L"Every %d %s", s.timerVal, s.timerVal == 1 ? L"hour" : L"hours");
        else Fmt(n1, 48, L"Every %d min", s.timerVal);
    } else {
        lstrcpynW(v1, L"Off", 48);
        lstrcpynW(n1, L"Timer", 48);
    }
    if (s.thrOn) Fmt(v2, 48, L"Below %d%% available", s.thr);
    else lstrcpynW(v2, L"Off", 48);
    float x = r.x + 8;
    x += Chip(x, cy, MakeId(K_CHIP_TIMER), IC_TIMER, s.timerOn, v1, n1, L"Timer settings") + 8;
    Chip(x, cy, MakeId(K_CHIP_THR), IC_THRESHOLD, s.thrOn, v2,
         LowMemoryOnlyAlerts() ? L"Low-memory alert" : L"Low-memory trigger", L"Low-memory settings");
    bool none = !s.timerOn && !s.thrOn;
    IconButton(R(r.r() - 12 - 32, cy - 16, 32, 32), MakeId(K_PAUSE), IC_PAUSE, 16, none,
               none ? L"Both triggers are off" : L"Pause automatic clearing");
}

} // namespace

const wchar_t* const kRangeNames[GRAPH_RANGES] = {
    L"1 minute", L"5 minutes", L"15 minutes", L"1 hour", L"6 hours", L"12 hours", L"24 hours"
};

// The range dropdown's list, drawn over everything below the title bar.
void DrawRangeMenu() {
    const ThemeColors& t = u.tc;
    float k = EaseOut(AnimT(u.rangeAnimStart, 0.12));
    AddHit(R(0, 0, u.W, u.H), MakeId(K_RANGE_DISMISS), 0, false, nullptr, false);
    const float itemH = 28, pad = 4;
    float w = u.rangeBtn.w + 24;
    if (w < 140) w = 140;
    float h = GRAPH_RANGES * itemH + pad * 2;
    float x = u.rangeBtn.r() - w;
    float y = u.rangeBtn.b() + 4;
    if (y + h > u.H - 8) y = u.rangeBtn.y - 4 - h;   // open upwards if there's no room below
    if (x < 8) x = 8;
    RectF m = R(u.gfx.Snap(x), u.gfx.Snap(y + 4 * (1 - k)), w, h);
    u.gfx.PushOpacity(k);
    u.gfx.Shadow(m, 6, 24, 8, Alpha(C(0x10161CFF), g.lightTheme ? 0.14f : 0.45f));
    u.gfx.FillRR(m, 6, C(t.surface));
    u.gfx.StrokeRR(m, 6, C(t.border), u.gfx.Hair());
    AddHit(m, MakeId(K_BLOCK), 6, false, nullptr, false);
    for (int i = 0; i < GRAPH_RANGES; i++) {
        RectF it = R(m.x + pad, m.y + pad + i * itemH, w - pad * 2, itemH);
        AddHit(it, MakeId(K_RANGE_ITEM, i), 4, false, nullptr, false);
        bool sel = i == g.set.range;
        if (i == u.rangeHot) u.gfx.FillRR(it, 4, C(t.surface_2));
        if (sel) u.gfx.Icon(IC_CHECK, it.x + 8, it.y + 8, 12, C(t.accent));
        u.gfx.Text(kRangeNames[i], R(it.x + 28, it.y, it.w - 36, itemH), sel ? TS_BODY_STRONG : TS_BODY, C(t.text), TF_VCENTER);
    }
    u.gfx.PopOpacity();
}

void DrawMain(RectF body) {
    const ThemeColors& t = u.tc;
    float x0 = 16, cw = u.W - 32;
    float y = body.y + 4;
    if (!g.elevated) y = Banner(x0, y, cw) + 12;

    // Hero
    double total = g.mem.totalGB > 0 ? g.mem.totalGB : 1;
    int pct = (int)(g.mem.inUseGB / total * 100 + 0.5);
    wchar_t pctText[16], sub[64], a[32], b[32];
    Fmt(pctText, 16, L"%d%%", pct);
    FormatGB(g.mem.inUseGB, a, 32);
    FormatGB(g.mem.totalGB, b, 32);
    Fmt(sub, 64, L"%s of %s total", a, b);
    const wchar_t* label = g.clearing.active ? L"Clearing\x2026" : L"Clear now";
    float bw = ButtonWidth(L"Clearing\x2026", -1, false, true);
    float bwn = ButtonWidth(L"Clear now", -1, false, true);
    if (bwn > bw) bw = bwn;
    float textW = cw - bw - 16;
    DText(L"Memory in use", R(x0, y, textW, 16), TS_CAPTION, C(t.text_2), 0);
    DText(pctText, R(x0, y + 16, textW, 40), TS_DISPLAY, C(t.text), TF_TABULAR);
    DText(sub, R(x0, y + 56, textW, 16), TS_CAPTION, C(t.text_3), TF_TABULAR | TF_ELLIPSIS);
    Button(R(x0 + cw - bw, u.gfx.Snap(y + 16), bw, 40), MakeId(K_CLEAR), label, -1, BTN_PRIMARY, false, !ClearEnabled(), ClearTip());
    y += 72 + 12;

    UsageBar(R(x0, y, cw, 8));
    y += 8 + 12;
    Stats(x0, y, cw);
    y += 38;

    float footTop = u.H - 52;
    float midTop = y + 12, midBot = footTop - 12;
    // Status card height first (measuring pass), then the graph takes what's left. The page file view
    // needs more room; the middle of the window scrolls when it doesn't fit.
    bool saved = u.measuring;
    u.measuring = true;
    float sh = StatusCard(R(x0, 0, cw, 0));
    u.measuring = saved;
    float avail = midBot - midTop;
    float gh = avail - 12 - sh;
    float minG = ShowPageFile() ? 300.0f : 208.0f;
    if (gh < minG) gh = minG;
    u.mainContentH = gh + 12 + sh;
    u.midTop = midTop;
    u.midH = avail;
    // When a clear starts, bring the progress into view.
    if (g.clearing.active && !u.wasClearing) u.mainScroll = 100000;
    u.wasClearing = g.clearing.active;
    float maxS = u.mainContentH - avail;
    if (maxS < 0) maxS = 0;
    if (u.mainScroll > maxS) u.mainScroll = maxS;
    if (u.mainScroll < 0) u.mainScroll = 0;
    RectF clip = R(0, midTop - 12, u.W, footTop - (midTop - 12));
    float oy = -u.mainScroll;
    if (!u.measuring) { u.gfx.PushClip(clip); u.gfx.Translate(0, oy); }
    u.oy += oy;
    bool wasClip = u.hitClipOn;
    RectF oldClip = u.hitClip;
    u.hitClipOn = true;
    u.hitClip = clip;
    GraphCard(R(x0, midTop, cw, gh));
    StatusCard(R(x0, midTop + gh + 12, cw, sh));
    u.hitClipOn = wasClip;
    u.hitClip = oldClip;
    u.oy -= oy;
    if (!u.measuring) {
        u.gfx.Translate(0, -oy);
        u.gfx.PopClip();
        if (maxS > 0) {
            float track = clip.h - 8, thumb = track * avail / u.mainContentH;
            if (thumb < 24) thumb = 24;
            float ty = clip.y + 4 + (u.mainScroll / maxS) * (track - thumb);
            u.gfx.FillRR(R(u.W - 10, ty, 4, thumb), 2, Alpha(C(t.text_3), 0.45f));
        }
    }
    Footer(R(0, footTop, u.W, 52));
}
