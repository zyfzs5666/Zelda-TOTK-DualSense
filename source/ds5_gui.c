#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <stddef.h>

#include "ds5_controller.h"
#include "ds5_engine.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define APP_CLASS L"TotKDualSenseHapticsWindow"
#define APP_TITLE TR(L"TotK DualSense 高级触觉控制台", L"TotK DualSense Haptics")
#define WINDOW_W 1240
#define WINDOW_H 800
#define SIDEBAR_W 224
#define STATUS_H 34
#define HIT_MAX 256

enum {
    PAGE_DEVICE = 0,
    PAGE_VIBRATION,
    PAGE_WEAPONS,
    PAGE_SHOCK,
    PAGE_CHARGE,
    PAGE_EVENTS,
    PAGE_TRIGGERS,
    PAGE_CONFIG,
    PAGE_COUNT
};

enum {
    HIT_NONE = 0,
    HIT_NAV,
    HIT_BUTTON,
    HIT_EVENT_TOGGLE,
    HIT_SLIDER,
    HIT_RAIN_SHELTER,
    HIT_RAIN_UNDERWATER,
    HIT_TRIGGER_ENABLE,
    HIT_TRIGGER_MODE,
    HIT_CONFIG_SWITCH
};

enum {
    CMD_TEST_LEFT = 1,
    CMD_TEST_RIGHT,
    CMD_LINK_SIDES,
    CMD_TEST_RAIN,
    CMD_TRIGGER_TEST_L2,
    CMD_TRIGGER_TEST_R2,
    CMD_TRIGGER_TEST_BOTH,
    CMD_TRIGGER_RESET,
    CMD_SAVE,
    CMD_LOAD,
    CMD_DEFAULTS,
    CMD_ADVANCED,
    CMD_SECTION_RESET,
    CMD_IMPORT,
    CMD_EXPORT,
    CMD_SHOCK_SMALL,
    CMD_SHOCK_LARGE,
    CMD_CHARGE_FIRST,
    CMD_CHARGE_FULL,
    CMD_EVENT_VIEW,
    CMD_FOOTSTEP_GROUND_TEST,
    CMD_FOOT_SETTINGS,
    CMD_MENU_SETTINGS,
    CMD_MENU_PREVIEW_BASE = 60,
    CMD_WEAPON_BASE = 100,
    CMD_EVENT_RESET_BASE = 200,
    CMD_EVENT_PREVIEW_BASE = 1000
};

enum {
    SL_MASTER = 1,
    SL_RAIN_LEVEL = 1,
    SL_TRIGGER_FORCE,
    SL_TRIGGER_START,
    SL_TRIGGER_CURVE,
    SL_BOW_INITIAL,
    SL_BOW_MIDDLE,
    SL_BOW_END,
    SL_BOW_MAX,
    SL_BOW_TENSION_STRENGTH,
    SL_BOW_TENSION_MS,
    SL_CONFIG_PERCENT,
    SL_CONFIG_UNIT
};

typedef struct {
    RECT rect;
    int kind;
    int command;
    int index;
    int side;
    int slider;
    float min_value;
    float max_value;
} Hit;

typedef struct {
    HINSTANCE instance;
    HWND window;
    DS5Controller *controller;
    DS5Config config;
    DS5GameContext context;
    DS5Status status;
    int page;
    int event_scroll;
    int active_slider;
    Hit drag;
    int weapon_page;
    int events_advanced;
    int events_page;
    int advanced;
    int link_sides;
    int dirty;
    uint64_t save_at;
    RECT event_clip;
    Hit hits[HIT_MAX];
    int hit_count;
    HFONT font_title;
    HFONT font_h1;
    HFONT font_h2;
    HFONT font_body;
    HFONT font_small;
    HFONT font_tiny;
    wchar_t toast[160];
    uint64_t toast_until;
    int last_connected;
} App;

static App g;

static const wchar_t *page_names[PAGE_COUNT];
static const wchar_t *page_descriptions[PAGE_COUNT];
static int chinese;
#define TR(zh, en) (chinese ? (zh) : (en))

static void init_language(void)
{
    wchar_t language[8];
    DWORD length = GetEnvironmentVariableW(L"TOTK_DS5_LANG", language, 8);
    chinese = length == 2 && wcscmp(language, L"zh") == 0;
    if (!length)
        chinese = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
    const wchar_t *names[PAGE_COUNT] = {
    TR(L"概览", L"Overview"), TR(L"全局与高级", L"Global and advanced"), TR(L"武器与连招", L"Weapons and combos"), TR(L"砸地冲击", L"Ground impacts"), TR(L"蓄力与蓝光", L"Charge feedback"),
    TR(L"其他游戏触觉", L"Game events"), TR(L"自适应扳机", L"Adaptive triggers"), TR(L"配置管理", L"Profiles")
};

    const wchar_t *descriptions[PAGE_COUNT] = {
    TR(L"设备、输出与全局强度", L"Device, output and overall intensity"),
    TR(L"左右增益、质感和输出保护", L"Left and right gain, texture and output limits"),
    TR(L"单手、双手、长柄和连招的实时轨迹反馈", L"Motion feedback for one-handed weapons, two-handed weapons, spears and combos"),
    TR(L"主冲击随估算规模变化，尾波表现向外扩散", L"Tune impact strength and the spreading tail"),
    TR(L"分别调整两次蓝光、持续蓄力和释放动作", L"Tune the two charge cues, sustained charge and release"),
    TR(L"各事件强度与预览", L"Tune and preview event feedback"),
    TR(L"L2 举盾、R2 拉弓与绷弦", L"L2 shield, R2 draw resistance and bowstring feedback"),
    TR(L"自动保存，支持备份和导入", L"Automatic saving, backup and import")
    };
    for (int i = 0; i < PAGE_COUNT; ++i) {
        page_names[i] = names[i];
        page_descriptions[i] = descriptions[i];
    }
}

