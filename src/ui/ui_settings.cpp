// Settings page and the running-process picker.
#include "ui_internal.h"
#include "../settings.h"
#include "../disclaimer.h"
#include <math.h>

namespace {

float X0, X1;     // content edges
int gGroup;       // group index during layout
float gGroupTop;
float gAnchorAuto;

// ---------------------------------------------------------------- layout helpers
float GroupTitle(float y, const wchar_t* text, bool first) {
    if (!first) y += 12;
    DText(text, R(X0, y, X1 - X0, 20), TS_BODY_STRONG, C(u.tc.text), 0);
    return y + 20 + 8;
}

void BeginGroup(float y, bool plain) {
    gGroupTop = y;
    float h = u.groupH[gGroup];
    if (!u.measuring && h > 0) {
        RectF r = R(X0, y, X1 - X0, h);
        DFillRR(r, 8, C(u.tc.surface));
        DStroke(r, 8, C(u.tc.border), u.gfx.Hair());
    }
    (void)plain;
}

float EndGroup(float y) {
    u.groupH[gGroup] = y - gGroupTop;
    gGroup++;
    return y + 8;
}

void Separator(float y) { DHLine(X0 + 1, X1 - 1, y, C(u.tc.border)); }

// Label + optional help, left side of a row. Returns block height.
float LabelBlock(float x, float y, float w, const wchar_t* label, const wchar_t* help, bool disabled, bool measureOnly) {
    const ThemeColors& t = u.tc;
    float hh = help ? u.gfx.Measure(help, TS_CAPTION, w, TF_WRAP).h : 0;
    if (!measureOnly) {
        DText(label, R(x, y, w, 20), TS_BODY, disabled ? C(t.disabled_text) : C(t.text), TF_ELLIPSIS);
        if (help) DText(help, R(x, y + 20, w, hh + 2), TS_CAPTION, disabled ? C(t.disabled_text) : C(t.text_3), TF_WRAP);
    }
    return 20 + hh;
}

// A checkbox with its label, 24 high.
void Checkbox(float x, float y, int id, const wchar_t* label, bool on) {
    const ThemeColors& t = u.tc;
    float lw = u.gfx.Measure(label, TS_BODY).w;
    AddHit(R(x - 2, y, 18 + 10 + lw + 6, 24), id, 4, false, nullptr, true);
    if (u.measuring) return;
    RectF box = R(x, y + 3, 18, 18);
    if (on) {
        u.gfx.FillRR(box, 4, Lerp(C(t.accent), C(t.accent_hover), HoverT(id)));
        u.gfx.Icon(IC_CHECK, box.x + 3, box.y + 3, 12, C(t.on_accent));
    } else {
        u.gfx.FillRR(box, 4, Lerp(C(t.surface), C(t.surface_2), HoverT(id)));
        u.gfx.StrokeRR(box, 4, C(t.border_strong), 1);
    }
    u.gfx.Text(label, R(x + 28, y, lw + 4, 24), TS_BODY, C(t.text), TF_VCENTER);
}

float SwitchRow(float y, int tg, bool on, const wchar_t* label, const wchar_t* help, bool first, bool disabled) {
    float padL = 16, padR = 12;
    float w = X1 - X0 - padL - padR - SwitchWidth() - 12;
    float bh = LabelBlock(0, 0, w, label, help, disabled, true);
    float h = bh + 20;
    if (h < 52) h = 52;
    if (!first) Separator(y);
    LabelBlock(X0 + padL, y + (h - bh) / 2, w, label, help, disabled, false);
    Switch(X1 - padR, y + h / 2, tg, on, disabled);
    return h;
}

void NumberInput(float x, float y, int field, bool disabled) {
    const ThemeColors& t = u.tc;
    RectF r = R(x, y, 112, 32);
    AddHit(r, MakeId(K_NUM, field), 6, disabled, nullptr, true);
    int dec = MakeId(K_NUM_DEC, field), inc = MakeId(K_NUM_INC, field);
    AddHit(R(x, y, 32, 32), dec, 6, disabled, L"Decrease", false);
    AddHit(R(x + 80, y, 32, 32), inc, 6, disabled, L"Increase", false);
    if (u.measuring) return;
    DFillRR(r, 6, disabled ? C(t.disabled_bg) : C(t.surface));
    DStroke(r, 6, disabled ? C(t.disabled_border) : C(t.border_strong), u.gfx.Hair());
    int ids[2] = { dec, inc };
    for (int i = 0; i < 2; i++) {
        RectF b = R(i ? x + 80 : x, y, 32, 32);
        if (!disabled) {
            float hv = HoverT(ids[i]);
            bool down = u.pressed == ids[i] && u.hover == ids[i];
            Color bg = down ? C(t.surface_3) : Alpha(C(t.surface_2), hv);
            if (bg.a > 0) DFillRR(Inset(b, 1), 5, bg);
        }
        DIcon(i ? IC_PLUS : IC_MINUS, b.x + 10, b.y + 10, 12, disabled ? C(t.disabled_text) : C(t.text_2));
    }
    wchar_t v[16];
    bool editing = u.numEditing == field;
    if (editing) lstrcpynW(v, u.numBuf, 16);
    else Fmt(v, 16, L"%d", NumberValue(field));
    TextSize ts = DText(v, R(x + 32, y, 48, 32), TS_BODY, disabled ? C(t.disabled_text) : C(t.text), TF_CENTER | TF_VCENTER | TF_TABULAR);
    if (editing) {
        float cx = x + 32 + 24 + ts.w / 2 + 1;
        DFill(R(u.gfx.Snap(cx), y + 8, u.gfx.Hair(), 16), C(t.text));
    }
}

void Slider(RectF r, int value, bool disabled) {
    const ThemeColors& t = u.tc;
    int id = MakeId(K_SLIDER);
    AddHit(r, id, 6, disabled, nullptr, true);
    if (u.measuring) return;
    float k = (value - 5) / 45.0f;
    float cx = r.x + 9 + k * (r.w - 18), cy = r.y + r.h / 2;
    RectF track = R(r.x, cy - 2, r.w, 4);
    DFillRR(track, 2, disabled ? C(t.disabled_border) : C(t.track));
    if (!disabled) DFillRR(R(track.x, track.y, cx - track.x, 4), 2, C(t.accent));
    float ring = 4;
    if (!disabled) {
        if (u.pressed == id || u.sliderDrag) ring = 5;
        else ring = 4 - HoverT(id);
    }
    u.gfx.FillCircle(cx, cy, 9, disabled ? C(t.disabled_border) : C(t.control_border));
    u.gfx.FillCircle(cx, cy, 8, C(t.surface));
    u.gfx.FillCircle(cx, cy, 8 - ring, disabled ? C(t.disabled_text) : C(t.accent));
}

void Radio(RectF r, int idx, bool on, const wchar_t* label, const wchar_t* help) {
    const ThemeColors& t = u.tc;
    int id = MakeId(K_STORE, idx);
    AddHit(r, id, 9, false, nullptr, on);
    if (u.measuring) return;
    float hv = HoverT(id);
    RectF dot = R(r.x, r.y + 6 + 1, 18, 18);
    float cx = dot.x + 9, cy = dot.y + 9;
    if (on) {
        u.gfx.FillCircle(cx, cy, 9, C(t.accent));
        u.gfx.FillCircle(cx, cy, 4, C(t.on_accent));
    } else {
        u.gfx.FillCircle(cx, cy, 9, C(t.border_strong));
        u.gfx.FillCircle(cx, cy, 8, Lerp(C(t.surface), C(t.surface_2), hv));
    }
    DText(label, R(r.x + 28, r.y + 6, r.w - 28, 20), TS_BODY, C(t.text), TF_ELLIPSIS);
    DText(help, R(r.x + 28, r.y + 26, r.w - 28, 16), TS_CAPTION, C(t.text_3), TF_ELLIPSIS);
}

bool IsRunningNow(const wchar_t* name) { return StrListHas(&u.running, name); }

} // namespace

