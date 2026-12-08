// Main view: memory summary, graph, clearing status and the automation footer.
#include "ui_internal.h"
#include <math.h>

namespace {

const int RANGE_STEP[4] = { 1, 5, 15, 60 };
const wchar_t* const RANGE_LABELS[4] = { L"1m", L"5m", L"15m", L"1h" };
const wchar_t* const RANGE_AXIS[4][3] = {
    { L"\x2212" L"60 s", L"\x2212" L"30 s", L"Now" },
    { L"\x2212" L"5 min", L"\x2212" L"2.5 min", L"Now" },
    { L"\x2212" L"15 min", L"\x2212" L"7.5 min", L"Now" },
    { L"\x2212" L"60 min", L"\x2212" L"30 min", L"Now" },
};
const wchar_t* const RANGE_TIPS[4] = { L"Last minute", L"Last 5 minutes", L"Last 15 minutes", L"Last hour" };

struct GPoint { float u, s, m; bool ok; };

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
bool SampleAt(ULONGLONG k, float* uu, float* ss, float* mm) {
    const History& h = g.hist;
    if (k >= h.count) return false;
    ULONGLONG oldest = h.count > HISTORY_LEN ? h.count - HISTORY_LEN : 0;
    if (k < oldest) return false;
    int i = (int)(k % HISTORY_LEN);
    *uu = h.u[i]; *ss = h.s[i]; *mm = h.m[i];
    return true;
}

void ComputePoints(GPoint* pts, int step, long long bcur) {
    const History& h = g.hist;
    long long T = (long long)h.count - 1;
    for (int i = 0; i < 60; i++) {
        long long b = bcur - 59 + i;
        pts[i].ok = false;
        if (b < 0) continue;
        long long k0 = b * step, k1 = k0 + step - 1;
        if (k1 > T) k1 = T;
        double su = 0, ss = 0, sm = 0;
        int n = 0;
        for (long long k = k0; k <= k1; k++) {
            float a, bb, c;
            if (SampleAt((ULONGLONG)k, &a, &bb, &c)) { su += a; ss += bb; sm += c; n++; }
        }
        if (n) { pts[i].u = (float)(su / n); pts[i].s = (float)(ss / n); pts[i].m = (float)(sm / n); pts[i].ok = true; }
    }
}

ID2D1PathGeometry* SeriesPath(const GPoint* pts, int which, float pw, float padT, float ph, float ymax, bool area) {
    ID2D1PathGeometry* geo = u.gfx.NewPath();
    if (!geo) return nullptr;
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink))) { geo->Release(); return nullptr; }
    bool started = false;
    float firstX = 0, lastX = 0;
    float base = padT + ph;
    for (int i = 0; i < 60; i++) {
        if (!pts[i].ok) continue;
        float v = which == 0 ? pts[i].u : which == 1 ? pts[i].s : pts[i].m;
        float x = i / 59.0f * pw;
        float y = padT + ph * (1 - v / ymax);
        if (y < padT) y = padT;
        D2D1_POINT_2F p = { x, y };
        if (!started) {
            if (area) {
                D2D1_POINT_2F b0 = { x, base };
                sink->BeginFigure(b0, D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(p);
            } else {
                sink->BeginFigure(p, D2D1_FIGURE_BEGIN_HOLLOW);
            }
            started = true;
            firstX = x;
        } else {
            sink->AddLine(p);
        }
        lastX = x;
    }
    if (started) {
        if (area) {
            D2D1_POINT_2F b1 = { lastX, base };
            sink->AddLine(b1);
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        } else {
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
        }
    }
    (void)firstX;
    sink->Close();
    sink->Release();
    return geo;
}

void Swatch(float x, float y, int which) {
    const ThemeColors& t = u.tc;
    if (which == 0) {
        u.gfx.Fill(R(x, y + 2.5f, 20, 5.5f), C(t.series_inuse_fill));
        u.gfx.Line(x, y + 2.5f, x + 20, y + 2.5f, C(t.series_inuse), 1.5f);
    } else if (which == 1) {
        u.gfx.Line(x, y + 4, x + 20, y + 4, C(t.series_standby), 1.5f, u.gfx.dashStandby);
    } else {
        u.gfx.Line(x + 1, y + 4, x + 20, y + 4, C(t.series_modified), 2.0f, u.gfx.dotModified);
    }
}