static uint64_t app_now_us(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    if (!freq.QuadPart)
        QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    return (uint64_t)((long double)now.QuadPart * 1000000.0L /
                      (long double)freq.QuadPart);
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void text(HDC dc, HFONT font, COLORREF color, int x, int y, int w, int h,
                 const wchar_t *value, UINT flags)
{
    SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    RECT r = {x, y, x + w, y + h};
    DrawTextW(dc, value, -1, &r, flags | DT_NOPREFIX);
}

static void text_center(HDC dc, HFONT font, COLORREF color, const RECT *r,
                        const wchar_t *value)
{
    text(dc, font, color, r->left, r->top, r->right - r->left,
         r->bottom - r->top, value, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void fill_round(HDC dc, RECT r, int radius, COLORREF fill, COLORREF border,
                       int width)
{
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, width, border);
    HGDIOBJ old_brush = SelectObject(dc, brush);
    HGDIOBJ old_pen = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(brush);
    DeleteObject(pen);
}

static void fill_rect(HDC dc, RECT r, COLORREF color)
{
    HBRUSH b = CreateSolidBrush(color);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static void add_hit(RECT rect, int kind, int command, int index, int side,
                    int slider, float lo, float hi)
{
    if (g.hit_count >= HIT_MAX)
        return;
    Hit *h = &g.hits[g.hit_count++];
    h->rect = rect;
    h->kind = kind;
    h->command = command;
    h->index = index;
    h->side = side;
    h->slider = slider;
    h->min_value = lo;
    h->max_value = hi;
}

static int point_in(RECT r, int x, int y)
{
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

static void button(HDC dc, RECT r, const wchar_t *label, int command, int primary,
                   int enabled)
{
    COLORREF fill = primary ? RGB(31, 139, 158) : RGB(32, 43, 56);
    COLORREF border = primary ? RGB(67, 210, 224) : RGB(54, 69, 84);
    COLORREF color = enabled ? RGB(235, 245, 248) : RGB(100, 115, 128);
    if (!enabled)
        fill = RGB(25, 34, 43), border = RGB(40, 52, 64);
    fill_round(dc, r, 10, fill, border, 1);
    text_center(dc, g.font_small, color, &r, label);
    if (enabled)
        add_hit(r, HIT_BUTTON, command, 0, 0, 0, 0, 0);
}

static void toggle(HDC dc, int x, int y, int on, int kind, int command, int index,
                   int side)
{
    RECT r = {x, y, x + 42, y + 23};
    COLORREF fill = on ? RGB(41, 177, 155) : RGB(51, 63, 76);
    fill_round(dc, r, 22, fill, fill, 1);
    int thumb = on ? x + 21 : x + 3;
    HBRUSH b = CreateSolidBrush(RGB(241, 248, 249));
    HGDIOBJ old = SelectObject(dc, b);
    Ellipse(dc, thumb, y + 3, thumb + 17, y + 20);
    SelectObject(dc, old);
    DeleteObject(b);
    add_hit(r, kind, command, index, side, 0, 0, 0);
}

static void slider(HDC dc, RECT r, const wchar_t *label, float value, float lo,
                   float hi, int slider_kind, int index, int side,
                   const wchar_t *suffix)
{
    float t = hi > lo ? (value - lo) / (hi - lo) : 0;
    t = clampf(t, 0, 1);
    wchar_t shown[64];
    if (!suffix)
        suffix = L"";
    swprintf(shown, 64, lo == 0.1f ? L"%.2f%s" : L"%.0f%s", value, suffix);
    text(dc, g.font_small, RGB(177, 193, 205), r.left, r.top, r.right - r.left - 80,
         20, label, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    text(dc, g.font_small, RGB(91, 213, 218), r.right - 80, r.top, 80, 20,
         shown, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    RECT track = {r.left, r.top + 27, r.right, r.top + 33};
    fill_round(dc, track, 6, RGB(42, 54, 67), RGB(42, 54, 67), 1);
    RECT active = track;
    active.right = track.left + (int)((track.right - track.left) * t);
    if (active.right > active.left + 2)
        fill_round(dc, active, 6, RGB(38, 168, 181), RGB(38, 168, 181), 1);
    int tx = track.left + (int)((track.right - track.left) * t);
    HBRUSH b = CreateSolidBrush(RGB(218, 249, 250));
    HGDIOBJ old = SelectObject(dc, b);
    Ellipse(dc, tx - 6, track.top - 3, tx + 6, track.bottom + 3);
    SelectObject(dc, old);
    DeleteObject(b);
    RECT hit = {r.left - 5, r.top, r.right + 5, r.top + 38};
    add_hit(hit, HIT_SLIDER, 0, index, side, slider_kind, lo, hi);
}

static void card(HDC dc, int x, int y, int w, int h)
{
    RECT r = {x, y, x + w, y + h};
    fill_round(dc, r, 16, RGB(19, 27, 36), RGB(33, 46, 59), 1);
}

static void title_line(HDC dc, int x, int y, int w, const wchar_t *title,
                       const wchar_t *subtitle)
{
    text(dc, g.font_h1, RGB(231, 242, 246), x, y, w, 34, title,
         DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    text(dc, g.font_small, RGB(116, 137, 151), x, y + 35, w, 24, subtitle,
         DT_LEFT | DT_TOP | DT_SINGLELINE);
}

static void section_title(HDC dc, int x, int y, const wchar_t *title)
{
    text(dc, g.font_h2, RGB(211, 229, 234), x, y, 500, 28, title,
         DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

static void status_dot(HDC dc, int x, int y, int connected)
{
    HBRUSH b = CreateSolidBrush(connected ? RGB(54, 207, 148) : RGB(238, 94, 94));
    HGDIOBJ old = SelectObject(dc, b);
    Ellipse(dc, x, y, x + 9, y + 9);
    SelectObject(dc, old);
    DeleteObject(b);
}

static void draw_sidebar(HDC dc, int h)
{
    RECT bg = {0, 0, SIDEBAR_W, h};
    fill_rect(dc, bg, RGB(14, 19, 26));
    RECT logo = {24, 24, 62, 62};
    fill_round(dc, logo, 13, RGB(28, 157, 174), RGB(48, 194, 208), 1);
    text_center(dc, g.font_h2, RGB(246, 252, 253), &logo, L"D5");
    text(dc, g.font_h2, RGB(225, 242, 246), 74, 24, 128, 24, L"TotK Haptics",
         DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    text(dc, g.font_tiny, RGB(128, 148, 161), 74, 48, 138, 20, TR(L"DualSense 触觉", L"DualSense haptics"),
         DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    for (int i = 0; i < PAGE_COUNT; i++) {
        RECT r = {14, 92 + i * 42, SIDEBAR_W - 14, 130 + i * 42};
        if (i == g.page)
            fill_round(dc, r, 12, RGB(27, 46, 58), RGB(34, 74, 83), 1);
        if (i == g.page) {
            RECT bar = {14, r.top + 10, 18, r.bottom - 10};
            fill_round(dc, bar, 3, RGB(55, 210, 219), RGB(55, 210, 219), 1);
        }
        text(dc, g.font_body, i == g.page ? RGB(230, 250, 252) : RGB(145, 164, 176),
             38, r.top, SIDEBAR_W - 54, 44, page_names[i],
             DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        add_hit(r, HIT_NAV, i, 0, 0, 0, 0, 0);
    }

    RECT device = {18, h - 110, SIDEBAR_W - 18, h - 26};
    fill_round(dc, device, 13, RGB(21, 29, 38), RGB(38, 51, 63), 1);
    status_dot(dc, device.left + 14, device.top + 17, g.status.connected);
    text(dc, g.font_small,
         g.status.connected ? RGB(190, 230, 218) : RGB(225, 154, 154),
         device.left + 31, device.top + 10, device.right - device.left - 40, 22,
         g.status.connected ? TR(L"DualSense 已连接", L"DualSense connected") : TR(L"等待 DualSense", L"Waiting for DualSense"),
         DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    text(dc, g.font_tiny, RGB(101, 124, 139), device.left + 14, device.top + 36,
         device.right - device.left - 28, 18,
         !g.status.connected ? TR(L"请使用 USB 有线连接", L"Connect with a USB cable") :
         g.status.pcm_output ? L"USB · 48 kHz PCM" :
         g.status.usb ? TR(L"USB · HID 兼容", L"USB · HID fallback") : TR(L"蓝牙 · 兼容输出", L"Bluetooth · HID"),
         DT_LEFT | DT_TOP | DT_SINGLELINE);
    if (g.status.connected) {
        DS5Battery battery = g.status.battery;
        wchar_t label[32];
        wcscpy(label, TR(L"电量未知", L"Battery unavailable"));
        if (battery.state != DS5_BATTERY_UNKNOWN) {
            const wchar_t *charging = battery.state == DS5_BATTERY_CHARGING ? TR(L" · 充电中", L" · Charging") :
                                      battery.state == DS5_BATTERY_FULL ? TR(L" · 已充满", L" · Full") : L"";
            swprintf(label, sizeof label / sizeof *label, TR(L"电量 %u%%%ls", L"Battery %u%%%ls"),
                     (unsigned)battery.percent, charging);
        }
        text(dc, g.font_small, RGB(168, 192, 202), device.left + 14, device.top + 55,
             device.right - device.left - 28, 20, label, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
}

static void draw_header(HDC dc, int w)
{
    title_line(dc, SIDEBAR_W + 32, 24, w - SIDEBAR_W - 64,
               page_names[g.page], page_descriptions[g.page]);
    RECT pill = {w - 210, 29, w - 32, 63};
    fill_round(dc, pill, 17,
               g.status.connected ? RGB(20, 44, 42) : RGB(45, 28, 32),
               g.status.connected ? RGB(37, 85, 77) : RGB(82, 48, 53), 1);
    status_dot(dc, pill.left + 14, pill.top + 13, g.status.connected);
    text(dc, g.font_small,
         g.status.connected ? RGB(161, 233, 211) : RGB(239, 175, 177),
         pill.left + 31, pill.top, pill.right - pill.left - 42, 34,
         g.status.connected ? TR(L"硬件在线", L"Controller online") : TR(L"硬件离线", L"Controller offline"),
         DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

#define SETTING(member) ((int)offsetof(DS5Config, member))

static void config_slider(HDC dc, int x, int y, int w, const wchar_t *label,
                          int offset, float lo, float hi, const wchar_t *unit)
{
    float value = *(float *)((char *)&g.config + offset);
    int percent = !wcscmp(unit, L"%");
    slider(dc, (RECT){x, y, x+w, y+36}, label, value * (percent ? 100.0f : 1.0f),
           lo, hi, percent ? SL_CONFIG_PERCENT : SL_CONFIG_UNIT, offset, 0, unit);
}

static void section_controls(HDC dc, int x, int y, int w, const wchar_t *name,
                             int offset, int enabled)
{
    section_title(dc, x+24, y+19, name);
    if (offset >= 0) {
        toggle(dc, x+w-204, y+21, enabled, HIT_CONFIG_SWITCH, 0, offset, 0);
    }
    button(dc, (RECT){x+w-144,y+15,x+w-22,y+50}, TR(L"恢复本页默认", L"Reset page"),
           CMD_SECTION_RESET, 0, 1);
}

static void draw_device_page(HDC dc, int x, int y, int w, int h)
{
    (void)h;
    card(dc, x, y, w, 185);
    section_title(dc, x+25, y+18, L"DualSense");
    const wchar_t *connection = !g.status.connected ? TR(L"等待手柄连接", L"Waiting for controller") :
        g.status.usb ? TR(L"USB 有线", L"USB wired") : TR(L"蓝牙或兼容连接", L"Bluetooth or other");
    const wchar_t *output = !g.status.connected ? TR(L"PCM 未就绪", L"PCM unavailable") :
        g.status.pcm_output ? TR(L"PCM 就绪 · 48 kHz / 4 声道", L"PCM ready · 48 kHz / 4 channels") : TR(L"HID 兼容 · PCM 未就绪", L"HID fallback · PCM unavailable");
    wchar_t line[256];
    swprintf(line, 256, L"%ls    ·    %ls", connection, output);
    text(dc, g.font_body, RGB(199, 224, 228), x+25, y+62, w-50, 24, line, DT_SINGLELINE);
    const wchar_t *engine = ds5_controller_is_external(g.controller) ?
        TR(L"游戏桥接运行中", L"Game bridge active") : TR(L"独立控制台", L"Standalone panel");
    text(dc, g.font_small, RGB(132, 157, 172), x+25, y+96, w-50, 24, engine, DT_SINGLELINE);
    int inner = (w-74)/2;
    for (unsigned i = 0; i < 2; ++i) {
        int xx = x + 25 + (int)i * (inner+24);
        unsigned peak = i ? g.status.right_output : g.status.left_output;
        swprintf(line, 256, TR(L"%ls握把    %u%%", L"%ls grip    %u%%"), i ? TR(L"右", L"Right") : TR(L"左", L"Left"), (peak * 100 + 127)/255);
        text(dc, g.font_small, RGB(168, 192, 202), xx, y+131, inner, 22, line, DT_SINGLELINE);
        fill_rect(dc, (RECT){xx,y+158,xx+inner,y+164}, RGB(42,54,67));
        if (peak)
            fill_rect(dc, (RECT){xx,y+158,xx+inner*(int)peak/255,y+164}, RGB(56,192,182));
    }
    card(dc, x, y+205, w, 111);
    config_slider(dc, x+25, y+237, w-50, TR(L"全局强度", L"Master intensity"), SETTING(master), 0, 200, L"%");
    button(dc, (RECT){x+24,y+340,x+145,y+377}, TR(L"测试左握把", L"Test left grip"), CMD_TEST_LEFT, 0, g.status.connected);
    button(dc, (RECT){x+157,y+340,x+278,y+377}, TR(L"测试右握把", L"Test right grip"), CMD_TEST_RIGHT, 0, g.status.connected);
}

static void draw_vibration_page(HDC dc, int x, int y, int w, int h)
{
    (void)h;
    card(dc, x, y, w, g.advanced ? 526 : 276);
    section_controls(dc,x,y,w,TR(L"全局输出", L"Global output"),-1,0);
    int span=(w-74)/2;
    config_slider(dc,x+25,y+76,w-50,TR(L"全局强度", L"Master intensity"),SETTING(master),0,200,L"%");
    config_slider(dc,x+25,y+135,span,TR(L"左握把增益", L"Left grip gain"),SETTING(left_gain),0,200,L"%");
    config_slider(dc,x+49+span,y+135,span,TR(L"右握把增益", L"Right grip gain"),SETTING(right_gain),0,200,L"%");
    button(dc,(RECT){x+25,y+197,x+180,y+233},g.link_sides?TR(L"左右联动 · 开", L"Link grips · On"):TR(L"左右联动 · 关", L"Link grips · Off"),
           CMD_LINK_SIDES,0,1);
    button(dc,(RECT){x+w-178,y+197,x+w-25,y+233},g.advanced?TR(L"收起高级设置", L"Hide advanced"):TR(L"展开高级设置", L"Show advanced"),
           CMD_ADVANCED,0,1);
    if (!g.advanced) return;
    config_slider(dc,x+25,y+267,span,TR(L"PCM 输出上限", L"PCM ceiling"),SETTING(pcm_limit),15,100,L"%");
    config_slider(dc,x+49+span,y+267,span,TR(L"持续反馈上限", L"Sustained output limit"),SETTING(max_sustain),30,100,L"%");
    config_slider(dc,x+25,y+326,span,TR(L"PCM 全局音色频率", L"PCM texture frequency"),SETTING(pcm_tone),70,130,L"%");
    config_slider(dc,x+49+span,y+326,span,TR(L"动态攻击灵敏度", L"Attack sensitivity"),SETTING(pcm_motion_scale),50,150,L"%");
    config_slider(dc,x+25,y+385,span,TR(L"HID 兼容平滑", L"HID smoothing"),SETTING(smoothing_ms),2,40,L" ms");
    text(dc,g.font_small,RGB(132,157,172),x+25,y+447,w-50,49,
         TR(L"全局、单项和左右增益相乘后进入输出保护。PCM 上限作用于混合后的最终波形。", L"Master, event and grip gains are applied before limiting the mixed PCM signal."),DT_WORDBREAK);
}

static void draw_weapons_page(HDC dc, int x, int y, int w)
{
    const wchar_t *names[] = {TR(L"单手武器", L"One-handed"),TR(L"双手武器", L"Two-handed"),TR(L"长柄武器", L"Spears"),TR(L"连续攻击", L"Combos"),TR(L"攻击方向", L"Direction")};
    for (int i=0;i<5;++i) {
        int xx = x+(w*i)/5;
        button(dc,(RECT){xx,y,x+(w*(i+1))/5-8,y+37},names[i],CMD_WEAPON_BASE+i,i==g.weapon_page,1);
    }
    y+=57;
    card(dc,x,y,w,320);
    int type=g.weapon_page;
    int off=SETTING(motion)+type*(int)sizeof(DS5MotionSetting);
    int enabled=type<3 ? g.config.motion[type].enabled : g.config.combo_enabled;
    section_controls(dc,x,y,w,names[type],type<3 ? off : type==3 ? SETTING(combo_enabled) : -1,enabled);
    int span=(w-74)/2;
    if (type<3) {
        config_slider(dc,x+25,y+76,span,TR(L"动作强度", L"Motion intensity"),off+offsetof(DS5MotionSetting,gain),0,200,L"%");
        config_slider(dc,x+49+span,y+76,span,TR(L"响应灵敏度", L"Sensitivity"),off+offsetof(DS5MotionSetting,response),50,170,L"%");
        config_slider(dc,x+25,y+140,span,TR(L"波形频率", L"Wave frequency"),off+offsetof(DS5MotionSetting,frequency),65,135,L"%");
        config_slider(dc,x+49+span,y+140,span,TR(L"收招衰减", L"Final decay"),off+offsetof(DS5MotionSetting,release_ms),2,36,L" ms");
        config_slider(dc,x+25,y+204,span,TR(L"挥动质感 · 三类共用", L"Swing texture · All weapons"),SETTING(events[DS5_EVENT_ATTACK_SWING].texture),0,100,L"%");
    } else if (type==3) {
        config_slider(dc,x+25,y+76,w-50,TR(L"第二击起的连招强度", L"Combo intensity from the second hit"),SETTING(combo_gain),0,200,L"%");
    } else {
        config_slider(dc,x+25,y+76,w-50,TR(L"方向分离度", L"Directional separation"),SETTING(direction),0,150,L"%");
        text(dc,g.font_small,RGB(132,157,172),x+25,y+133,w-50,48,
             TR(L"0% 时左右等强。增加分离度会更突出武器轨迹带来的左右变化。", L"At 0%, both grips are equal. Increase separation to emphasize weapon direction."),DT_WORDBREAK);
    }
    text(dc,g.font_small,RGB(132,157,172),x+25,y+267,w-50,45,
         TR(L"实时应用。出手时机继续跟随动画和武器轨迹。", L"Changes apply immediately. Timing follows animation and weapon motion."),DT_WORDBREAK);
}

static void draw_shock_page(HDC dc, int x, int y, int w)
{
    card(dc,x,y,w,400);
    section_controls(dc,x,y,w,TR(L"砸地冲击波", L"Ground impact"),SETTING(shock.enabled),g.config.shock.enabled);
    int span=(w-74)/2;
    config_slider(dc,x+25,y+76,span,TR(L"主冲击强度", L"Impact intensity"),SETTING(shock.gain),0,250,L"%");
    config_slider(dc,x+49+span,y+76,span,TR(L"砸地整体增益", L"Ground impact gain"),SETTING(shock.master),0,200,L"%");
    config_slider(dc,x+25,y+136,span,TR(L"规模响应", L"Impact size response"),SETTING(shock.size_response),0,200,L"%");
    config_slider(dc,x+49+span,y+136,span,TR(L"左右扩散感", L"Stereo spread"),SETTING(shock.spread),0,100,L"%");
    config_slider(dc,x+25,y+196,span,TR(L"衰减时长倍率", L"Decay duration scale"),SETTING(shock.duration),50,150,L"%");
    bool can_test=g.status.pcm_output && g.config.shock.enabled;
    button(dc,(RECT){x+25,y+266,x+169,y+303},TR(L"试触小冲击波", L"Test small impact"),CMD_SHOCK_SMALL,0,can_test);
    button(dc,(RECT){x+182,y+266,x+326,y+303},TR(L"试触大冲击波", L"Test large impact"),CMD_SHOCK_LARGE,0,can_test);
    text(dc,g.font_small,RGB(132,157,172),x+25,y+323,w-50,57,
         TR(L"下一次砸地生效。规模依据武器轨迹和落差估算。规模响应为 0 时，仍保留不同落地力度。", L"Applies on the next impact. Weapon motion and fall height still affect impact force at 0%."),
         DT_WORDBREAK);
}

static void draw_charge_page(HDC dc, int x, int y, int w)
{
    card(dc,x,y,w,530);
    section_controls(dc,x,y,w,TR(L"蓄力提示和释放", L"Charge cues and release"),SETTING(charge.enabled),g.config.charge.enabled);
    int span=(w-74)/2, right=x+49+span;
    config_slider(dc,x+25,y+71,span,TR(L"第一次蓝光强度", L"First cue intensity"),SETTING(charge.first),0,85,L"%");
    config_slider(dc,right,y+71,span,TR(L"第二次蓝光强度", L"Second cue intensity"),SETTING(charge.full),0,120,L"%");
    config_slider(dc,x+25,y+129,span,TR(L"第一次时长", L"First cue duration"),SETTING(charge.first_ms),25,120,L" ms");
    config_slider(dc,right,y+129,span,TR(L"第二次时长", L"Second cue duration"),SETTING(charge.full_ms),25,150,L" ms");
    config_slider(dc,x+25,y+187,span,TR(L"第一次频率", L"First cue frequency"),SETTING(charge.first_hz),70,185,L" Hz");
    config_slider(dc,right,y+187,span,TR(L"第二次频率", L"Second cue frequency"),SETTING(charge.full_hz),70,200,L" Hz");
    config_slider(dc,x+25,y+245,span,TR(L"两次蓝光整体增益", L"Charge cue gain"),SETTING(charge.gain),0,200,L"%");
    config_slider(dc,right,y+245,span,TR(L"蓄力持续强度", L"Sustained charge"),SETTING(charge.hold),0,200,L"%");
    config_slider(dc,x+25,y+303,span,TR(L"满蓄持续强度", L"Sustained full charge"),SETTING(charge.max_hold),0,200,L"%");
    config_slider(dc,right,y+303,span,TR(L"释放动作强度", L"Release intensity"),SETTING(charge.release),0,200,L"%");
    bool can_test=g.status.pcm_output && g.config.charge.enabled;
    button(dc,(RECT){x+25,y+374,x+169,y+411},TR(L"试触第一次", L"Test first cue"),CMD_CHARGE_FIRST,0,can_test);
    button(dc,(RECT){x+182,y+374,x+326,y+411},TR(L"试触第二次", L"Test second cue"),CMD_CHARGE_FULL,0,can_test);
    text(dc,g.font_small,RGB(132,157,172),x+25,y+432,w-50,53,
         TR(L"第二次的波形强度最低为第一次的 130%。持续和释放实时生效，蓝光参数在下次提示时生效。", L"The second cue is at least 130% of the first. Cue changes apply at the next cue."),
         DT_WORDBREAK);
}

static const int shown_events[] = {
    DS5_EVENT_FOOTSTEP, DS5_EVENT_HORSE, DS5_EVENT_RAIN, DS5_EVENT_SWIM,
    DS5_EVENT_JUMP, DS5_EVENT_LAND, DS5_EVENT_EXPLOSION, DS5_EVENT_DAMAGE,
    DS5_EVENT_WEAPON_HIT, DS5_EVENT_WEAPON_CLASH, DS5_EVENT_AUDIO_IMPACT,
    DS5_EVENT_NATIVE_GAME
};

static bool event_texture_effective(int event)
{
    return event == DS5_EVENT_FOOTSTEP || event == DS5_EVENT_RAIN ||
           event == DS5_EVENT_WEAPON_CLASH || event == DS5_EVENT_EXPLOSION ||
           event == DS5_EVENT_DAMAGE || event == DS5_EVENT_LAND ||
           event == DS5_EVENT_SWIM || event == DS5_EVENT_HORSE ||
           event == DS5_EVENT_WEAPON_HIT || event == DS5_EVENT_AUDIO_IMPACT ||
           event == DS5_EVENT_NATIVE_GAME;
}

static const wchar_t *event_label(DS5EventType event)
{
    static wchar_t english[64];
    if (chinese)
        return ds5_event_name_zh(event);
    MultiByteToWideChar(CP_UTF8, 0, ds5_event_name_en(event), -1, english, 64);
    return english;
}

static void draw_event_row(HDC dc, int x, int y, int w, int event)
{
    DS5EventSetting *setting = &g.config.events[event];
    bool enabled = setting->enabled &&
                   (event != DS5_EVENT_NATIVE_GAME || g.config.enable_native_bridge);
    fill_round(dc, (RECT){x,y,x+w,y+88}, 10,
               RGB(19,28,37), RGB(33,46,59), 1);
    toggle(dc,x+15,y+14,enabled,HIT_EVENT_TOGGLE,0,event,0);
    text(dc,g.font_body,RGB(217,234,237),x+69,y+11,250,27,
         event_label((DS5EventType)event),DT_VCENTER | DT_SINGLELINE);
    int offset = SETTING(events) + event * (int)sizeof(DS5EventSetting);
    int span=(w-210)/3;
    config_slider(dc,x+22,y+46,span,TR(L"强度", L"Intensity"),offset+offsetof(DS5EventSetting,intensity),
                  0,event==DS5_EVENT_FOOTSTEP ? 400 : 200,L"%");
    if(g.events_advanced && event_texture_effective(event))
        config_slider(dc,x+42+span,y+46,span,TR(L"质感", L"Texture"),offset+offsetof(DS5EventSetting,texture),0,100,L"%");
    if(g.events_advanced && event!=DS5_EVENT_NATIVE_GAME)
        config_slider(dc,x+62+2*span,y+46,span,TR(L"左右偏向", L"Left/right balance"),offset+offsetof(DS5EventSetting,balance),-100,100,L"%");
    button(dc,(RECT){x+w-146,y+12,x+w-74,y+44},TR(L"恢复默认", L"Reset"),CMD_EVENT_RESET_BASE+event,0,1);
    button(dc,(RECT){x+w-67,y+12,x+w-12,y+44},TR(L"试触", L"Test"),CMD_EVENT_PREVIEW_BASE+event,0,enabled&&g.status.connected);
}

static void draw_events_page(HDC dc,int x,int y,int w,int h)
{
    button(dc,(RECT){x,y,x+140,y+35},g.events_advanced?TR(L"收起质感与偏向", L"Hide texture/balance"):TR(L"展开质感与偏向", L"Show texture/balance"),CMD_ADVANCED,0,1);
    button(dc,(RECT){x+w-307,y,x+w-209,y+35},TR(L"地面与雨滴", L"Ground / rain"),CMD_EVENT_VIEW,g.events_page==1,1);
    button(dc,(RECT){x+w-201,y,x+w-106,y+35},TR(L"脚步调参", L"Footsteps"),CMD_FOOT_SETTINGS,g.events_page==2,1);
    button(dc,(RECT){x+w-98,y,x+w,y+35},TR(L"菜单调参", L"Menus"),CMD_MENU_SETTINGS,g.events_page==3,1);
    if (g.events_page >= 2) {
        bool menu = g.events_page == 3;
        int setting = menu ? SETTING(menu) : SETTING(events[DS5_EVENT_FOOTSTEP]);
        int pulse = menu ? SETTING(menu_pulse) : SETTING(foot_pulse);
        bool enabled = menu ? g.config.menu.enabled : g.config.events[DS5_EVENT_FOOTSTEP].enabled;
        int span = (w-74)/2, right = x+49+span;
        card(dc,x,y+54,w,368);
        section_title(dc,x+25,y+67,menu ? TR(L"游戏菜单反馈", L"Menu feedback") : TR(L"真实落脚反馈", L"Footstep feedback"));
        toggle(dc,x+w-202,y+69,enabled,HIT_EVENT_TOGGLE,0,
               menu ? DS5_EVENT_COUNT : DS5_EVENT_FOOTSTEP,0);
        button(dc,(RECT){x+w-139,y+63,x+w-24,y+97},TR(L"恢复此分类默认", L"Reset group"),CMD_SECTION_RESET,0,1);
        float max_intensity = menu ? DS5_MENU_MAX_INTENSITY : DS5_FOOTSTEP_MAX_INTENSITY;
        config_slider(dc,x+25,y+112,span,TR(L"强度", L"Intensity"),setting+offsetof(DS5EventSetting,intensity),
                      0,100.0f*max_intensity,L"%");
        config_slider(dc,right,y+112,span,TR(L"左右偏向", L"Left/right balance"),setting+offsetof(DS5EventSetting,balance),-100,100,L"%");
        config_slider(dc,x+25,y+165,span,TR(L"频率倍率", L"Frequency scale"),pulse+offsetof(DS5PulseSetting,frequency),65,150,L"%");
        config_slider(dc,right,y+165,span,TR(L"时长倍率", L"Duration scale"),pulse+offsetof(DS5PulseSetting,duration),50,150,L"%");
        config_slider(dc,x+25,y+218,span,TR(L"起振时长倍率", L"Attack time scale"),pulse+offsetof(DS5PulseSetting,onset),50,200,L"%");
        config_slider(dc,right,y+218,span,menu?TR(L"连续反馈最小间隔", L"Minimum cue interval"):TR(L"最低脚步速度", L"Minimum step speed"),
                      pulse+offsetof(DS5PulseSetting,threshold),menu?35:0.1f,menu?160:2,menu?L" ms":L" m/s");
        if (menu) {
            config_slider(dc,x+25,y+270,span,TR(L"质感", L"Texture"),setting+offsetof(DS5EventSetting,texture),0,100,L"%");
            const wchar_t *const labels[] = {TR(L"打开", L"Open"), TR(L"关闭", L"Close"), TR(L"切页", L"Page"), TR(L"焦点", L"Focus"),
                                                   TR(L"装备", L"Equip"), TR(L"卸下", L"Unequip"), TR(L"确认", L"Confirm"), TR(L"取消", L"Cancel"), TR(L"地图移动", L"Map pan")};
            static const int cues[] = {DS5_MENU_OPEN, DS5_MENU_CLOSE, DS5_MENU_PAGE,
                DS5_MENU_FOCUS, DS5_MENU_EQUIP, DS5_MENU_UNEQUIP,
                DS5_MENU_CONFIRM, DS5_MENU_CANCEL, DS5_MENU_MAP_CURSOR};
            int width = (w-50+5)/(int)(sizeof labels / sizeof *labels);
            for (unsigned i=0; i<sizeof labels / sizeof *labels; ++i) {
                int left = x+25+(int)i*width;
                button(dc,(RECT){left,y+333,left+width-5,y+368},labels[i],
                       CMD_MENU_PREVIEW_BASE+cues[i],0,enabled && g.status.connected);
            }
        } else {
            config_slider(dc,x+25,y+270,span,TR(L"质感", L"Texture"),setting+offsetof(DS5EventSetting,texture),0,100,L"%");
            button(dc,(RECT){x+25,y+333,x+162,y+368},TR(L"试触四种步态", L"Test four gaits"),
                   CMD_EVENT_PREVIEW_BASE+DS5_EVENT_FOOTSTEP,0,enabled && g.status.connected);
            button(dc,(RECT){x+174,y+333,x+311,y+368},TR(L"试触草地与岩石", L"Test grass and rock"),
                   CMD_FOOTSTEP_GROUND_TEST,0,enabled && g.status.connected);
        }
        g.event_clip=(RECT){x,y+54,x+w,y+422};
        return;
    }
    if (g.events_page == 1) {
        card(dc,x,y+54,w,315);
        section_title(dc,x+25,y+63,TR(L"地面与雨滴", L"Ground / rain"));
        button(dc,(RECT){x+w-139,y+63,x+w-24,y+97},TR(L"恢复地面默认", L"Reset ground"),CMD_SECTION_RESET,0,1);
        int width=(w-94)/3;
        config_slider(dc,x+25,y+109,width,TR(L"草地增益", L"Grass gain"),SETTING(footstep_grass),0,200,L"%");
        config_slider(dc,x+47+width,y+109,width,TR(L"岩石增益", L"Rock gain"),SETTING(footstep_rock),0,200,L"%");
        config_slider(dc,x+69+2*width,y+109,width,TR(L"通用地面增益", L"Generic ground gain"),SETTING(footstep_other),0,200,L"%");
        button(dc,(RECT){x+25,y+163,x+162,y+197},TR(L"草地 / 岩石试触", L"Test grass / rock"),CMD_FOOTSTEP_GROUND_TEST,0,
               g.status.connected && g.config.events[DS5_EVENT_FOOTSTEP].enabled);
        slider(dc,(RECT){x+25,y+231,x+25+width,y+262},TR(L"预览雨量", L"Rain preview level"),g.context.rain_level,
               0,100,SL_RAIN_LEVEL,0,0,L"%");
        toggle(dc,x+47+width,y+238,g.context.rain_sheltered,HIT_RAIN_SHELTER,0,0,0);
        text(dc,g.font_small,RGB(168,192,202),x+96+width,y+237,104,23,TR(L"遮蔽", L"Sheltered"),DT_SINGLELINE);
        toggle(dc,x+47+width,y+272,g.context.rain_underwater,HIT_RAIN_UNDERWATER,0,0,0);
        text(dc,g.font_small,RGB(168,192,202),x+96+width,y+271,104,23,TR(L"水下", L"Underwater"),DT_SINGLELINE);
        button(dc,(RECT){x+w-135,y+237,x+w-25,y+272},TR(L"预览雨滴", L"Test rain"),CMD_TEST_RAIN,0,g.status.connected);
        g.event_clip=(RECT){x,y+54,x+w,y+369};
        return;
    }
    int top=y+50;
    RECT clip={x, top, x+w, y+h};
    g.event_clip=clip;
    int max_scroll=(int)(sizeof shown_events/sizeof *shown_events)*97 - (clip.bottom-top);
    if(max_scroll<0) max_scroll=0;
    if(g.event_scroll>max_scroll) g.event_scroll=max_scroll;
    int saved=SaveDC(dc);
    IntersectClipRect(dc,clip.left,clip.top,clip.right,clip.bottom);
    for (unsigned i=0;i<sizeof shown_events/sizeof *shown_events;++i) {
        int yy=top+(int)i*97-g.event_scroll;
        if(yy+88>=top && yy<clip.bottom) {
            int begin=g.hit_count;
            draw_event_row(dc,x,yy,w-9,shown_events[i]);
            for(int j=begin;j<g.hit_count;++j) {
                RECT visible;
                if(IntersectRect(&visible,&g.hits[j].rect,&clip)) {
                    if(g.hits[j].kind != HIT_SLIDER)
                        g.hits[j].rect=visible;
                } else {
                    g.hits[j].kind=HIT_NONE;
                }
            }
        }
    }
    RestoreDC(dc,saved);
    if(max_scroll>0) {
        int length=clip.bottom-top;
        int thumb=length*length/(length+max_scroll);
        int yy=top+(length-thumb)*g.event_scroll/max_scroll;
        fill_rect(dc,(RECT){x+w-5,top,x+w-2,clip.bottom},RGB(34,49,63));
        fill_rect(dc,(RECT){x+w-5,yy,x+w-2,yy+thumb},RGB(75,121,138));
    }
}

static void trigger_card(HDC dc, int x, int y, int w, int side, const wchar_t *name)
{
    DS5TriggerSetting *t = side ? &g.config.right_trigger : &g.config.left_trigger;
    card(dc, x, y, w, 312);
    text(dc, g.font_h2, RGB(220, 238, 241), x + 24, y + 18, 80, 28, name,
         DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    toggle(dc, x + w - 68, y + 20, t->enabled, HIT_TRIGGER_ENABLE, 0, 0, side);
    text(dc, g.font_tiny, RGB(104, 127, 142), x + 24, y + 54, w - 48, 22,
         TR(L"模式", L"Mode"), DT_LEFT | DT_SINGLELINE);
    int by = y + 80, bw = (w - 64) / 3;
    const wchar_t *modes[] = {TR(L"关闭", L"Off"), TR(L"持续阻力", L"Constant"),
                              side ? TR(L"拉弓曲线", L"Bow curve") : TR(L"举盾阻力", L"Shield resistance")};
    for (int i = 0; i < 3; i++) {
        RECT r = {x + 24 + i * bw, by, x + 24 + (i + 1) * bw - 6, by + 36};
        int active = (i == 0 && t->mode == DS5_TRIGGER_OFF) ||
                     (i == 1 && t->mode == DS5_TRIGGER_CONTINUOUS) ||
                     (i == 2 && t->mode == (side ? DS5_TRIGGER_BOW
                                                 : DS5_TRIGGER_SHIELD));
        if (active)
            fill_round(dc, r, 9, RGB(30, 132, 150), RGB(60, 207, 218), 1);
        else
            fill_round(dc, r, 9, RGB(29, 39, 50), RGB(45, 59, 72), 1);
        text_center(dc, g.font_tiny, active ? RGB(241, 252, 253) : RGB(150, 170, 181),
                    &r, modes[i]);
        add_hit(r, HIT_TRIGGER_MODE, i, 0, side, 0, 0, 0);
    }
    if (!side && t->mode == DS5_TRIGGER_SHIELD) {
        slider(dc, (RECT){x + 24, y + 136, x + w - 24, y + 168}, TR(L"举盾阻力", L"Shield resistance"),
               t->force * 100.0f, 0, 100, SL_TRIGGER_FORCE, 0, side, L"%");
        slider(dc, (RECT){x + 24, y + 196, x + w - 24, y + 228}, TR(L"阻力开始位置", L"Resistance start"),
               t->start * 100.0f, 0, 100, SL_TRIGGER_START, 0, side, L"%");
        slider(dc, (RECT){x + 24, y + 256, x + w - 24, y + 288}, TR(L"建立曲线", L"Response curve"),
               t->curve * 100.0f, 0, 100, SL_TRIGGER_CURVE, 0, side, L"%");
        text(dc, g.font_tiny, RGB(95, 119, 135), x + w - 116, y + 218, 92, 20,
             TR(L"越高压感越快", L"Higher values engage faster"), DT_RIGHT | DT_SINGLELINE);
    } else if (t->mode == DS5_TRIGGER_CONTINUOUS) {
        slider(dc,(RECT){x+24,y+136,x+w-24,y+171},TR(L"持续阻力", L"Constant"),t->force*100.0f,
               0,100,SL_TRIGGER_FORCE,0,side,L"%");
        slider(dc,(RECT){x+24,y+196,x+w-24,y+231},TR(L"阻力开始位置", L"Resistance start"),t->start*100.0f,
               0,100,SL_TRIGGER_START,0,side,L"%");
    } else if (side && t->mode == DS5_TRIGGER_BOW) {
        wchar_t values[160];
        swprintf(values, 160, TR(L"初始 %.0f%%  ·  中段 %.0f%%  ·  末段 %.0f%%", L"Start %.0f%%  ·  Mid %.0f%%  ·  End %.0f%%"),
                 g.config.bow_initial_force * 100,
                 g.config.bow_middle_force * 100,
                 g.config.bow_end_force * 100);
        text(dc, g.font_small, RGB(184, 204, 214), x + 24, y + 142,
             w - 48, 24, values, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        swprintf(values, 160, TR(L"最大 %.0f%%  ·  绷弦 %.0f / %.0f ms", L"Max %.0f%%  ·  String %.0f / %.0f ms"),
                 g.config.bow_max_force * 100,
                 g.config.bow_tension_strength * 100,
                 g.config.bow_tension_ms);
        text(dc, g.font_small, RGB(184, 204, 214), x + 24, y + 180,
             w - 48, 24, values, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        text(dc, g.font_tiny, RGB(95, 119, 135), x + 24, y + 230, w - 48, 42,
             TR(L"只在真实拉弓动作中启用；松开或取消会立即释放。", L"Active while drawing a bow. Release R2 or cancel aiming to stop."),
             DT_LEFT | DT_WORDBREAK);
    }
}

static void draw_trigger_page(HDC dc, int x, int y, int w, int h)
{
    int gap = 18, cw = (w - gap) / 2;
    trigger_card(dc, x, y, cw, 0, L"L2");
    trigger_card(dc, x + cw + gap, y, cw, 1, L"R2");
    int bw = (w - 24) / 4;
    button(dc, (RECT){x, y + 326, x + bw - 6, y + 364}, TR(L"测试 L2", L"Test L2"),
           CMD_TRIGGER_TEST_L2, 1, g.status.connected);
    button(dc, (RECT){x + bw, y + 326, x + 2 * bw - 6, y + 364}, TR(L"测试 R2", L"Test R2"),
           CMD_TRIGGER_TEST_R2, 1, g.status.connected);
    button(dc, (RECT){x + 2 * bw, y + 326, x + 3 * bw - 6, y + 364}, TR(L"同时测试", L"Test both"),
           CMD_TRIGGER_TEST_BOTH, 0, g.status.connected);
    button(dc, (RECT){x + 3 * bw, y + 326, x + 4 * bw, y + 364}, TR(L"全部释放", L"Release all"),
           CMD_TRIGGER_RESET, 0, g.status.connected);

    int cy = y + 382;
    card(dc, x, cy, w, h - 366);
    section_title(dc, x + 24, cy + 16, TR(L"R2 拉弓曲线", L"R2 bow curve"));
    button(dc,(RECT){x+w-148,cy+13,x+w-24,cy+49},TR(L"恢复扳机默认", L"Reset triggers"),CMD_SECTION_RESET,0,1);
    int left = x + 24, right = x + w - 24;
    int colw = (right - left - 32) / 3;
    slider(dc, (RECT){left, cy + 58, left + colw, cy + 90}, TR(L"初始阻力", L"Initial resistance"),
           g.config.bow_initial_force * 100.0f, 0, 100, SL_BOW_INITIAL, 0, 0, L"%");
    slider(dc, (RECT){left + colw + 16, cy + 58, left + 2 * colw + 16, cy + 90},
           TR(L"中段阻力", L"Mid resistance"), g.config.bow_middle_force * 100.0f, 0, 100,
           SL_BOW_MIDDLE, 0, 0, L"%");
    slider(dc, (RECT){left + 2 * (colw + 16), cy + 58, right, cy + 90},
           TR(L"末段阻力", L"End resistance"), g.config.bow_end_force * 100.0f, 0, 100,
           SL_BOW_END, 0, 0, L"%");
    slider(dc, (RECT){left, cy + 132, left + colw, cy + 164}, TR(L"最大阻力", L"Peak resistance"),
           g.config.bow_max_force * 100.0f, 0, 100, SL_BOW_MAX, 0, 0, L"%");
    slider(dc, (RECT){left + colw + 16, cy + 132, left + 2 * colw + 16, cy + 164},
           TR(L"绷弦震动", L"Bowstring vibration"), g.config.bow_tension_strength * 100.0f, 0, 150,
           SL_BOW_TENSION_STRENGTH, 0, 0, L"%");
    slider(dc, (RECT){left + 2 * (colw + 16), cy + 132, right, cy + 164},
           TR(L"满弓短震时长", L"Full draw pulse"), g.config.bow_tension_ms, 60, 350,
           SL_BOW_TENSION_MS, 0, 0, L" ms");
    text(dc, g.font_tiny, RGB(95, 119, 135), x + 24, cy + 205, w - 48, 42,
         TR(L"满弓后 R2 保持阻力，右握把持续细震至松开或取消拉弓。", L"At full draw, R2 stays firm and the right grip vibrates until release."),
         DT_LEFT | DT_WORDBREAK);
}

static void draw_config_page(HDC dc,int x,int y,int w,int h)
{
    (void)h;
    card(dc,x,y,w,271);
    section_title(dc,x+25,y+19,TR(L"本机配置", L"Local profile"));
    const int bx=x+25, by=y+66;
    button(dc,(RECT){bx,by,bx+136,by+39},TR(L"立即保存", L"Save now"),CMD_SAVE,1,1);
    button(dc,(RECT){bx+149,by,bx+285,by+39},TR(L"重新加载", L"Reload"),CMD_LOAD,0,1);
    button(dc,(RECT){bx+298,by,bx+446,by+39},TR(L"恢复全部默认", L"Reset all"),CMD_DEFAULTS,0,1);
    button(dc,(RECT){bx,by+56,bx+136,by+95},TR(L"导入配置", L"Import profile"),CMD_IMPORT,0,1);
    button(dc,(RECT){bx+149,by+56,bx+285,by+95},TR(L"导出备份", L"Export backup"),CMD_EXPORT,0,1);
    wchar_t path[MAX_PATH]=L"";
    ds5_controller_config_path(path,MAX_PATH);
    text(dc,g.font_small,RGB(147,168,181),x+25,y+181,w-50,35,
         TR(L"调整即时发送到引擎，停止调整后自动保存。", L"Changes apply immediately and save automatically."),DT_SINGLELINE);
    text(dc,g.font_tiny,RGB(147,168,181),x+25,y+223,w-50,24,path,
         DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void draw_status_bar(HDC dc, int w, int h)
{
    RECT bar = {SIDEBAR_W, h - STATUS_H, w, h};
    fill_rect(dc, bar, RGB(12, 18, 24));
    wchar_t line[256];
    swprintf(line, 256, TR(L"%ls    左 %u%%    右 %u%%", L"%ls    Left %u%%    Right %u%%"),
             !g.status.connected ? TR(L"手柄未连接", L"Controller disconnected") :
                 g.status.pcm_output ? TR(L"USB PCM · 48 kHz / 4 声道", L"USB PCM · 48 kHz / 4 channels") : TR(L"HID 兼容", L"HID fallback"),
             (g.status.left_output * 100 + 127) / 255,
             (g.status.right_output * 100 + 127) / 255);
    text(dc, g.font_tiny, RGB(96, 125, 139), SIDEBAR_W + 24, bar.top, 680, STATUS_H,
         line, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (g.toast[0] && app_now_us() < g.toast_until) {
        text(dc, g.font_tiny, RGB(114, 217, 201), w - 500, bar.top, 476, STATUS_H,
             g.toast, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

static void draw(HDC dc, int w, int h)
{
    g.hit_count = 0;
    RECT bg = {0, 0, w, h};
    fill_rect(dc, bg, RGB(10, 15, 21));
    draw_sidebar(dc, h);
    draw_header(dc, w);

    int x = SIDEBAR_W + 32;
    int y = 96;
    int cw = w - SIDEBAR_W - 64;
    int ch = h - y - STATUS_H - 24;
    switch (g.page) {
    case PAGE_DEVICE: draw_device_page(dc, x, y, cw, ch); break;
    case PAGE_VIBRATION: draw_vibration_page(dc, x, y, cw, ch); break;
    case PAGE_WEAPONS: draw_weapons_page(dc, x, y, cw); break;
    case PAGE_SHOCK: draw_shock_page(dc,x,y,cw); break;
    case PAGE_CHARGE: draw_charge_page(dc,x,y,cw); break;
    case PAGE_EVENTS: draw_events_page(dc, x, y, cw, ch); break;
    case PAGE_TRIGGERS: draw_trigger_page(dc, x, y, cw, ch); break;
    case PAGE_CONFIG: draw_config_page(dc, x, y, cw, ch); break;
    }
    draw_status_bar(dc, w, h);
}

static void set_toast(const wchar_t *message, int millis)
{
    wcsncpy(g.toast, message, 159);
    g.toast[159] = 0;
    g.toast_until = app_now_us() + (uint64_t)millis * 1000u;
}

static void commit_config(void)
{
    ds5_config_validate(&g.config);
    ds5_controller_set_config(g.controller, &g.config);
    g.dirty = 1;
    g.save_at = app_now_us() + 850000;
}

static float *slider_value(const Hit *h)
{
    switch (h->slider) {
    case SL_CONFIG_PERCENT:
    case SL_CONFIG_UNIT: return (float *)((char *)&g.config + h->index);
    case SL_TRIGGER_FORCE:
        return h->side ? &g.config.right_trigger.force : &g.config.left_trigger.force;
    case SL_TRIGGER_START:
        return h->side ? &g.config.right_trigger.start : &g.config.left_trigger.start;
    case SL_TRIGGER_CURVE:
        return h->side ? &g.config.right_trigger.curve : &g.config.left_trigger.curve;
    case SL_BOW_INITIAL: return &g.config.bow_initial_force;
    case SL_BOW_MIDDLE: return &g.config.bow_middle_force;
    case SL_BOW_END: return &g.config.bow_end_force;
    case SL_BOW_MAX: return &g.config.bow_max_force;
    case SL_BOW_TENSION_STRENGTH: return &g.config.bow_tension_strength;
    case SL_BOW_TENSION_MS: return &g.config.bow_tension_ms;
    default:
        return NULL;
    }
}

static void update_slider(const Hit *h, int mouse_x)
{
    if (h->slider == SL_RAIN_LEVEL) {
        float t = clampf((float)(mouse_x - h->rect.left) /
                         (float)(h->rect.right - h->rect.left), 0, 1);
        g.context.rain_level = (int)lrintf(t * 100.0f);
        return;
    }
    float *value = slider_value(h);
    if (!value)
        return;
    float t = clampf((float)(mouse_x - h->rect.left) /
                     (float)(h->rect.right - h->rect.left), 0, 1);
    float raw = h->min_value + t * (h->max_value - h->min_value);
    bool percent = h->slider == SL_CONFIG_PERCENT || h->slider == SL_TRIGGER_FORCE ||
                   h->slider == SL_TRIGGER_START || h->slider == SL_TRIGGER_CURVE ||
                   (h->slider >= SL_BOW_INITIAL && h->slider <= SL_BOW_TENSION_STRENGTH);
    *value = percent ? raw / 100.0f : raw;
    if (g.link_sides && h->slider == SL_CONFIG_PERCENT) {
        if (h->index == SETTING(left_gain)) g.config.right_gain = g.config.left_gain;
        if (h->index == SETTING(right_gain)) g.config.left_gain = g.config.right_gain;
    }
    commit_config();
}

static int save_settings(void)
{
    DS5Config snapshot = g.config;
    wchar_t path[MAX_PATH];
    int ok = ds5_controller_config_path(path, MAX_PATH) &&
             ds5_controller_config_write(path, &snapshot);
    g.dirty = !ok;
    return ok;
}

static void load_settings(const wchar_t *path)
{
    DS5Config config;
    int result = ds5_controller_config_read(path, &config);
    if (result <= 0) {
        set_toast(TR(L"无法读取此配置，当前参数已保留", L"Could not read this profile. Current settings kept."), 4200);
        return;
    }
    g.config = config;
    ds5_controller_set_config(g.controller, &g.config);
    g.dirty = true;
    g.save_at = app_now_us() + 850000;
    set_toast(result == 1 ? TR(L"已载入配置", L"Profile loaded.") : TR(L"已载入配置并补齐新参数", L"Profile loaded and missing settings filled in."), 4200);
}

static void transfer_config(bool exporting)
{
    wchar_t path[MAX_PATH];
    wcscpy(path, TR(L"DualSense 配置.bin", L"DualSense profile.bin"));
    OPENFILENAMEW dialog = {
        .lStructSize = sizeof dialog, .hwndOwner = g.window,
        .lpstrFile = path, .nMaxFile = MAX_PATH, .lpstrDefExt = L"bin",
        .lpstrFilter = TR(L"DualSense 配置 (*.bin)\0*.bin\0所有文件 (*.*)\0*.*\0", L"DualSense profile (*.bin)\0*.bin\0All files (*.*)\0*.*\0"),
        .Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                 (exporting ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST)
    };
    if (exporting ? !GetSaveFileNameW(&dialog) : !GetOpenFileNameW(&dialog))
        return;
    if (exporting) {
        DS5Config snapshot = g.config;
        set_toast(ds5_controller_config_write(path, &snapshot)
                  ? TR(L"配置已导出", L"Profile exported.") : TR(L"无法写入备份文件", L"Could not write the backup."), 3000);
    } else {
        load_settings(path);
    }
}

static void reset_section(void)
{
    DS5Config defaults;
    ds5_config_defaults(&defaults);
    switch (g.page) {
    case PAGE_VIBRATION:
        g.config.master = defaults.master;
        g.config.left_gain = defaults.left_gain;
        g.config.right_gain = defaults.right_gain;
        g.config.smoothing_ms = defaults.smoothing_ms;
        g.config.max_sustain = defaults.max_sustain;
        g.config.pcm_limit = defaults.pcm_limit;
        g.config.pcm_tone = defaults.pcm_tone;
        g.config.pcm_motion_scale = defaults.pcm_motion_scale;
        g.link_sides = 0;
        break;
    case PAGE_WEAPONS:
        if (g.weapon_page < 3)
            g.config.motion[g.weapon_page] = defaults.motion[g.weapon_page];
        else if (g.weapon_page == 3) {
            g.config.combo_enabled = defaults.combo_enabled;
            g.config.combo_gain = defaults.combo_gain;
        } else {
            g.config.direction = defaults.direction;
        }
        break;
    case PAGE_EVENTS:
        if (g.events_page == 3) {
            g.config.menu = defaults.menu;
            g.config.menu_pulse = defaults.menu_pulse;
            break;
        }
        if (g.events_page == 2) {
            g.config.foot_pulse = defaults.foot_pulse;
            g.config.events[DS5_EVENT_FOOTSTEP] = defaults.events[DS5_EVENT_FOOTSTEP];
        }
        g.config.footstep_grass = defaults.footstep_grass;
        g.config.footstep_rock = defaults.footstep_rock;
        g.config.footstep_other = defaults.footstep_other;
        break;
    case PAGE_SHOCK: g.config.shock = defaults.shock; break;
    case PAGE_CHARGE: g.config.charge = defaults.charge; break;
    case PAGE_TRIGGERS:
            g.config.left_trigger = defaults.left_trigger;
        g.config.right_trigger = defaults.right_trigger;
        g.config.bow_initial_force = defaults.bow_initial_force;
        g.config.bow_middle_force = defaults.bow_middle_force;
        g.config.bow_end_force = defaults.bow_end_force;
        g.config.bow_max_force = defaults.bow_max_force;
        g.config.bow_tension_strength = defaults.bow_tension_strength;
        g.config.bow_tension_ms = defaults.bow_tension_ms;
        break;
    default: return;
    }
    commit_config();
    set_toast(TR(L"已恢复此分类默认值", L"Group defaults restored."), 2200);
}

static void handle_command(int command)
{
    if (command >= CMD_MENU_PREVIEW_BASE && command < CMD_MENU_PREVIEW_BASE + DS5_MENU_CUE_COUNT) {
        DS5FeedbackEvent event = {.kind = DS5_FEEDBACK_MENU,
            .detail = (unsigned)(command-CMD_MENU_PREVIEW_BASE), .strength = 1.0f};
        ds5_controller_feedback(g.controller, &event);
        return;
    }
    if (command >= CMD_WEAPON_BASE && command < CMD_WEAPON_BASE + 5) {
        g.weapon_page = command - CMD_WEAPON_BASE;
        return;
    }
    if (command >= CMD_EVENT_RESET_BASE && command < CMD_EVENT_RESET_BASE + DS5_EVENT_COUNT) {
        DS5Config defaults;
        int event = command - CMD_EVENT_RESET_BASE;
        ds5_config_defaults(&defaults);
        g.config.events[event] = defaults.events[event];
        if (event == DS5_EVENT_NATIVE_GAME)
            g.config.enable_native_bridge = defaults.enable_native_bridge;
        commit_config();
        return;
    }
    if (command >= CMD_EVENT_PREVIEW_BASE &&
        command < CMD_EVENT_PREVIEW_BASE + DS5_EVENT_COUNT) {
        int event = command - CMD_EVENT_PREVIEW_BASE;
        if (event == DS5_EVENT_RAIN) {
            ds5_controller_test_rain(g.controller, g.context.rain_level,
                                     g.context.rain_sheltered, g.context.rain_underwater);
            set_toast(TR(L"正在预览随机雨滴触觉", L"Previewing rain."), 2500);
        } else if (event == DS5_EVENT_HORSE) {
            ds5_controller_play_test(g.controller, DS5_TEST_HORSE);
            set_toast(TR(L"正在预览马蹄落地事件", L"Previewing hoofbeats."), 2500);
        } else if (event == DS5_EVENT_FOOTSTEP) {
            ds5_controller_play_test(g.controller, DS5_TEST_FOOTSTEP);
            set_toast(TR(L"正在预览左右脚步", L"Previewing left and right footsteps."), 1700);
        } else if (event == DS5_EVENT_EXPLOSION) {
            ds5_controller_play_test(g.controller, DS5_TEST_EXPLOSION);
            set_toast(TR(L"正在预览爆炸冲击", L"Previewing an explosion."), 2500);
        } else if (event == DS5_EVENT_NATIVE_GAME) {
            ds5_controller_native_rumble(g.controller, 37000, 29000, 180);
        } else if (event == DS5_EVENT_AUDIO_IMPACT) {
            ds5_controller_audio_haptic(g.controller, 0.80f, 0.43f, 185);
        } else {
            ds5_controller_trigger(g.controller, (DS5EventType)event, 1.0f, 0.0f,
                                   DS5_GROUND_UNKNOWN);
            set_toast(TR(L"已触发事件预览", L"Event preview started."), 1200);
        }
        return;
    }
    switch (command) {
    case CMD_TEST_LEFT: ds5_controller_play_test(g.controller, DS5_TEST_LEFT); break;
    case CMD_TEST_RIGHT: ds5_controller_play_test(g.controller, DS5_TEST_RIGHT); break;
    case CMD_LINK_SIDES: g.link_sides = !g.link_sides; break;
    case CMD_ADVANCED:
        if (g.page == PAGE_EVENTS) g.events_advanced = !g.events_advanced;
        else g.advanced = !g.advanced;
        break;
    case CMD_SECTION_RESET: reset_section(); break;
    case CMD_IMPORT: transfer_config(false); break;
    case CMD_EXPORT: transfer_config(true); break;
    case CMD_EVENT_VIEW: g.events_page = g.events_page == 1 ? 0 : 1; break;
    case CMD_FOOT_SETTINGS: g.events_page = g.events_page == 2 ? 0 : 2; break;
    case CMD_MENU_SETTINGS: g.events_page = g.events_page == 3 ? 0 : 3; break;
    case CMD_FOOTSTEP_GROUND_TEST:
        ds5_controller_play_test(g.controller, DS5_TEST_FOOTSTEP_GROUND);
        break;
    case CMD_SHOCK_SMALL: ds5_controller_play_test(g.controller, DS5_TEST_SHOCK_SMALL); break;
    case CMD_SHOCK_LARGE: ds5_controller_play_test(g.controller, DS5_TEST_SHOCK_LARGE); break;
    case CMD_CHARGE_FIRST: ds5_controller_play_test(g.controller, DS5_TEST_CHARGE_FIRST); break;
    case CMD_CHARGE_FULL: ds5_controller_play_test(g.controller, DS5_TEST_CHARGE_FULL); break;
    case CMD_TEST_RAIN:
        ds5_controller_test_rain(g.controller, g.context.rain_level,
                                 g.context.rain_sheltered, g.context.rain_underwater);
        break;
    case CMD_TRIGGER_TEST_L2:
        ds5_controller_play_test(g.controller, DS5_TEST_TRIGGER_L2);
        set_toast(TR(L"仅 L2 阻力测试 5 秒", L"Testing L2 resistance for 5 seconds."), 5000);
        break;
    case CMD_TRIGGER_TEST_R2:
        if (g.config.right_trigger.enabled && g.config.right_trigger.mode == DS5_TRIGGER_BOW) {
            ds5_controller_play_test(g.controller, DS5_TEST_BOW);
            set_toast(TR(L"测试拉弓曲线。缓慢按下 R2，感受行程阻力和绷弦。", L"Press R2 slowly to test the bow curve and string feedback."), 5000);
            break;
        }
        ds5_controller_play_test(g.controller, DS5_TEST_TRIGGER_R2);
        set_toast(TR(L"仅 R2 阻力测试 5 秒", L"Testing R2 resistance for 5 seconds."), 5000);
        break;
    case CMD_TRIGGER_TEST_BOTH:
        ds5_controller_play_test(g.controller, DS5_TEST_TRIGGER_BOTH);
        set_toast(TR(L"L2 / R2 阻力测试 5 秒", L"Testing both triggers for 5 seconds."), 5000);
        break;
    case CMD_TRIGGER_RESET: {
        g.config.left_trigger.enabled = g.config.right_trigger.enabled = 0;
        g.config.left_trigger.mode = g.config.right_trigger.mode = DS5_TRIGGER_OFF;
        commit_config();
            ds5_controller_emergency_off(g.controller);
        set_toast(TR(L"L2 / R2 已释放；修改任一设置可重新启用", L"Triggers released. Change a setting to re-enable them."), 2600);
        break;
    }
    case CMD_SAVE:
        set_toast(save_settings() ? TR(L"配置已保存", L"Profile saved.") : TR(L"保存失败", L"Save failed."), 2200);
        break;
    case CMD_LOAD: {
        wchar_t path[MAX_PATH];
        if (ds5_controller_config_path(path, MAX_PATH)) load_settings(path);
        break;
    }
    case CMD_DEFAULTS:
            ds5_config_defaults(&g.config);
        commit_config();
        set_toast(TR(L"已恢复全部默认参数", L"All defaults restored."), 2200);
        break;
    }
}

static void on_mouse_down(int x, int y)
{
    for (int i = g.hit_count - 1; i >= 0; i--) {
        Hit *h = &g.hits[i];
        if (h->kind == HIT_NONE || !point_in(h->rect, x, y) ||
            (g.page == PAGE_EVENTS && h->kind == HIT_SLIDER &&
             !point_in(g.event_clip, x, y)))
            continue;
        if (h->kind == HIT_NAV) {
            g.page = h->command;
            g.event_scroll = 0;
            InvalidateRect(g.window, NULL, FALSE);
        } else if (h->kind == HIT_SLIDER) {
            g.active_slider = i;
            g.drag = *h;
            update_slider(&g.drag, x);
            InvalidateRect(g.window, NULL, FALSE);
        } else if (h->kind == HIT_EVENT_TOGGLE) {
            int event = h->index;
            if (event == DS5_EVENT_COUNT) {
                g.config.menu.enabled = !g.config.menu.enabled;
            } else if (event == DS5_EVENT_NATIVE_GAME) {
                g.config.enable_native_bridge = !g.config.enable_native_bridge;
                g.config.events[event].enabled = 1;
            } else {
                g.config.events[event].enabled = !g.config.events[event].enabled;
            }
            commit_config();
        } else if (h->kind == HIT_RAIN_SHELTER) {
            g.context.rain_sheltered = !g.context.rain_sheltered;
        } else if (h->kind == HIT_RAIN_UNDERWATER) {
            g.context.rain_underwater = !g.context.rain_underwater;
        } else if (h->kind == HIT_TRIGGER_ENABLE) {
            DS5TriggerSetting *t = h->side ? &g.config.right_trigger : &g.config.left_trigger;
            t->enabled = !t->enabled;
            if (t->enabled && t->mode == DS5_TRIGGER_OFF)
                t->mode = h->side ? DS5_TRIGGER_BOW : DS5_TRIGGER_SHIELD;
            commit_config();
        } else if (h->kind == HIT_TRIGGER_MODE) {
            DS5TriggerSetting *t = h->side ? &g.config.right_trigger : &g.config.left_trigger;
            t->mode = h->command == 0 ? DS5_TRIGGER_OFF :
                     h->command == 1 ? DS5_TRIGGER_CONTINUOUS :
                     (h->side ? DS5_TRIGGER_BOW : DS5_TRIGGER_SHIELD);
            t->enabled = t->mode != DS5_TRIGGER_OFF;
            commit_config();
        } else if (h->kind == HIT_CONFIG_SWITCH) {
            uint32_t *setting = (uint32_t *)((char *)&g.config + h->index);
            *setting = !*setting;
            commit_config();
        } else if (h->kind == HIT_BUTTON) {
            handle_command(h->command);
        }
        InvalidateRect(g.window, NULL, FALSE);
        return;
    }
}

static void on_mouse_move(int x, int y, int down)
{
    (void)y;
    if (down && g.active_slider >= 0)
        update_slider(&g.drag, x);
    InvalidateRect(g.window, NULL, FALSE);
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_CREATE:
        g.window = hwnd;
        SetTimer(hwnd, 1, 50, NULL);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT client;
        GetClientRect(hwnd, &client);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bitmap = CreateCompatibleBitmap(dc, client.right, client.bottom);
        HGDIOBJ old = SelectObject(mem, bitmap);
        draw(mem, client.right, client.bottom);
        BitBlt(dc, 0, 0, client.right, client.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bitmap);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        SetCapture(hwnd);
        on_mouse_down(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
        return 0;
    case WM_LBUTTONUP:
        g.active_slider = -1;
        ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        g.active_slider = -1;
        return 0;
    case WM_MOUSEMOVE:
        on_mouse_move(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam),
                      (wparam & MK_LBUTTON) != 0);
        return 0;
    case WM_MOUSEWHEEL:
        if (g.page == PAGE_EVENTS) {
            g.event_scroll -= GET_WHEEL_DELTA_WPARAM(wparam) / WHEEL_DELTA * 52;
            if (g.event_scroll < 0)
                g.event_scroll = 0;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_TIMER: {
        DS5Status new_status;
        ds5_controller_get_status(g.controller, &new_status);
        if (new_status.connected != g.last_connected) {
            set_toast(new_status.connected ? TR(L"DualSense 已连接，输出线程已启动", L"DualSense connected.")
                                           : TR(L"DualSense 已断开，等待重新连接", L"DualSense disconnected. Waiting to reconnect."), 3000);
            g.last_connected = new_status.connected;
        }
        g.status = new_status;
        if (g.dirty && g.active_slider < 0 && app_now_us() >= g.save_at) {
            if (!save_settings()) {
                g.save_at = app_now_us() + 5000000;
                set_toast(TR(L"配置保存失败", L"Could not save the profile."), 3600);
            }
        }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *m = (MINMAXINFO *)lparam;
        m->ptMinTrackSize.x = 1060;
        m->ptMinTrackSize.y = 786;
        return 0;
    }
    case WM_DESTROY:
        KillTimer(hwnd, 1);
        if (g.dirty)
            save_settings();
        if (g.controller && !ds5_controller_is_external(g.controller)) {
            ds5_controller_emergency_off(g.controller);
            Sleep(140);
        }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

static void init_fonts(void)
{
    const wchar_t *family = TR(L"Microsoft YaHei UI", L"Segoe UI");
    g.font_title = CreateFontW(-30, 0, 0, 0, 700, 0, 0, 0, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH, family);
    g.font_h1 = CreateFontW(-24, 0, 0, 0, 700, 0, 0, 0, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH, family);
    g.font_h2 = CreateFontW(-18, 0, 0, 0, 600, 0, 0, 0, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH, family);
    g.font_body = CreateFontW(-16, 0, 0, 0, 500, 0, 0, 0, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, family);
    g.font_small = CreateFontW(-14, 0, 0, 0, 400, 0, 0, 0, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH, family);
    g.font_tiny = CreateFontW(-12, 0, 0, 0, 400, 0, 0, 0, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, family);
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR command_line, int show)
{
    (void)previous;
    (void)command_line;
    init_language();
    SetProcessDPIAware();
    HWND existing = FindWindowW(APP_CLASS, NULL);
    if (existing) {
        if (IsIconic(existing))
            ShowWindow(existing, SW_RESTORE);
        SetForegroundWindow(existing);
        return 0;
    }
    g.instance = instance;
    g.active_slider = -1;
    g.controller = ds5_controller_create();
    if (!g.controller) {
        MessageBoxW(NULL, TR(L"无法初始化 DualSense 输出线程。", L"Could not start the controller. Close other copies of the control panel and try again."), APP_TITLE, MB_ICONERROR);
        return 1;
    }
    ds5_controller_get_config(g.controller, &g.config);
    wchar_t local_config[MAX_PATH];
    if (ds5_controller_config_path(local_config, MAX_PATH)) {
        DS5Config disk;
        int read_error = ds5_controller_config_read(local_config, &disk);
        if (read_error == 0)
            set_toast(TR(L"本地配置不可读，已使用默认参数", L"Could not read the local profile. Defaults are active."), 6000);
        else if (read_error == 2)
            set_toast(TR(L"已载入迁移或修复后的配置", L"Loaded a migrated or repaired profile."), 6000);
    }
    g.context.rain_level = 65;

    WNDCLASSEXW wc = {
        .cbSize = sizeof wc,
        .style = CS_HREDRAW | CS_VREDRAW,
        .lpfnWndProc = window_proc,
        .hInstance = instance,
        .hCursor = LoadCursor(NULL, IDC_ARROW),
        .lpszClassName = APP_CLASS,
        .hIcon = LoadIcon(NULL, IDI_APPLICATION)
    };
    if (!RegisterClassExW(&wc)) {
        ds5_controller_destroy(g.controller);
        return 1;
    }
    init_fonts();
    HWND hwnd = CreateWindowExW(0, APP_CLASS, APP_TITLE,
                                WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT, WINDOW_W, WINDOW_H,
                                NULL, NULL, instance, NULL);
    if (!hwnd) {
        ds5_controller_destroy(g.controller);
        return 1;
    }
    g.window = hwnd;
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    ds5_controller_close_panel(g.controller);
    DeleteObject(g.font_title);
    DeleteObject(g.font_h1);
    DeleteObject(g.font_h2);
    DeleteObject(g.font_body);
    DeleteObject(g.font_small);
    DeleteObject(g.font_tiny);
    return (int)msg.wParam;
}