// ---------------------------------------------------------------- settings layout (two passes)
float SettingsLayout(float width, bool draw) {
    const ThemeColors& t = u.tc;
    const Settings& s = g.set;
    bool saved = u.measuring;
    u.measuring = !draw;
    X0 = 16;
    X1 = width - 16;
    gGroup = 0;
    float y = 0;
    float cw = X1 - X0;

    // ---- General
    y = GroupTitle(y, L"General", true);
    BeginGroup(y, false);
    y += SwitchRow(y, TG_STARTUP, s.startup, L"Start with Windows",
                   g.elevated ? L"Starts in the notification area when you sign in."
                              : L"Starts in the notification area when you sign in. Restart as admin to start elevated.", true, false);
    {   // Theme
        Separator(y);
        static const wchar_t* const themes[3] = { L"System", L"Light", L"Dark" };
        float sw = SegWidth(themes, 3, false);
        DText(L"Theme", R(X0 + 16, y, cw - 16 - sw - 24, 52), TS_BODY, C(t.text), TF_VCENTER);
        Segmented(R(X1 - 12 - sw, y + 10, sw, 32), K_THEME, themes, 3, s.theme, false, false);
        y += 52;
    }
    Separator(y);
    y += SwitchRow(y, TG_SMOOTH, s.smoothGraph, L"Smooth graph",
                   L"Updates the graph 10 times a second while the window is open. Turn off to use less CPU.", true, false);
    {   // Title and taskbar text
        Separator(y);
        const wchar_t* help = L"Shown in the title bar, taskbar label and Alt+Tab. Free is the Available figure.";
        static const wchar_t* const labels[TITLE_STATS] = { L"Used %", L"Used GB", L"Free %", L"Free GB" };
        float w = cw - 28;
        float bh = LabelBlock(X0 + 16, y + 10, w, L"Title and taskbar text", help, false, false);
        float cy = y + 10 + bh + 8;
        float col = w / 2;
        for (int i = 0; i < TITLE_STATS; i++)
            Checkbox(X0 + 16 + (i % 2) * col, cy + (i / 2) * 28, MakeId(K_TITLE_STAT, i), labels[i], s.title[i]);
        y = cy + 2 * 28 + 8;
    }
    {   // Launch as administrator / closing the window
        static const wchar_t* const elev[3] = { L"Ask", L"Always", L"Never" };
        static const wchar_t* const close[3] = { L"Ask", L"Tray", L"Exit" };
        struct { const wchar_t* label; const wchar_t* help; const wchar_t* const* opts; int kind; int sel; } rows[2] = {
            { L"Launch as administrator", L"When Clear Memory is opened without admin rights.", elev, K_ELEV, s.elevateMode },
            { L"Close button", L"Tray keeps it running in the notification area.", close, K_CLOSEACT, s.closeAction },
        };
        for (int r = 0; r < 2; r++) {
            Separator(y);
            float sw = SegWidth(rows[r].opts, 3, false);
            float w = cw - 16 - 12 - sw - 12;
            float bh = LabelBlock(0, 0, w, rows[r].label, rows[r].help, false, true);
            float h = bh + 20 < 52 ? 52 : bh + 20;
            LabelBlock(X0 + 16, y + (h - bh) / 2, w, rows[r].label, rows[r].help, false, false);
            Segmented(R(X1 - 12 - sw, u.gfx.Snap(y + (h - 32) / 2), sw, 32), rows[r].kind, rows[r].opts, 3, rows[r].sel, false, false);
            y += h;
        }
    }
    {   // Settings location
        Separator(y);
        float ry = y + 10;
        DText(L"Settings location", R(X0 + 16, ry, cw - 28, 20), TS_BODY, C(t.text), 0);
        ry += 22;
        Radio(R(X0 + 16, ry, cw - 28, 48), 0, !s.portable, L"AppData (default)", L"%APPDATA%\\Clear Memory\\settings.ini");
        ry += 50;
        Radio(R(X0 + 16, ry, cw - 28, 48), 1, s.portable, L"Portable", L"settings.ini next to ClearMemory.exe");
        ry += 48;
        y = ry + 10;
    }
    {   // Backup
        Separator(y);
        float ew = ButtonWidth(L"Export", IC_EXPORT, true, false), iw = ButtonWidth(L"Import", IC_IMPORT, true, false);
        float ctrlW = ew + 8 + iw;
        float w = cw - 16 - 12 - ctrlW - 12;
        float bh = LabelBlock(0, 0, w, L"Backup", L"Settings and exclusions as one file.", false, true);
        float h = bh + 20 < 52 ? 52 : bh + 20;
        LabelBlock(X0 + 16, y + (h - bh) / 2, w, L"Backup", L"Settings and exclusions as one file.", false, false);
        float by = u.gfx.Snap(y + (h - 28) / 2);
        Button(R(X1 - 12 - ctrlW, by, ew, 28), MakeId(K_EXPORT), L"Export", IC_EXPORT, BTN_SECONDARY, true, false, nullptr);
        Button(R(X1 - 12 - iw, by, iw, 28), MakeId(K_IMPORT), L"Import", IC_IMPORT, BTN_SECONDARY, true, false, nullptr);
        y += h;
    }
    y = EndGroup(y);

    // ---- Automatic clearing
    gAnchorAuto = y;
    y = GroupTitle(y, L"Automatic clearing", false);
    BeginGroup(y, false);
    y += SwitchRow(y, TG_TIMER, s.timerOn, L"Clear on a timer", L"Runs in the background, even with this window closed.", true, false);
    {   // Every N min/h
        bool dis = !s.timerOn;
        Separator(y);
        static const wchar_t* const units[2] = { L"min", L"h" };
        float sw = SegWidth(units, 2, false);
        float ctrlW = 112 + 8 + sw;
        DText(L"Every", R(X0 + 40, y, cw - 40 - ctrlW - 24, 52), TS_BODY, dis ? C(t.disabled_text) : C(t.text), TF_VCENTER);
        NumberInput(X1 - 12 - ctrlW, y + 10, NUM_TIMER, dis);
        Segmented(R(X1 - 12 - sw, y + 10, sw, 32), K_UNIT, units, 2, s.timerUnit, false, dis);
        y += 52;
    }
    y += 0;
    {
        Separator(y);
        y += SwitchRow(y, TG_THR, s.thrOn, L"Clear when memory runs low", L"Starts a clear when available memory drops below the threshold.", true, false);
    }
    {   // Threshold slider
        bool dis = !s.thrOn;
        Separator(y);
        float ry = y + 10, x = X0 + 40, w = X1 - 12 - x;
        wchar_t val[16], help[128], gb[32];
        Fmt(val, 16, L"%d%%", s.thr);
        FormatGB(g.mem.totalGB * s.thr / 100.0, gb, 32);
        Fmt(help, 128, L"A clear starts when less than %s is available.", gb);
        DText(L"Available memory below", R(x, ry, w - 48, 20), TS_BODY, dis ? C(t.disabled_text) : C(t.text), 0);
        DText(val, R(x, ry, w, 20), TS_BODY_STRONG, dis ? C(t.disabled_text) : C(t.text), TF_RIGHT | TF_TABULAR);
        ry += 24;
        Slider(R(x, ry, w, 20), s.thr, dis);
        ry += 24;
        float hh = u.gfx.Measure(help, TS_CAPTION, w, TF_WRAP).h;
        DText(help, R(x, ry, w, hh + 2), TS_CAPTION, dis ? C(t.disabled_text) : C(t.text_3), TF_WRAP);
        y = ry + hh + 10;
    }
    {   // Cooldown
        bool dis = !s.thrOn;
        Separator(y);
        float unitW = u.gfx.Measure(L"min", TS_BODY).w;
        float ctrlW = 112 + 8 + unitW;
        float w = cw - 40 - 12 - ctrlW - 12;
        float bh = LabelBlock(0, 0, w, L"Wait between clears", L"Stops repeat clears while memory stays low.", dis, true);
        float h = bh + 20 < 52 ? 52 : bh + 20;
        LabelBlock(X0 + 40, y + (h - bh) / 2, w, L"Wait between clears", L"Stops repeat clears while memory stays low.", dis, false);
        NumberInput(X1 - 12 - ctrlW, u.gfx.Snap(y + (h - 32) / 2), NUM_COOLDOWN, dis);
        DText(L"min", R(X1 - 12 - unitW - 2, y, unitW + 4, h), TS_BODY, dis ? C(t.disabled_text) : C(t.text_2), TF_VCENTER);
        y += h;
    }
    y = EndGroup(y);

    // ---- What to clear
    y = GroupTitle(y, L"What to clear", false);
    BeginGroup(y, false);
    y += SwitchRow(y, TG_SSD, s.ssdFriendly, SSD_MODE_LABEL, SSD_MODE_HELP, true, false);
    {
        bool ssd = s.ssdFriendly;
        const wchar_t* off = L"Off in SSD-friendly mode.";
        y += SwitchRow(y, TG_WS, s.ops[STEP_WS] && !ssd, L"Working sets",
                       ssd ? off : L"Trims memory held by running apps. They page it back in as needed.", false, ssd);
        y += SwitchRow(y, TG_MOD, s.ops[STEP_MOD] && !ssd, L"Modified page list",
                       ssd ? off : L"Writes changed pages to disk, then frees them.", false, ssd);
    }
    y += SwitchRow(y, TG_P0, s.ops[STEP_P0], L"Priority 0 standby list", L"Drops the lowest-priority cached data first.", false, false);
    y += SwitchRow(y, TG_SB, s.ops[STEP_SB], L"Standby list", L"Drops all cached data. Apps may open a little slower afterwards.", false, false);
    if (!AnyOpEnabled()) {
        const wchar_t* msg = L"Nothing is selected, so clearing is unavailable. Turn on at least one item.";
        float w = cw - 32 - 24;
        float hh = u.gfx.Measure(msg, TS_CAPTION, w, TF_WRAP).h;
        float h = hh + 20;
        if (!u.measuring) {
            RectF r = R(X0 + 1, y, cw - 2, h - 1);
            u.gfx.FillRR(r, 7, C(t.warning_soft));
            u.gfx.Fill(R(r.x, r.y, r.w, r.h / 2), C(t.warning_soft));
            Separator(y);
        }
        DIcon(IC_WARNING, X0 + 16, y + 10, 16, C(t.warning_icon));
        DText(msg, R(X0 + 40, y + 10, w, hh + 2), TS_CAPTION, C(t.warning), TF_WRAP);
        y += h;
    }
    y = EndGroup(y);

    // ---- Exclusions
    y = GroupTitle(y, L"Exclusions", false);
    {
        const wchar_t* help = L"Clearing is skipped while any of these processes is running.";
        float hh = u.gfx.Measure(help, TS_CAPTION, cw, TF_WRAP).h;
        y -= 4;
        DText(help, R(X0, y, cw, hh + 2), TS_CAPTION, C(t.text_3), TF_WRAP);
        y += hh + 8;
    }
    BeginGroup(y, true);
    if (s.exCount) {
        for (int i = 0; i < s.exCount; i++) {
            float ry = y;
            if (i) Separator(ry);
            DIcon(IC_PROCESS, X0 + 16, ry + 12, 16, C(t.text_2));
            float right = X1 - 4 - 28;
            if (IsRunningNow(s.ex[i])) {
                const wchar_t* tag = L"Running now";
                float tw = ceilf(u.gfx.Measure(tag, TS_CAPTION).w) + 16;
                RectF tr = R(right - 8 - tw, ry + 11, tw, 18);
                DFillRR(tr, 9, C(t.warning_soft));
                DStroke(tr, 9, C(t.warning_border), u.gfx.Hair());
                DText(tag, tr, TS_CAPTION, C(t.warning), TF_CENTER | TF_VCENTER);
                right = tr.x;
            }
            DText(s.ex[i], R(X0 + 42, ry, right - 8 - (X0 + 42), 40), TS_BODY, C(t.text), TF_VCENTER | TF_ELLIPSIS);
            IconButton(R(X1 - 4 - 28, ry + 6, 28, 28), MakeId(K_EX_REMOVE, i), IC_REMOVE, 16, false, L"Remove");
            y += 40;
        }
    } else {
        float cy = y + 20;
        DIcon(IC_PROCESS, X0 + cw / 2 - 12, cy, 24, C(t.text_3));
        cy += 24 + 8;
        DText(L"No exclusions yet", R(X0, cy, cw, 20), TS_BODY_STRONG, C(t.text), TF_CENTER);
        cy += 24;
        const wchar_t* msg = L"Add a process, such as a game, to pause clearing while it runs.";
        float w = cw - 32 < 280 ? cw - 32 : 280;
        float hh = u.gfx.Measure(msg, TS_CAPTION, w, TF_WRAP).h;
        DText(msg, R(X0 + (cw - w) / 2, cy, w, hh + 2), TS_CAPTION, C(t.text_3), TF_WRAP | TF_CENTER);
        y = cy + hh + 20;
    }
    {   // Add a process
        Separator(y);
        float ay = y + 12, x = X0 + 16, w = X1 - 12 - x;
        DText(L"Add a process", R(x, ay, w, 20), TS_BODY, C(t.text), 0);
        ay += 26;
        float bw = ButtonWidth(L"Add", IC_PLUS, false, false);
        RectF field = R(x, ay, w - bw - 8, 32);
        bool err = u.exError[0] != 0;
        AddHit(field, MakeId(K_EX_INPUT), 6, false, nullptr, true);
        if (!u.measuring) {
            DFillRR(field, 6, C(t.surface));
            DStroke(field, 6, err ? C(t.danger) : C(t.border_strong), u.gfx.Hair());
            u.exEditRect = R(field.x + 10 + u.ox, field.y + u.oy, field.w - 20, 32);
            float top = u.viewTop, bot = u.viewTop + u.viewH;
            u.exEditVisible = u.exEditRect.y >= top && u.exEditRect.b() <= bot;
            if (GetFocus() == u.exEdit && u.exEdit) DStroke(Inset(field, -3), 9, C(t.focus), 2);
        }
        Button(R(X1 - 12 - bw, ay, bw, 32), MakeId(K_EX_ADD), L"Add", IC_PLUS, BTN_SECONDARY, false, false, nullptr);
        ay += 32 + 6;
        if (err) {
            float hh = u.gfx.Measure(u.exError, TS_CAPTION, w - 18, TF_WRAP).h;
            DIcon(IC_WARNING, x, ay + 2, 12, C(t.danger));
            DText(u.exError, R(x + 18, ay, w - 18, hh + 2), TS_CAPTION, C(t.danger), TF_WRAP);
            ay += hh + 6;
        }
        float pw = ButtonWidth(L"Choose from running processes", IC_SEARCH, true, false);
        float fw = ButtonWidth(L"Browse\x2026", IC_FOLDER, true, false);
        Button(R(x - 10, ay, pw, 28), MakeId(K_PICK_OPEN), L"Choose from running processes", IC_SEARCH, BTN_GHOST, true, false, nullptr);
        // Next to it when there's room, otherwise on its own line.
        if (pw - 10 + 4 + fw <= w) {
            Button(R(x - 10 + pw + 4, ay, fw, 28), MakeId(K_EX_BROWSE), L"Browse\x2026", IC_FOLDER, BTN_GHOST, true, false, L"Choose a program file");
        } else {
            ay += 28 + 2;
            Button(R(x - 10, ay, fw, 28), MakeId(K_EX_BROWSE), L"Browse\x2026", IC_FOLDER, BTN_GHOST, true, false, L"Choose a program file");
        }
        y = ay + 28 + 12;
    }
    y = EndGroup(y);

    // ---- Notifications
    y = GroupTitle(y, L"Notifications", false);
    BeginGroup(y, false);
    y += SwitchRow(y, TG_NCLEAR, s.notifyClear, L"After each clear", L"Shows how much memory was freed.", true, false);
    y += SwitchRow(y, TG_NSKIP, s.notifySkip, L"When a clear is skipped", L"Names the excluded process that blocked it.", false, false);
    y = EndGroup(y);

    // ---- About
    y = GroupTitle(y, L"About", false);
    BeginGroup(y, false);
    {
        wchar_t ver[96];
        Fmt(ver, 96, L"Version %s (%s) \x00B7 %s", APP_VERSION_STR, APP_BITNESS, APP_PUBLISHER);
        float bh = LabelBlock(0, 0, cw - 28, APP_NAME, ver, false, true);
        float h = bh + 20 < 52 ? 52 : bh + 20;
        LabelBlock(X0 + 16, y + (h - bh) / 2, cw - 28, APP_NAME, ver, false, false);
        y += h;
    }
    {
        Separator(y);
        const wchar_t* help = L"Drive writes, SSD wear, performance and warranty.";
        float bw = ButtonWidth(L"View", -1, true, false);
        float w = cw - 16 - 12 - bw - 12;
        float bh = LabelBlock(0, 0, w, L"Disclaimer", help, false, true);
        float h = bh + 20 < 52 ? 52 : bh + 20;
        LabelBlock(X0 + 16, y + (h - bh) / 2, w, L"Disclaimer", help, false, false);
        Button(R(X1 - 12 - bw, u.gfx.Snap(y + (h - 28) / 2), bw, 28), MakeId(K_DISC_VIEW), L"View", -1, BTN_SECONDARY, true, false, nullptr);
        y += h;
    }
    {
        Separator(y);
        const wchar_t* label = g.elevated ? L"Running as administrator" : L"Not running as administrator";
        const wchar_t* help = g.elevated ? L"All four clearing steps are available." : L"Clearing needs elevated rights.";
        float bw = g.elevated ? 0 : ButtonWidth(L"Restart as admin", -1, true, false);
        float w = cw - 16 - 16 - 12 - 12 - (bw ? bw + 12 : 0);
        float bh = LabelBlock(0, 0, w, label, help, false, true);
        float h = bh + 20 < 52 ? 52 : bh + 20;
        DIcon(IC_SHIELD, X0 + 16, y + (h - 16) / 2, 16, g.elevated ? C(t.success) : C(t.warning_icon));
        LabelBlock(X0 + 44, y + (h - bh) / 2, w, label, help, false, false);
        if (!g.elevated) Button(R(X1 - 12 - bw, u.gfx.Snap(y + (h - 28) / 2), bw, 28), MakeId(K_ELEVATE), L"Restart as admin", -1, BTN_SECONDARY, true, false, nullptr);
        y += h;
    }
    y = EndGroup(y);
    y += 8;   // bottom padding 16 (8 already added by the last group)

    u.measuring = saved;
    return y;
}