void Chart(RectF r) {
    const ThemeColors& t = u.tc;
    int range = g.set.range;
    int step = RANGE_STEP[range];
    const float padR = 34, padT = 10, padB = 20;
    float pw = r.w - padR, ph = r.h - padT - padB;
    if (pw < 40 || ph < 20) return;

    // Focus and hover region is the plot.
    AddHit(R(r.x, r.y, r.w, r.h), MakeId(K_GRAPH), 4, false, nullptr, g.hist.count >= 2);
    if (u.measuring) return;

    double total = g.mem.totalGB > 0 ? g.mem.totalGB : 16;
    float ymax = (float)(ceil(total / 4.0) * 4.0);
    if (ymax < 4) ymax = 4;

    u.gfx.Translate(r.x, r.y);
    // Grid and labels
    for (int i = 0; i <= 4; i++) {
        float v = ymax * i / 4;
        float yy = u.gfx.Snap(padT + ph * (1 - v / ymax));
        u.gfx.Fill(R(0, yy, pw, u.gfx.Hair()), i == 0 ? C(t.border) : C(t.gridline));
        wchar_t lab[16];
        if (i == 4) Fmt(lab, 16, L"%d GB", (int)v);
        else if (v == floorf(v)) Fmt(lab, 16, L"%d", (int)v);
        else Fmt(lab, 16, L"%.1f", v);
        u.gfx.Text(lab, R(pw + 6, yy - 8, padR - 6, 16), TS_MICRO, C(t.text_3), TF_VCENTER);
    }
    u.gfx.Text(RANGE_AXIS[range][0], R(0, r.h - 16, 80, 16), TS_MICRO, C(t.text_3), TF_VCENTER);
    u.gfx.Text(RANGE_AXIS[range][1], R(pw / 2 - 40, r.h - 16, 80, 16), TS_MICRO, C(t.text_3), TF_VCENTER | TF_CENTER);
    u.gfx.Text(RANGE_AXIS[range][2], R(pw - 80, r.h - 16, 80, 16), TS_MICRO, C(t.text_3), TF_VCENTER | TF_RIGHT);

    long long T = (long long)g.hist.count - 1;
    long long bcur = T >= 0 ? T / step : 0;
    GPoint pts[60];
    int valid = 0;
    if (T >= 0) {
        ComputePoints(pts, step, bcur);
        for (int i = 0; i < 60; i++) if (pts[i].ok) valid++;
    }
    if (valid < 2) {
        float cx = pw / 2, cy = padT + ph / 2;
        u.gfx.Icon(IC_CHART, cx - 10, cy - 34, 20, C(t.text_3));
        u.gfx.Text(L"Collecting data", R(0, cy - 10, pw, 20), TS_BODY_STRONG, C(t.text_2), TF_CENTER | TF_VCENTER);
        u.gfx.Text(L"The graph fills in as memory is sampled, once a second.", R(8, cy + 10, pw - 16, 32), TS_CAPTION, C(t.text_3), TF_CENTER | TF_WRAP);
        u.gfx.Translate(-r.x, -r.y);
        return;
    }

    // Slide left by one point when a new bucket starts.
    if ((ULONGLONG)bcur != u.lastBucket) {
        if ((ULONGLONG)bcur == u.lastBucket + 1) u.slideStart = u.now;
        u.lastBucket = (ULONGLONG)bcur;
    }
    float dx = pw / 59.0f;
    float shift = u.slideStart > 0 ? dx * (1 - EaseOut(AnimT(u.slideStart, 0.2))) : 0;

    u.gfx.PushClip(R(0, 0, pw + 1, padT + ph + 1));
    u.gfx.Translate(shift, 0);
    ID2D1PathGeometry* area = SeriesPath(pts, 0, pw, padT, ph, ymax, true);
    ID2D1PathGeometry* lu = SeriesPath(pts, 0, pw, padT, ph, ymax, false);
    ID2D1PathGeometry* ls = SeriesPath(pts, 1, pw, padT, ph, ymax, false);
    ID2D1PathGeometry* lm = SeriesPath(pts, 2, pw, padT, ph, ymax, false);
    if (area) { u.gfx.FillGeometry(area, C(t.series_inuse_fill)); area->Release(); }
    if (ls) { u.gfx.StrokeGeometry(ls, C(t.series_standby), 1.5f, u.gfx.dashStandby); ls->Release(); }
    if (lm) { u.gfx.StrokeGeometry(lm, C(t.series_modified), 2.0f, u.gfx.dotModified); lm->Release(); }
    if (lu) { u.gfx.StrokeGeometry(lu, C(t.series_inuse), 1.5f, u.gfx.round); lu->Release(); }

    // Clear markers
    long long start = (bcur - 59) * step;
    int hoverMark = -1;
    for (int i = 0; i < g.hist.markCount; i++) {
        const ClearMark& mk = g.hist.marks[i];
        long long s = (long long)mk.sample;
        if (s < start - step / 2 || s > T) continue;
        float pos = (float)(((double)s / step) - (double)(bcur - 59)) / 59.0f * pw;
        if (pos < 0) pos = 0;
        if (pos > pw) pos = pw;
        float cx = u.gfx.Snap(pos) + 0.5f;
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
        if (u.graphHover >= 0) {
            long long hb = bcur - 59 + u.graphHover;
            if (s / step == hb || (s / step == hb + 1 && u.graphHover == 59)) hoverMark = i;
        }
    }
    u.gfx.Translate(-shift, 0);
    u.gfx.PopClip();

    // Crosshair and readout
    if (u.graphHover >= 0 && pts[u.graphHover].ok) {
        const GPoint& p = pts[u.graphHover];
        float hx = u.gfx.Snap(u.graphHover / 59.0f * pw) + 0.5f;
        u.gfx.Line(hx, padT, hx, padT + ph, C(t.text_2), 1);
        float vals[3] = { p.s, p.m, p.u };
        uint32_t cols[3] = { t.series_standby, t.series_modified, t.series_inuse };
        for (int i = 0; i < 3; i++) {
            float yy = padT + ph * (1 - vals[i] / ymax);
            u.gfx.FillCircle(hx, yy, 3, C(t.surface));
            u.gfx.StrokeCircle(hx, yy, 3, C(cols[i]), 1.5f);
        }
        long long b = bcur - 59 + u.graphHover;
        long long endSample = (b + 1) * step - 1;
        if (endSample > T) endSample = T;
        long long agoS = T - endSample;
        wchar_t clock[16], when[64];
        FormatClock(0, clock, 16, true);
        {
            // clock of that sample: now minus agoS seconds
            FILETIME ft;
            GetSystemTimeAsFileTime(&ft);
            ULARGE_INTEGER q;
            q.LowPart = ft.dwLowDateTime;
            q.HighPart = ft.dwHighDateTime;
            q.QuadPart -= (ULONGLONG)agoS * 10000000ULL;
            ft.dwLowDateTime = q.LowPart;
            ft.dwHighDateTime = q.HighPart;
            FILETIME lft;
            SYSTEMTIME st;
            FileTimeToLocalFileTime(&ft, &lft);
            FileTimeToSystemTime(&lft, &st);
            Fmt(clock, 16, L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
        }
        if (agoS == 0) Fmt(when, 64, L"%s \x00B7 now", clock);
        else if (agoS < 60) Fmt(when, 64, L"%s \x00B7 %d s ago", clock, (int)agoS);
        else Fmt(when, 64, L"%s \x00B7 %d min ago", clock, (int)((agoS + 30) / 60));

        float tw = 164;
        float th = 8 + 16 + 2 + 3 * 18 + 8;
        wchar_t freed[64] = L"";
        if (hoverMark >= 0) {
            wchar_t gb[32];
            FormatGB(g.hist.marks[hoverMark].freedGB, gb, 32);
            Fmt(freed, 64, L"Cleared \x00B7 freed %s", gb);
            th += 4 + 6 + 16;
        }
        float left = hx + 12;
        if (left + tw > r.w) left = hx - tw - 12;
        if (left < 0) left = 0;
        RectF tr = R(u.gfx.Snap(left), 4, tw, th);
        u.gfx.Shadow(tr, 6, 24, 8, Alpha(C(0x10161CFF), g.lightTheme ? 0.14f : 0.45f));
        u.gfx.FillRR(tr, 6, C(t.surface));
        u.gfx.StrokeRR(tr, 6, C(t.border), u.gfx.Hair());
        float yy = tr.y + 8;
        u.gfx.Text(when, R(tr.x + 10, yy, tw - 20, 16), TS_CAPTION, C(t.text_2), TF_TABULAR);
        yy += 18;
        const wchar_t* names[3] = { L"In use", L"Standby", L"Modified" };
        float rv[3] = { p.u, p.s, p.m };
        for (int i = 0; i < 3; i++) {
            Swatch(tr.x + 10, yy + 5, i);
            u.gfx.Text(names[i], R(tr.x + 38, yy, 80, 18), TS_CAPTION, C(t.text), TF_VCENTER);
            wchar_t v[32];
            FormatGB(rv[i], v, 32);
            u.gfx.Text(v, R(tr.x + 10, yy, tw - 20, 18), TS_CAPTION_STRONG, C(t.text), TF_VCENTER | TF_RIGHT | TF_TABULAR);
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

void GraphCard(RectF r) {
    const ThemeColors& t = u.tc;
    DFillRR(r, 8, C(t.surface));
    DStroke(r, 8, C(t.border), u.gfx.Hair());
    float x = r.x + 12, w = r.w - 24, y = r.y + 12;
    DText(L"Usage over time", R(x, y, w, 28), TS_SUBTITLE, C(t.text), TF_VCENTER);
    float sw = SegWidth(RANGE_LABELS, 4, true);
    Segmented(R(x + w - sw, y, sw, 28), K_RANGE, RANGE_LABELS, 4, g.set.range, true, false);
    for (int i = 0; i < 4 && !u.measuring; i++) {
        // tooltips for range segments
        for (int h = u.hitCount - 1; h >= 0; h--) if (u.hits[h].id == MakeId(K_RANGE, i)) { u.hits[h].tip = RANGE_TIPS[i]; break; }
    }
    float chartY = y + 28 + 8;
    float chartH = r.b() - 12 - 16 - 8 - chartY;
    Chart(R(x, chartY, w, chartH));
    // Legend
    if (!u.measuring) {
        float ly = r.b() - 12 - 16, lx = x;
        const wchar_t* names[3] = { L"In use", L"Standby", L"Modified" };
        for (int i = 0; i < 3; i++) {
            Swatch(lx, ly + 4, i);
            TextSize ts = u.gfx.Text(names[i], R(lx + 26, ly, 100, 16), TS_CAPTION, C(t.text_2), 0);
            lx += 26 + ts.w + 16;
        }
        u.gfx.Icon(IC_MARKER, lx, ly + 2, 12, C(t.text_2));
        u.gfx.Text(L"Clear", R(lx + 18, ly, 60, 16), TS_CAPTION, C(t.text_2), 0);
    }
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
            Fmt(cap, 160, L"%s \x00B7 %s", ago, SourceName(L.src));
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
    Chip(x, cy, MakeId(K_CHIP_THR), IC_THRESHOLD, s.thrOn, v2, L"Low-memory trigger", L"Low-memory settings");
    bool none = !s.timerOn && !s.thrOn;
    IconButton(R(r.r() - 12 - 32, cy - 16, 32, 32), MakeId(K_PAUSE), IC_PAUSE, 16, none,
               none ? L"Both triggers are off" : L"Pause automatic clearing");
}

} // namespace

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
    // Status card height first (measuring pass), then the graph takes what's left (at least 208).
    bool saved = u.measuring;
    u.measuring = true;
    float sh = StatusCard(R(x0, 0, cw, 0));
    u.measuring = saved;
    float avail = midBot - midTop;
    float gh = avail - 12 - sh;
    if (gh < 208) gh = 208;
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