void DrawSettings(RectF body) {
    const ThemeColors& t = u.tc;
    // Header
    IconButton(R(12, body.y + 4, 32, 32), MakeId(K_BACK), IC_BACK, 16, false, L"Back (Esc)");
    u.gfx.Text(L"Settings", R(12 + 32 + 8, body.y + 4, 200, 32), TS_TITLE, C(t.text), TF_VCENTER);
    u.viewTop = body.y + 44;
    u.viewH = u.H - u.viewTop;

    // Measure, then clamp the scroll position.
    u.contentH = SettingsLayout(u.W, false);
    if (u.scrollAnchor == 1) { u.scroll = gAnchorAuto; u.scrollAnchor = 0; }
    float maxS = u.contentH - u.viewH;
    if (maxS < 0) maxS = 0;
    if (u.scroll > maxS) u.scroll = maxS;
    if (u.scroll < 0) u.scroll = 0;

    float oy = u.viewTop - u.scroll;
    u.gfx.PushClip(R(0, u.viewTop, u.W, u.viewH));
    u.gfx.Translate(0, oy);
    u.oy = oy;
    u.hitClipOn = true;
    u.hitClip = R(0, u.viewTop, u.W, u.viewH);
    SettingsLayout(u.W, true);
    u.hitClipOn = false;
    u.oy = 0;
    u.gfx.Translate(0, -oy);
    u.gfx.PopClip();

    // Divider under the header once content scrolls beneath it.
    if (u.scroll > 0) u.gfx.Fill(R(0, u.viewTop - u.gfx.Hair(), u.W, u.gfx.Hair()), C(t.border));

    // Scrollbar
    if (u.contentH > u.viewH + 1) {
        float track = u.viewH, thumb = track * track / u.contentH;
        if (thumb < 24) thumb = 24;
        float ty = u.viewTop + (u.scroll / (u.contentH - u.viewH)) * (track - thumb);
        int id = MakeId(K_SCROLLBAR);
        AddHit(R(u.W - 16, u.viewTop, 10, u.viewH), id, 0, false, nullptr, false);
        float hv = u.scrollDrag ? 1 : HoverT(id);
        float w = 4 + 2 * hv;
        u.gfx.FillRR(R(u.W - 8 - w, ty + 2, w, thumb - 4), w / 2, Alpha(C(t.text_3), 0.45f + 0.35f * hv));
    }
}

// ---------------------------------------------------------------- picker
static bool Excluded(const wchar_t* n) {
    for (int i = 0; i < g.set.exCount; i++) if (StrIEq(g.set.ex[i], n)) return true;
    return false;
}

void DrawPicker(RectF body) {
    const ThemeColors& t = u.tc;
    float k = EaseOut(AnimT(u.pickerAnimStart, 0.2));
    float scrimK = EaseOut(AnimT(u.pickerAnimStart, 0.15));
    u.gfx.Fill(body, Alpha(C(t.scrim), scrimK));
    AddHit(body, MakeId(K_SCRIM), 0, false, nullptr, false);

    wchar_t filter[128] = L"";
    if (u.pickEdit) GetWindowTextW(u.pickEdit, filter, 128);
    int idx[1024];
    int n = 0;
    for (int i = 0; i < u.procs.count && n < 1024; i++) if (StrIContains(u.procs.items[i], filter)) idx[n++] = i;

    float sw = u.W - 32 < 360 ? u.W - 32 : 360;
    float maxH = body.h - 32;
    float headH = 48, searchH = 40, footH = 49;
    float listH = n ? n * 36.0f : 44.0f;
    float sh = headH + searchH + listH + 8 + footH;
    if (sh > maxH) sh = maxH;
    float viewH = sh - headH - searchH - 8 - footH;
    float sx = u.gfx.Snap((u.W - sw) / 2), sy = u.gfx.Snap(body.y + (body.h - sh) / 2 + 8 * (1 - k));
    RectF sheet = R(sx, sy, sw, sh);

    u.gfx.PushOpacity(k);
    u.gfx.Shadow(sheet, 8, 24, 8, Alpha(C(0x10161CFF), g.lightTheme ? 0.14f : 0.45f));
    u.gfx.FillRR(sheet, 8, C(t.surface));
    u.gfx.StrokeRR(sheet, 8, C(t.border), u.gfx.Hair());
    AddHit(sheet, MakeId(K_BLOCK), 8, false, nullptr, false);

    // Head
    u.gfx.Text(L"Running processes", R(sx + 16, sy + 12, sw - 16 - 44, 28), TS_SUBTITLE, C(t.text), TF_VCENTER);
    IconButton(R(sx + sw - 8 - 28, sy + 12, 28, 28), MakeId(K_PICK_CLOSE), IC_CLOSE, 16, false, L"Close");

    // Filter field
    RectF field = R(sx + 12, sy + headH, sw - 24, 32);
    AddHit(field, MakeId(K_PICK_FILTER), 6, false, nullptr, true);
    u.gfx.FillRR(field, 6, C(t.surface));
    u.gfx.StrokeRR(field, 6, C(t.border_strong), u.gfx.Hair());
    u.gfx.Icon(IC_SEARCH, field.x + 10, field.y + 8, 16, C(t.text_3));
    if (GetFocus() == u.pickEdit && u.pickEdit) u.gfx.StrokeRR(Inset(field, -3), 9, C(t.focus), 2);
    u.pickEditRect = R(field.x + 34, field.y, field.w - 44, 32);
    u.pickEditVisible = k >= 1;

    // List
    float ly = sy + headH + searchH;
    u.pickViewTop = ly;
    u.pickViewH = viewH;
    u.pickContentH = listH;
    float maxS = listH - viewH;
    if (maxS < 0) maxS = 0;
    if (u.pickScroll > maxS) u.pickScroll = maxS;
    u.gfx.PushClip(R(sx, ly, sw, viewH));
    if (!n) {
        wchar_t msg[192];
        Fmt(msg, 192, L"No running process matches \x201C%s\x201D.", filter);
        u.gfx.Text(msg, R(sx + 16, ly + 12, sw - 32, 32), TS_CAPTION, C(t.text_3), TF_WRAP);
    }
    for (int j = 0; j < n; j++) {
        int i = idx[j];
        RectF row = R(sx + 4, ly + j * 36 - u.pickScroll, sw - 8, 36);
        bool added = Excluded(u.procs.items[i]);
        int id = MakeId(K_PICK_ROW, i);
        if (!added) AddFocusAt(id, row);
        if (row.b() > ly && row.y < ly + viewH) {
            RectF hr = row;
            if (hr.y < ly) { hr.h -= ly - hr.y; hr.y = ly; }
            if (hr.b() > ly + viewH) hr.h = ly + viewH - hr.y;
            bool wasCollect = u.collectFocus;
            u.collectFocus = false;
            AddHit(hr, id, 4, added, nullptr, false);
            u.collectFocus = wasCollect;
            // Use the full row for the focus ring.
            if (u.hitCount > 0 && u.hits[u.hitCount - 1].id == id) u.hits[u.hitCount - 1].r = row;
            float hv = added ? 0 : HoverT(id);
            bool down = !added && u.pressed == id && u.hover == id;
            if (down) u.gfx.FillRR(row, 4, C(t.surface_3));
            else if (hv > 0) u.gfx.FillRR(row, 4, Alpha(C(t.surface_2), hv));
            u.gfx.Icon(IC_PROCESS, row.x + 12, row.y + 10, 16, C(t.text_2));
            const wchar_t* meta = added ? L"Added" : L"Add";
            float mw = u.gfx.Measure(meta, TS_CAPTION).w;
            Color mc = added ? C(t.success) : C(t.accent_text);
            u.gfx.Text(meta, R(row.r() - 12 - mw - 2, row.y, mw + 4, 36), TS_CAPTION, mc, TF_VCENTER);
            u.gfx.Icon(added ? IC_CHECK : IC_PLUS, row.r() - 12 - mw - 4 - 12, row.y + 12, 12, mc);
            u.gfx.Text(u.procs.items[i], R(row.x + 38, row.y, row.w - 38 - mw - 40, 36), TS_BODY, C(t.text), TF_VCENTER | TF_ELLIPSIS);
        }
    }
    u.gfx.PopClip();

    // Foot
    float fy = sy + sh - footH;
    u.gfx.Fill(R(sx + 1, fy, sw - 2, u.gfx.Hair()), C(t.border));
    float bw = ButtonWidth(L"Done", -1, true, false);
    Button(R(sx + sw - 12 - bw, fy + 9, bw, 28), MakeId(K_PICK_DONE), L"Done", -1, BTN_SECONDARY, true, false, nullptr);
    u.gfx.PopOpacity();
}

// ---------------------------------------------------------------- dialog
void DrawDialog(RectF body) {
    const ThemeColors& t = u.tc;
    float k = EaseOut(AnimT(u.dialogAnimStart, 0.2));
    float scrimK = EaseOut(AnimT(u.dialogAnimStart, 0.15));
    u.gfx.Fill(body, Alpha(C(t.scrim), scrimK));
    AddHit(body, MakeId(K_DLG_SCRIM), 0, false, nullptr, false);

    const wchar_t *title, *text, *check, *primary, *secondary;
    int icon;
    Color iconColor;
    if (u.dialog == DLG_ELEVATE) {
        title = L"Restart as administrator?";
        text = L"Clearing memory needs administrator rights. Without them, Clear Memory can only show memory usage.";
        check = L"Don\x2019t ask again";
        primary = L"Restart as admin";
        secondary = L"Not now";
        icon = IC_SHIELD;
        iconColor = C(t.warning_icon);
    } else {
        title = L"Close Clear Memory?";
        text = L"Keep it running in the notification area so automatic clearing continues, or exit completely.";
        check = L"Remember my choice";
        primary = L"Minimize to tray";
        secondary = L"Exit";
        icon = IC_INFO;
        iconColor = C(t.accent);
    }

    float sw = u.W - 32 < 360 ? u.W - 32 : 360;
    float inner = sw - 32;
    float textW = inner - 20 - 12;
    float th = u.gfx.Measure(title, TS_SUBTITLE, textW, TF_WRAP).h;
    float bh = u.gfx.Measure(text, TS_BODY, textW, TF_WRAP).h;
    float sh = 16 + th + 6 + bh + 16 + 24 + 16 + 1 + 12 + 28 + 12;
    float sx = u.gfx.Snap((u.W - sw) / 2), sy = u.gfx.Snap(body.y + (body.h - sh) / 2 + 8 * (1 - k));
    RectF sheet = R(sx, sy, sw, sh);

    u.gfx.PushOpacity(k);
    u.gfx.Shadow(sheet, 8, 24, 8, Alpha(C(0x10161CFF), g.lightTheme ? 0.14f : 0.45f));
    u.gfx.FillRR(sheet, 8, C(t.surface));
    u.gfx.StrokeRR(sheet, 8, C(t.border), u.gfx.Hair());
    AddHit(sheet, MakeId(K_BLOCK), 8, false, nullptr, false);

    float x = sx + 16, y = sy + 16;
    u.gfx.Icon(icon, x, y + 1, 20, iconColor);
    float tx = x + 20 + 12;
    u.gfx.Text(title, R(tx, y, textW, th + 2), TS_SUBTITLE, C(t.text), TF_WRAP);
    y += th + 6;
    u.gfx.Text(text, R(tx, y, textW, bh + 2), TS_BODY, C(t.text_2), TF_WRAP);
    y += bh + 16;

    // Checkbox
    {
        Checkbox(tx, y, MakeId(K_DLG_CHECK), check, u.dialogCheck);
        y += 24 + 16;
    }

    // Footer buttons
    u.gfx.Fill(R(sx + 1, y, sw - 2, u.gfx.Hair()), C(t.border));
    y += 1 + 12;
    float pw = ButtonWidth(primary, -1, false, false);
    float qw = ButtonWidth(secondary, -1, false, false);
    float bx = sx + sw - 16 - pw;
    // Visual order: secondary then primary; focus order: primary first.
    Button(R(bx, y - 2, pw, 32), MakeId(K_DLG_PRIMARY), primary, -1, BTN_PRIMARY, false, false, nullptr);
    Button(R(bx - 8 - qw, y - 2, qw, 32), MakeId(K_DLG_SECONDARY), secondary, -1, BTN_SECONDARY, false, false, nullptr);
    u.gfx.PopOpacity();
}

// ---------------------------------------------------------------- disclaimer (shown at every start)
// Lays out the text and the SSD-friendly switch; returns the content height.
static float DisclaimerContent(float x0, float y0, float cw) {
    const ThemeColors& t = u.tc;
    const int n = (int)(sizeof(kDisclaimer) / sizeof(kDisclaimer[0]));
    float y = y0;
    for (int i = 0; i < n; i++) {
        DText(kDisclaimer[i].heading, R(x0, y, cw, 20), TS_BODY_STRONG, C(t.text), 0);
        y += 24;
        float th = u.gfx.Measure(kDisclaimer[i].text, TS_BODY, cw, TF_WRAP).h;
        DText(kDisclaimer[i].text, R(x0, y, cw, th + 2), TS_BODY, C(t.text_2), TF_WRAP);
        y += th + 12;
        if (i == 1) {
            // SSD-friendly mode, right under "SSD wear"
            float tw = cw - 16 - SwitchWidth() - 12 - 12;
            float hh = u.gfx.Measure(SSD_MODE_HELP, TS_CAPTION, tw, TF_WRAP).h;
            float rh = 20 + hh + 24;
            RectF row = R(x0, y, cw, rh);
            DFillRR(row, 8, C(t.surface));
            DStroke(row, 8, C(t.border), u.gfx.Hair());
            DText(SSD_MODE_LABEL, R(x0 + 16, y + 12, tw, 20), TS_BODY_STRONG, C(t.text), 0);
            DText(SSD_MODE_HELP, R(x0 + 16, y + 32, tw, hh + 2), TS_CAPTION, C(t.text_3), TF_WRAP);
            Switch(x0 + cw - 12, y + rh / 2, TG_SSD, g.set.ssdFriendly, false);
            y += rh + 12;
        }
        y += 8;
    }
    const wchar_t* accept = g.agreed ? DISCLAIMER_ACCEPTED : DISCLAIMER_ACCEPT;
    float ah = u.gfx.Measure(accept, TS_CAPTION, cw, TF_WRAP).h;
    DText(accept, R(x0, y, cw, ah + 2), TS_CAPTION, C(t.text_3), TF_WRAP);
    y += ah + 16;
    return y - y0;
}

void DrawDisclaimer(RectF body) {
    const ThemeColors& t = u.tc;
    const float footH = 56;
    float x0 = 16, cw = u.W - 32;

    // Header
    u.gfx.Icon(IC_INFO, x0, body.y + 10, 20, C(t.accent));
    u.gfx.Text(DISCLAIMER_TITLE, R(x0 + 28, body.y + 4, cw - 28, 32), TS_TITLE, C(t.text), TF_VCENTER);
    u.discViewTop = body.y + 48;
    u.discViewH = u.H - footH - u.discViewTop;

    // Measure, clamp the scroll position, then draw.
    bool saved = u.measuring;
    u.measuring = true;
    u.discContentH = DisclaimerContent(x0, 0, cw);
    u.measuring = saved;
    float maxS = u.discContentH - u.discViewH;
    if (maxS < 0) maxS = 0;
    if (u.discScroll > maxS) u.discScroll = maxS;

    u.gfx.PushClip(R(0, u.discViewTop, u.W, u.discViewH));
    u.gfx.Translate(0, -u.discScroll);
    u.oy = -u.discScroll;
    u.hitClipOn = true;
    u.hitClip = R(0, u.discViewTop, u.W, u.discViewH);
    DisclaimerContent(x0, u.discViewTop, cw);
    u.hitClipOn = false;
    u.oy = 0;
    u.gfx.Translate(0, u.discScroll);
    u.gfx.PopClip();
    if (u.discScroll > 0) u.gfx.Fill(R(0, u.discViewTop - u.gfx.Hair(), u.W, u.gfx.Hair()), C(t.border));
    if (maxS > 0) {
        float track = u.discViewH, thumb = track * track / u.discContentH;
        if (thumb < 24) thumb = 24;
        float ty = u.discViewTop + (u.discScroll / maxS) * (track - thumb);
        u.gfx.FillRR(R(u.W - 10, ty + 2, 4, thumb - 4), 2, Alpha(C(t.text_3), 0.45f));
    }

    // Footer with the two choices
    float fy = u.H - footH;
    u.gfx.Fill(R(0, fy, u.W, footH), C(t.bg));
    u.gfx.Fill(R(0, fy, u.W, u.gfx.Hair()), C(t.border));
    float by0 = u.gfx.Snap(fy + (footH - 32) / 2);
    if (g.agreed) {
        // Opened again from Settings > About
        float cwid = ButtonWidth(L"Close", -1, false, false);
        if (cwid < 96) cwid = 96;
        Button(R(u.W - 16 - cwid, by0, cwid, 32), MakeId(K_DISC_CLOSE), L"Close", -1, BTN_PRIMARY, false, false, L"Back to Settings (Esc)");
        return;
    }
    float aw = ButtonWidth(L"I agree", -1, false, false), ew = ButtonWidth(L"Exit", -1, false, false);
    if (aw < 96) aw = 96;
    if (ew < 80) ew = 80;
    float by = u.gfx.Snap(fy + (footH - 32) / 2);
    Button(R(u.W - 16 - aw, by, aw, 32), MakeId(K_DISC_AGREE), L"I agree", -1, BTN_PRIMARY, false, false, nullptr);
    Button(R(u.W - 16 - aw - 8 - ew, by, ew, 32), MakeId(K_DISC_EXIT), L"Exit", -1, BTN_SECONDARY, false, false, nullptr);
}
