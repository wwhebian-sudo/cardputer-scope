/*
 * CardputerScope - 示波器式物理仪表台  v1.2
 * ============================================================
 * M5Stack Cardputer / Cardputer ADV 固件
 *
 * 设计原则：56 键 = 仪器前面板。按键位置固定、语义固定，
 * 屏幕只负责显示波形和读数，完全不负责菜单导航。
 *
 * 模式（Fn + 数字）：
 *   Fn+1  示波器      Fn+2  频谱仪
 *   Fn+3  频率计      Fn+4  信号发生器
 *
 * 依赖：M5Unified, M5GFX, M5Cardputer
 * 无第三方 FFT 库，FFT 算法内置。
 *
 * v1.2：整套 UI 重做（主题色 / HUD 徽章 / 连续波形 / 卡片读数 / 图例底栏）
 * v1.1：横屏锁定 + 全屏离屏缓冲消除闪烁
 */

#include "M5Cardputer.h"
#include <math.h>
#include <string.h>
#include <stdio.h>

// ---------- 硬件常量 ----------
#define SAMPLE_RATE   16000
#define SAMPLE_N      256
#define FFT_N         128
#define SCREEN_W      240
#define SCREEN_H      135
#define TOP_H         20
#define PLOT_TOP      22
#define PLOT_BOTTOM   103
#define PLOT_H        (PLOT_BOTTOM - PLOT_TOP + 1)
#define PLOT_MID      ((PLOT_TOP + PLOT_BOTTOM) / 2)
#define FOOT_TOP      107

#define PI_F 3.14159265358979323846f

// ---------- 配色（RGB565）----------
#define C565(r,g,b) ((uint16_t)((((uint16_t)(r) & 0xF8) << 8) \
                              | (((uint16_t)(g) & 0xFC) << 3) \
                              | ((uint16_t)(b) >> 3)))

static const uint16_t C_BG     = C565( 10,  14,  20);   // 深蓝黑背景
static const uint16_t C_PANEL  = C565( 17,  24,  34);   // 顶栏 / 底栏
static const uint16_t C_PANEL2 = C565( 26,  36,  50);   // 徽章 / 卡片
static const uint16_t C_GRID   = C565( 30,  42,  58);   // 网格
static const uint16_t C_AXIS   = C565( 52,  72,  96);   // 中轴
static const uint16_t C_LINE   = C565( 38,  52,  70);   // 分隔线
static const uint16_t C_TEXT   = C565(230, 238, 248);   // 主文字
static const uint16_t C_DIM    = C565(122, 140, 162);   // 次文字
static const uint16_t C_WARN   = C565(255, 183,  77);   // 琥珀
static const uint16_t C_GLOW   = C565( 16,  52,  42);   // 波形填充
static const uint16_t C_BAR    = C565( 30, 100, 140);   // 频谱柱身

// 每个模式一个主题色，切模式时整块面板换色
static const uint16_t C_ACC[4] = {
    C565( 46, 229, 168),   // 示波器  薄荷绿
    C565( 56, 189, 248),   // 频谱仪  天蓝
    C565(255, 183,  77),   // 频率计  琥珀
    C565(192, 132, 252)    // 发生器  紫
};

// ---------- 离屏缓冲（消除闪烁）----------
// 所有绘制先写这块内存，整帧完成后一次 pushSprite 到屏幕。
// 用 M5Canvas 但在 setup 里关掉 psram：板卡配置 PSRAM=Disabled，
// M5Canvas 构造函数默认强制 _psram=true 会导致 createSprite 失败。
static M5Canvas g_canvas(&M5.Display);

// ---------- 模式 ----------
enum Mode { MODE_SCOPE = 0, MODE_SPECTRUM, MODE_FREQ, MODE_GEN, MODE_COUNT };
static const char* MODE_SHORT[MODE_COUNT] = {
    "SCOPE", "SPECTRUM", "FREQ METER", "SIGNAL GEN"
};

static Mode g_mode     = MODE_SCOPE;
static bool g_running  = true;          // RUN / HOLD
static bool g_needClear = true;         // 切模式时清屏

// ---------- 底栏按键图例（平行数组，避免自定义 struct 触发 Arduino 原型生成问题）----------
static const char* const LEG_SCOPE_K[] = {"1-0", "Q-Y", "A-D",  "F",   "G/H", "J"};
static const char* const LEG_SCOPE_V[] = {"V/div", "TIME", "TRIG", "EDGE", "LEVEL", "AVG"};
static const char* const LEG_SPEC_K[]  = {"1-0", "A", "Q"};
static const char* const LEG_SPEC_V[]  = {"dB/div", "PEAK", "CLEAR"};
static const char* const LEG_FREQ_K[]  = {"SPC", "Z"};
static const char* const LEG_FREQ_V[]  = {"RUN/HOLD", "RESET"};
static const char* const LEG_GEN_K[]   = {"1-6", "Q/W/E/A", "SPC"};
static const char* const LEG_GEN_V[]   = {"FREQ", "WAVE", "OUTPUT"};

// ---------- 采集缓冲 ----------
static int16_t g_samples[SAMPLE_N];

// ---------- 示波器状态 ----------
static const char* VDIV_LABEL[] = {
    "2mV", "5mV", "10mV", "20mV", "50mV", "0.1V", "0.2V", "0.5V", "1V", "2V", "5V"
};
static const uint8_t VDIV_SHIFT[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
static int g_vdivIdx = 5;

static const char* TDIV_LABEL[] = {
    "1ms", "2ms", "5ms", "10ms", "20ms", "50ms"
};
static const uint16_t TDIV_POINTS[] = { 16, 32, 80, 160, 256, 256 };
static int g_tdivIdx = 3;

enum TrigMode { TRIG_AUTO = 0, TRIG_NORM, TRIG_SINGLE };
static const char* TRIG_NAME[] = { "AUTO", "NORM", "SING" };
static TrigMode g_trigMode = TRIG_AUTO;
static int      g_trigLevel = 0;
static bool     g_trigRising = true;
static bool     g_trigFired = false;
static bool     g_average = false;

// ---------- 频谱状态 ----------
static float g_mag[FFT_N / 2];
static float g_peak[FFT_N / 2];
static bool  g_peakHold = false;
static int   g_dbDiv = 3;

// ---------- 频率计状态 ----------
static float g_freqHz = 0;
static float g_vpp = 0, g_vrms = 0, g_duty = 0;

// ---------- 信号发生器状态 ----------
static const int GEN_SR = 48000;
static const int FREQ_LIST[]  = { 100, 200, 500, 1000, 2000, 5000 };
static int g_genFreqIdx = 3;
static int g_genWave = 0;               // 0正弦 1方波 2三角 3锯齿
static bool g_genOn = false;
static int16_t g_waveTable[1024];
static int     g_waveLen = 96;

// ---------- 按键边沿检测 ----------
static bool g_prevKey[128];
static bool g_prevFn[5];

static bool keyHit(char c)
{
    uint8_t idx = (uint8_t)c;
    bool now = M5Cardputer.Keyboard.isKeyPressed(c);
    bool hit = now && !g_prevKey[idx];
    g_prevKey[idx] = now;
    return hit;
}

// M5Cardputer 1.1.1 不解析 Fn 层（KeysState 没有 f1~f4 字段），
// Fn 只置 fn=true，数字键仍以原字符出现在 word 里。
static const char FN_KEY[5] = { 0, '1', '2', '3', '4' };

static bool fnHit(int n)
{
    bool now = M5Cardputer.Keyboard.keysState().fn
            && M5Cardputer.Keyboard.isKeyPressed(FN_KEY[n]);
    bool hit = now && !g_prevFn[n];
    g_prevFn[n] = now;
    return hit;
}

// ============================================================
// FFT：128 点 radix-2，原地运算，零外部依赖
// 用分离的实部/虚部数组，避免 Arduino 自动原型生成与自定义 struct 冲突
// ============================================================
static void fft128(float* re, float* im)
{
    const int n = FFT_N;
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float tr = re[i]; re[i] = re[j]; re[j] = tr;
            float ti = im[i]; im[i] = im[j]; im[j] = ti;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        float ang = -2.0f * PI_F / len;
        float wlr = cosf(ang), wli = sinf(ang);
        for (int i = 0; i < n; i += len) {
            float wr = 1.0f, wi = 0.0f;
            for (int j = 0; j < len / 2; j++) {
                int a = i + j, b = i + j + len / 2;
                float tr = re[b] * wr - im[b] * wi;
                float ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr; im[b] = im[a] - ti;
                re[a] += tr;       im[a] += ti;
                float nwr = wr * wlr - wi * wli;
                wi = wr * wli + wi * wlr;
                wr = nwr;
            }
        }
    }
}

// ============================================================
// 显示辅助
// ============================================================
static inline uint16_t accent() { return C_ACC[g_mode]; }

// 悬浮小徽章：圆角底 + 单色文字
static void badge(int x, int y, const char* s, uint16_t fg)
{
    auto& d = g_canvas;
    d.setTextSize(1);
    int w = d.textWidth(s) + 8;
    d.fillRoundRect(x, y, w, 12, 3, C_PANEL2);
    d.setTextColor(fg, C_PANEL2);
    d.drawString(s, x + 4, y + 2);
}

static void drawPlotBackground()
{
    auto& d = g_canvas;
    d.fillRect(0, PLOT_TOP, SCREEN_W, PLOT_H, C_BG);
    for (int i = 0; i <= 4; i++) {
        int y = PLOT_TOP + i * (PLOT_H - 1) / 4;
        d.drawFastHLine(0, y, SCREEN_W, i == 2 ? C_AXIS : C_GRID);
    }
    for (int i = 0; i <= 8; i++) {
        int x = i * (SCREEN_W - 1) / 8;
        d.drawFastVLine(x, PLOT_TOP, PLOT_H, C_GRID);
    }
    d.drawRect(0, PLOT_TOP, SCREEN_W, PLOT_H, C_LINE);
}

static void drawTopBar()
{
    auto& d = g_canvas;
    uint16_t ac = accent();
    d.fillRect(0, 0, SCREEN_W, TOP_H, C_PANEL);
    d.drawFastHLine(0, TOP_H - 1, SCREEN_W, C_LINE);
    d.fillRect(0, 0, 3, TOP_H, ac);                  // 左侧主题色竖条

    // 四个模式指示块，当前模式高亮
    for (int i = 0; i < MODE_COUNT; i++)
        d.fillRect(9 + i * 10, 7, 7, 6, (i == g_mode) ? ac : C_GRID);

    d.setTextSize(1);
    d.setTextColor(C_TEXT, C_PANEL);
    d.drawString(MODE_SHORT[g_mode], 52, 6);
    d.setTextColor(C_DIM, C_PANEL);
    d.drawString("Fn+1-4", 120, 6);

    // 状态胶囊：前三个模式 RUN/HOLD，发生器 ON/OFF
    bool on = (g_mode == MODE_GEN) ? g_genOn : g_running;
    const char* st = (g_mode == MODE_GEN) ? (on ? "ON" : "OFF")
                                         : (on ? "RUN" : "HOLD");
    uint16_t sc = on ? ac : C_WARN;
    d.fillRoundRect(176, 4, 36, 12, 3, sc);
    d.setTextDatum(middle_center);
    d.setTextColor(C_BG, sc);
    d.drawString(st, 194, 10);
    d.setTextDatum(TL_DATUM);

    // 电池读数降频：避免每帧 I2C 阻塞与读数抖动
    static int s_bat = -1, s_batTick = 0;
    if (s_batTick-- <= 0) { s_bat = M5.Power.getBatteryLevel(); s_batTick = 30; }
    char bb[10];
    snprintf(bb, sizeof(bb), "%d%%", s_bat);
    d.setTextColor(C_DIM, C_PANEL);
    d.setTextDatum(TR_DATUM);
    d.drawString(bb, 238, 10);
    d.setTextDatum(TL_DATUM);
}

// 底栏：3 列 x 2 行的按键图例胶囊
static void drawBottomBar(const char* const keys[], const char* const vals[], int n)
{
    auto& d = g_canvas;
    d.fillRect(0, FOOT_TOP, SCREEN_W, SCREEN_H - FOOT_TOP, C_PANEL);
    d.drawFastHLine(0, FOOT_TOP, SCREEN_W, C_LINE);
    d.setTextSize(1);
    for (int i = 0; i < n && i < 6; i++) {
        int col = i % 3, row = i / 3;
        int x = 4 + col * 78;
        int y = FOOT_TOP + 3 + row * 13;
        d.setTextColor(accent(), C_PANEL2);
        int kw = d.textWidth(keys[i]) + 6;
        d.fillRoundRect(x, y, kw, 11, 2, C_PANEL2);
        d.drawString(keys[i], x + 3, y + 2);
        d.setTextColor(C_DIM, C_PANEL);
        d.drawString(vals[i], x + kw + 4, y + 2);
    }
}

static void showBootScreen()
{
    auto& d = g_canvas;
    d.fillScreen(C_BG);
    d.drawRoundRect(6, 6, SCREEN_W - 12, SCREEN_H - 12, 8, C_LINE);
    for (int i = 0; i < MODE_COUNT; i++)
        d.fillRect(22 + i * 52, 16, 44, 3, C_ACC[i]);

    d.setTextDatum(middle_center);
    d.setTextSize(1);
    d.setTextColor(C_DIM, C_BG);
    d.drawString("M5STACK CARDPUTER", SCREEN_W / 2, 34);
    d.setTextSize(3);
    d.setTextColor(C_TEXT, C_BG);
    d.drawString("SCOPE", SCREEN_W / 2, 58);

    // 装饰正弦波
    int prev = 82;
    for (int x = 25; x < SCREEN_W - 24; x++) {
        float p = (x - 24) / (float)(SCREEN_W - 48);
        int y = 82 + (int)(sinf(p * 4.0f * PI_F) * 6.0f);
        d.drawLine(x - 1, prev, x, y, C_ACC[0]);
        prev = y;
    }

    d.setTextSize(1);
    d.setTextColor(C_DIM, C_BG);
    d.drawString("56-KEY AUDIO INSTRUMENT", SCREEN_W / 2, 100);
    d.setTextColor(C_TEXT, C_BG);
    d.drawString("Fn1 SCOPE  Fn2 FFT  Fn3 FREQ  Fn4 GEN", SCREEN_W / 2, 116);
    d.setTextDatum(TL_DATUM);
    g_canvas.pushSprite(0, 0);   // 离屏缓冲必须主动推送一次才能看到启动画面
    delay(900);
}

// ============================================================
// 模式 1：示波器
// ============================================================
static void drawScope()
{
    auto& d = g_canvas;
    uint16_t ac = accent();
    drawPlotBackground();

    int points = TDIV_POINTS[g_tdivIdx];
    if (points > SAMPLE_N) points = SAMPLE_N;
    int shift = VDIV_SHIFT[g_vdivIdx];

    // 触发：找边沿
    int start = 0;
    if (g_trigMode != TRIG_AUTO && points < SAMPLE_N) {
        for (int i = 1; i < SAMPLE_N - points; i++) {
            bool crossed = g_trigRising
                ? (g_samples[i-1] < g_trigLevel && g_samples[i] >= g_trigLevel)
                : (g_samples[i-1] > g_trigLevel && g_samples[i] <= g_trigLevel);
            if (crossed) { start = i; g_trigFired = true; break; }
        }
        if (!g_trigFired && g_trigMode == TRIG_SINGLE) g_running = false;
    }

    // 先算出整条曲线的 y 值
    static int16_t ybuf[SCREEN_W];
    for (int x = 0; x < SCREEN_W; x++) {
        int si = start + (x * points / SCREEN_W);
        if (si >= SAMPLE_N) si = SAMPLE_N - 1;
        int16_t v = g_samples[si];
        if (g_average) {
            int16_t acc = 0;
            for (int k = -2; k <= 2; k++) {
                int idx = si + k;
                if (idx < 0) idx = 0; if (idx >= SAMPLE_N) idx = SAMPLE_N - 1;
                acc += g_samples[idx];
            }
            v = acc / 5;
        }
        int y = PLOT_MID - (v >> shift);
        if (y < PLOT_TOP + 1) y = PLOT_TOP + 1;
        if (y > PLOT_BOTTOM - 1) y = PLOT_BOTTOM - 1;
        ybuf[x] = y;
    }

    // 波形到中轴之间的暗色填充，让曲线有体积感
    for (int x = 0; x < SCREEN_W; x += 2) {
        int y = ybuf[x];
        if (y < PLOT_MID) d.drawFastVLine(x, y, PLOT_MID - y, C_GLOW);
        else d.drawFastVLine(x, PLOT_MID, y - PLOT_MID, C_GLOW);
    }
    // 连续折线（v1.0 是逐列 1px 断点，看起来像虚线）
    for (int x = 1; x < SCREEN_W; x++)
        d.drawLine(x - 1, ybuf[x-1], x, ybuf[x], ac);

    // 触发电平虚线
    if (g_trigMode != TRIG_AUTO) {
        int ty = PLOT_MID - (g_trigLevel >> shift);
        if (ty < PLOT_TOP + 1) ty = PLOT_TOP + 1;
        if (ty > PLOT_BOTTOM - 1) ty = PLOT_BOTTOM - 1;
        for (int x = 0; x < SCREEN_W; x += 6)
            d.drawFastHLine(x, ty, 3, C_WARN);
    }

    // 悬浮 HUD：档位 / 时基 / 触发
    char b1[24], b2[24], b3[24];
    snprintf(b1, sizeof(b1), "%s/div", VDIV_LABEL[g_vdivIdx]);
    snprintf(b2, sizeof(b2), "%s/div", TDIV_LABEL[g_tdivIdx]);
    snprintf(b3, sizeof(b3), "%s %s", TRIG_NAME[g_trigMode],
             g_trigRising ? "/" : "\\");
    d.setTextSize(1);
    int w1 = d.textWidth(b1) + 8;
    int w3 = d.textWidth(b3) + 8;
    badge(4, PLOT_TOP + 3, b1, ac);
    badge(4 + w1 + 4, PLOT_TOP + 3, b2, C_TEXT);
    badge(SCREEN_W - w3 - 4, PLOT_TOP + 3, b3, C_WARN);

    // 底部测量条
    d.fillRect(0, PLOT_BOTTOM - 12, SCREEN_W, 12, C_PANEL);
    d.drawFastHLine(0, PLOT_BOTTOM - 12, SCREEN_W, C_LINE);
    char m[64];
    snprintf(m, sizeof(m), "Vpp %.2f   Vrms %.2f   %.0f Hz",
             g_vpp, g_vrms, g_freqHz);
    d.setTextSize(1);
    d.setTextColor(C_TEXT, C_PANEL);
    d.drawString(m, 5, PLOT_BOTTOM - 10);
}

// ============================================================
// 模式 2：频谱仪
// ============================================================
static void computeSpectrum()
{
    static float re[FFT_N], im[FFT_N];
    for (int i = 0; i < FFT_N; i++) {
        float w = 0.5f * (1.0f - cosf(2.0f * PI_F * i / (FFT_N - 1)));
        re[i] = (float)g_samples[i] * w;
        im[i] = 0.0f;
    }
    fft128(re, im);

    for (int k = 0; k < FFT_N / 2; k++) {
        float m = sqrtf(re[k] * re[k] + im[k] * im[k]) / (float)FFT_N;
        float db = 20.0f * log10f(m + 1e-6f);
        g_mag[k] = db;
        if (g_peakHold && db > g_peak[k]) g_peak[k] = db;
        else g_peak[k] -= 0.6f;
        if (g_peak[k] < -90.0f) g_peak[k] = -90.0f;
    }
}

static void drawSpectrum()
{
    auto& d = g_canvas;
    uint16_t ac = accent();
    drawPlotBackground();

    const int BARS = 32;                       // 64 bin 合并成 32 柱，视觉更清爽
    const int BW   = SCREEN_W / BARS;         // 7px
    const int base = PLOT_BOTTOM - 12;        // 柱底（下方留给频率刻度）
    const int maxH = base - PLOT_TOP - 16;    // 避开顶部徽章
    float dbPerPix = (0.5f + g_dbDiv * 0.5f);

    for (int b = 0; b < BARS; b++) {
        float db = g_mag[b*2] > g_mag[b*2+1] ? g_mag[b*2] : g_mag[b*2+1];
        int h = (int)((db + 90.0f) / dbPerPix);
        if (h < 0) h = 0;
        if (h > maxH) h = maxH;
        int x = b * BW + 1;
        int y = base - h;
        if (h > 0) {
            d.fillRect(x, y, BW - 2, h, C_BAR);
            d.fillRect(x, y, BW - 2, 2, ac);   // 亮色顶帽
        }
        if (g_peakHold) {
            int ph = (int)((g_peak[b*2] + 90.0f) / dbPerPix);
            if (ph > maxH) ph = maxH;
            if (ph > 0) d.fillRect(x, base - ph, BW - 2, 2, C_WARN);
        }
    }

    // 频率刻度带
    d.fillRect(0, PLOT_BOTTOM - 11, SCREEN_W, 11, C_PANEL);
    d.drawFastHLine(0, PLOT_BOTTOM - 11, SCREEN_W, C_LINE);
    d.setTextSize(1);
    d.setTextColor(C_DIM, C_PANEL);
    const char* ticks[] = {"0", "2k", "4k", "6k", "8k"};
    for (int i = 0; i < 5; i++)
        d.drawString(ticks[i], 3 + i * (SCREEN_W - 24) / 4, PLOT_BOTTOM - 9);

    // 悬浮 HUD
    char b1[32], b2[20];
    snprintf(b1, sizeof(b1), "0-8kHz  %ddB/div", (int)(dbPerPix * 2));
    snprintf(b2, sizeof(b2), "PEAK %s", g_peakHold ? "ON" : "OFF");
    d.setTextSize(1);
    int w2 = d.textWidth(b2) + 8;
    badge(4, PLOT_TOP + 3, b1, ac);
    badge(SCREEN_W - w2 - 4, PLOT_TOP + 3, b2, g_peakHold ? C_WARN : C_DIM);
}

// ============================================================
// 模式 3：频率计
// ============================================================
static void computeMeasurements()
{
    int16_t mn = g_samples[0], mx = g_samples[0];
    double sumSq = 0;
    for (int i = 0; i < SAMPLE_N; i++) {
        int16_t v = g_samples[i];
        if (v < mn) mn = v;
        if (v > mx) mx = v;
        sumSq += (double)v * v;
    }
    // 16-bit PCM 归一化到满量程 1.0（相对单位，非绝对电压）
    g_vpp  = (float)(mx - mn) / 65536.0f;
    g_vrms = sqrtf((float)(sumSq / SAMPLE_N)) / 32768.0f;

    int crossings = 0;
    int hyst = 3;
    int firstCross = -1, lastCross = -1;
    for (int i = 1; i < SAMPLE_N; i++) {
        if (g_samples[i-1] < -hyst && g_samples[i] >= -hyst) {
            bool valid = false;
            for (int j = i; j < i + 4 && j < SAMPLE_N; j++) {
                if (g_samples[j] > hyst) { valid = true; break; }
            }
            if (valid) {
                crossings++;
                if (firstCross < 0) firstCross = i;
                lastCross = i;
            }
        }
    }
    if (crossings >= 2) {
        float periodSamples = (float)(lastCross - firstCross) / (crossings - 1);
        g_freqHz = (float)SAMPLE_RATE / periodSamples;
        float mean = 0;
        for (int i = 0; i < SAMPLE_N; i++) mean += g_samples[i];
        mean /= SAMPLE_N;
        float amp = (mx - mn) / 2.0f;
        g_duty = amp > 0 ? 50.0f + (mean / amp) * 50.0f : 50.0f;
    } else {
        g_freqHz = 0;
        g_duty = 0;
    }
}

static void drawFreqMeter()
{
    auto& d = g_canvas;
    uint16_t ac = accent();
    d.fillRect(0, PLOT_TOP, SCREEN_W, PLOT_H, C_BG);
    d.drawRect(0, PLOT_TOP, SCREEN_W, PLOT_H, C_LINE);
    for (int i = 1; i < 8; i++)
        d.drawFastVLine(i * 30, PLOT_TOP, 10, C_GRID);

    d.setTextSize(1);
    d.setTextColor(C_DIM, C_BG);
    d.drawString("FREQUENCY", 6, PLOT_TOP + 4);
    d.setTextColor(C_ACC[MODE_SPECTRUM], C_BG);
    d.drawString("AUTO", SCREEN_W - 30, PLOT_TOP + 4);

    // 主读数：大号数字 + 单位
    char num[24], unit[8];
    if (g_freqHz >= 1000) {
        snprintf(num, sizeof(num), "%.2f", g_freqHz / 1000.0f);
        snprintf(unit, sizeof(unit), "kHz");
    } else {
        snprintf(num, sizeof(num), "%.1f", g_freqHz);
        snprintf(unit, sizeof(unit), "Hz");
    }
    d.setTextSize(3);
    d.setTextColor(ac, C_BG);
    int nw = d.textWidth(num);
    int nx = (SCREEN_W - nw - 24) / 2;
    if (nx < 6) nx = 6;
    d.drawString(num, nx, PLOT_TOP + 16);
    d.setTextSize(1);
    d.setTextColor(C_DIM, C_BG);
    d.drawString(unit, nx + nw + 4, PLOT_TOP + 36);

    // 三张读数卡片
    int cy = PLOT_TOP + 46, ch = 22, cw = 74;
    int cx[3] = {4, 83, 162};
    char cv[3][24];
    snprintf(cv[0], sizeof(cv[0]), "%.3f ms",
             g_freqHz > 0 ? 1000.0f / g_freqHz : 0);
    snprintf(cv[1], sizeof(cv[1]), "%.1f %%", g_duty);
    snprintf(cv[2], sizeof(cv[2]), "%.2f", g_vpp);
    const char* cl[3] = {"PERIOD", "DUTY", "Vpp"};
    d.setTextSize(1);
    for (int i = 0; i < 3; i++) {
        d.fillRoundRect(cx[i], cy, cw, ch, 4, C_PANEL);
        d.drawRoundRect(cx[i], cy, cw, ch, 4, C_LINE);
        d.setTextColor(C_DIM, C_PANEL);
        d.drawString(cl[i], cx[i] + 5, cy + 3);
        d.setTextColor(C_TEXT, C_PANEL);
        d.drawString(cv[i], cx[i] + 5, cy + 12);
    }

    // 输入电平条
    int by = PLOT_BOTTOM - 7;
    d.fillRect(6, by, SCREEN_W - 12, 3, C_PANEL2);
    int sw = (int)(g_vpp * (SCREEN_W - 12) * 3.0f);
    if (sw > SCREEN_W - 12) sw = SCREEN_W - 12;
    if (sw < 0) sw = 0;
    d.fillRect(6, by, sw, 3, ac);
}

// ============================================================
// 模式 4：信号发生器
// ============================================================
static void buildWaveTable()
{
    int freq = FREQ_LIST[g_genFreqIdx];
    g_waveLen = GEN_SR / freq;
    if (g_waveLen > 1024) g_waveLen = 1024;
    if (g_waveLen < 8) g_waveLen = 8;

    for (int i = 0; i < g_waveLen; i++) {
        float p = (float)i / g_waveLen;
        float v = 0;
        switch (g_genWave) {
            case 0: v = sinf(2.0f * PI_F * p); break;
            case 1: v = (p < 0.5f) ? 1.0f : -1.0f; break;
            case 2: v = 1.0f - 4.0f * fabsf(p - 0.5f); break;
            case 3: v = 2.0f * (p - floorf(p + 0.5f)); break;
        }
        g_waveTable[i] = (int16_t)(v * 9000.0f);
    }
}

static void startGen()
{
    buildWaveTable();
    M5.Speaker.setVolume(64);
    M5.Speaker.playRaw(g_waveTable, g_waveLen, GEN_SR, false, ~0u, 0);
    g_genOn = true;
}

static void stopGen()
{
    M5.Speaker.stop();
    g_genOn = false;
}

static void drawGen()
{
    auto& d = g_canvas;
    uint16_t ac = accent();
    d.fillRect(0, PLOT_TOP, SCREEN_W, PLOT_H, C_BG);
    d.drawRect(0, PLOT_TOP, SCREEN_W, PLOT_H, C_LINE);

    // 波形类型选择器：当前项高亮
    const char* wn[4] = {"SINE", "SQR", "TRI", "SAW"};
    d.setTextSize(1);
    for (int i = 0; i < 4; i++) {
        int x = 4 + i * 59;
        bool sel = (i == g_genWave);
        uint16_t bg = sel ? ac : C_PANEL2;
        d.fillRoundRect(x, PLOT_TOP + 3, 55, 12, 3, bg);
        d.setTextDatum(middle_center);
        d.setTextColor(sel ? C_BG : C_DIM, bg);
        d.drawString(wn[i], x + 27, PLOT_TOP + 9);
        d.setTextDatum(TL_DATUM);
    }

    // 两个周期的波形预览
    int mid = PLOT_TOP + 32;
    for (int i = 0; i <= 4; i++) {
        int y = mid - 14 + i * 7;
        d.drawFastHLine(0, y, SCREEN_W, i == 2 ? C_AXIS : C_GRID);
    }
    for (int i = 0; i <= 8; i++)
        d.drawFastVLine(i * 30, mid - 14, 28, C_GRID);

    int n = g_waveLen;
    int prevY = mid;
    for (int x = 0; x < SCREEN_W; x++) {
        int idx = (x * 2 * n) / SCREEN_W;
        if (idx >= n) idx = n - 1;
        int y = mid - (g_waveTable[idx] * 12) / 9000;
        if (y < mid - 14) y = mid - 14;
        if (y > mid + 14) y = mid + 14;
        if (x > 0) d.drawLine(x - 1, prevY, x, y, ac);
        prevY = y;
    }

    // 频率读数
    char f[16];
    snprintf(f, sizeof(f), "%d", FREQ_LIST[g_genFreqIdx]);
    d.setTextSize(2);
    d.setTextColor(ac, C_BG);
    int fw = d.textWidth(f);
    d.drawString(f, 8, PLOT_TOP + 48);
    d.setTextSize(1);
    d.setTextColor(C_DIM, C_BG);
    d.drawString("Hz", 8 + fw + 4, PLOT_TOP + 56);

    // 输出状态胶囊
    uint16_t oc = g_genOn ? ac : C_PANEL2;
    d.fillRoundRect(150, PLOT_TOP + 62, 82, 18, 4, oc);
    d.setTextDatum(middle_center);
    d.setTextColor(g_genOn ? C_BG : C_DIM, oc);
    d.drawString(g_genOn ? "OUTPUT ON" : "OUTPUT OFF", 191, PLOT_TOP + 71);
    d.setTextDatum(TL_DATUM);
}

// ============================================================
// 音频设备管理
// ============================================================
static void enterGenMode()
{
    if (M5.Mic.isEnabled()) M5.Mic.end();
    if (!M5.Speaker.isEnabled()) M5.Speaker.begin();
    g_needClear = true;
}

static void leaveGenMode()
{
    if (g_genOn) stopGen();
    M5.Speaker.end();
    if (!M5.Mic.isEnabled()) M5.Mic.begin();
    g_needClear = true;
}

// ============================================================
// 按键处理：示波器式固定映射
// ============================================================
static void handleKeys()
{
    if (fnHit(1) && g_mode != MODE_SCOPE) {
        if (g_mode == MODE_GEN) leaveGenMode();
        g_mode = MODE_SCOPE; g_needClear = true;
    }
    if (fnHit(2) && g_mode != MODE_SPECTRUM) {
        if (g_mode == MODE_GEN) leaveGenMode();
        g_mode = MODE_SPECTRUM; g_needClear = true;
    }
    if (fnHit(3) && g_mode != MODE_FREQ) {
        if (g_mode == MODE_GEN) leaveGenMode();
        g_mode = MODE_FREQ; g_needClear = true;
    }
    if (fnHit(4) && g_mode != MODE_GEN) {
        enterGenMode();
        g_mode = MODE_GEN; g_needClear = true;
    }

    // getKey() 不区分 Fn 层，按住 Fn 时数字键仍会被 isKeyPressed 命中，
    // 这里屏蔽所有普通键动作，只保留上面的模式切换。
    if (M5Cardputer.Keyboard.keysState().fn) return;

    bool spaceNow = keyHit(' ');
    if (spaceNow && g_mode != MODE_GEN) {
        g_running = !g_running;
        if (g_running) g_trigFired = false;
    }

    if (keyHit('z')) {
        switch (g_mode) {
            case MODE_SCOPE:
                g_vdivIdx = 5; g_tdivIdx = 3; g_trigMode = TRIG_AUTO;
                g_trigLevel = 0; g_average = false; break;
            case MODE_SPECTRUM:
                g_dbDiv = 3; g_peakHold = false; break;
            case MODE_GEN:
                stopGen(); g_genFreqIdx = 3; g_genWave = 0; buildWaveTable(); break;
            default: break;
        }
    }

    switch (g_mode) {
        case MODE_SCOPE: {
            static const char* vkeys = "1234567890";
            for (int i = 0; i < 10; i++) {
                if (keyHit(vkeys[i])) { g_vdivIdx = i; break; }
            }
            if (keyHit('-') && g_vdivIdx > 0) g_vdivIdx--;
            if (keyHit('=') && g_vdivIdx < 10) g_vdivIdx++;

            static const char* tkeys = "qwerty";
            for (int i = 0; i < 6; i++) {
                if (keyHit(tkeys[i])) { g_tdivIdx = i; break; }
            }

            if (keyHit('a')) g_trigMode = TRIG_AUTO;
            if (keyHit('s')) g_trigMode = TRIG_NORM;
            if (keyHit('d')) g_trigMode = TRIG_SINGLE;
            if (keyHit('f')) g_trigRising = !g_trigRising;
            if (keyHit('g')) g_trigLevel -= 8;
            if (keyHit('h')) g_trigLevel += 8;
            if (keyHit('j')) g_average = !g_average;
            break;
        }

        case MODE_SPECTRUM: {
            static const char* vkeys = "1234567890";
            for (int i = 0; i < 10; i++) {
                if (keyHit(vkeys[i])) { g_dbDiv = i % 8; break; }
            }
            if (keyHit('a')) g_peakHold = !g_peakHold;
            if (keyHit('q')) { for (int i = 0; i < FFT_N/2; i++) g_peak[i] = -90; }
            break;
        }

        case MODE_FREQ:
            break;

        case MODE_GEN: {
            static const char* fkeys = "123456";
            for (int i = 0; i < 6; i++) {
                if (keyHit(fkeys[i])) {
                    g_genFreqIdx = i;
                    if (g_genOn) { stopGen(); startGen(); }
                    break;
                }
            }
            if (keyHit('q')) { g_genWave = 0; if (g_genOn) { stopGen(); startGen(); } }
            if (keyHit('w')) { g_genWave = 1; if (g_genOn) { stopGen(); startGen(); } }
            if (keyHit('e')) { g_genWave = 2; if (g_genOn) { stopGen(); startGen(); } }
            if (keyHit('a')) { g_genWave = 3; if (g_genOn) { stopGen(); startGen(); } }
            if (spaceNow) {
                if (g_genOn) stopGen(); else startGen();
            }
            break;
        }
        default: break;
    }
}

// ============================================================
// setup / loop
// ============================================================
void setup()
{
    auto cfg = M5.config();
    cfg.serial_baudrate = 115200;   // M5Unified 默认 0（不启 Serial），显式打开以便输出自检
    M5Cardputer.begin(cfg, true);

    auto& scr = M5.Display;
    // M5GFX 对 Cardputer 的默认 rotation=0 本身就是横屏 240x135。
    scr.setRotation(0);
    scr.setTextDatum(TL_DATUM);

    // 离屏缓冲：整帧在内存里画完再一次性推送，消除闪烁
    g_canvas.setPsram(false);            // 板卡 PSRAM=Disabled，改用内部 RAM（约 64KB）
    g_canvas.setColorDepth(16);          // RGB565
    g_canvas.createSprite(SCREEN_W, SCREEN_H);
    g_canvas.setTextDatum(TL_DATUM);

    Serial.printf("[Scope] rotation=%d panel=%dx%d canvas=%s %dx%d buf=%p\n",
                  scr.getRotation(), scr.width(), scr.height(),
                  g_canvas.getBuffer() ? "OK" : "FAIL",
                  g_canvas.width(), g_canvas.height(),
                  g_canvas.getBuffer());

    // 麦克风与扬声器互斥：先关扬声器
    M5.Speaker.end();
    M5.Mic.begin();

    memset(g_peak, 0, sizeof(g_peak));
    for (int i = 0; i < FFT_N / 2; i++) g_peak[i] = -90;

    buildWaveTable();
    showBootScreen();
    g_canvas.fillScreen(C_BG);
    g_canvas.pushSprite(0, 0);
}

void loop()
{
    M5Cardputer.update();
    handleKeys();

    // 串口截图：收到 's' 就把当前帧缓冲以 SCP1 头 + RGB565 原始像素发回。
    // 用于无屏幕时还原真实界面（PC 端把 240x135 RGB565 转成 PNG）。
    if (Serial.available()) {
        int c = Serial.read();
        if (c == 's') {
            const uint8_t hdr[4] = { 'S', 'C', 'P', '1' };
            Serial.write(hdr, 4);
            Serial.write((const uint8_t*)g_canvas.getBuffer(),
                         SCREEN_W * SCREEN_H * 2);
            Serial.flush();
        } else if (c >= '1' && c <= '4') {
            // 调试用：串口发 1..4 切模式，方便无按键时逐模式截图
            Mode m = (Mode)(c - '1');
            if (m != g_mode) {
                if (g_mode == MODE_GEN) leaveGenMode();
                if (m == MODE_GEN) enterGenMode();
                g_mode = m;
                g_needClear = true;
            }
        }
    }

    // 轻量心跳：串口 115200 每 50 帧一行，确认主循环持续运行 + 显示状态
    static uint32_t s_frames = 0;
    if (++s_frames % 50 == 0) {
        Serial.printf("[Scope] frame=%lu rot=%d panel=%dx%d canvas=%s %dx%d\n",
                      (unsigned long)s_frames, M5.Display.getRotation(),
                      M5.Display.width(), M5.Display.height(),
                      g_canvas.getBuffer() ? "OK" : "FAIL",
                      g_canvas.width(), g_canvas.height());
    }

    if (g_needClear) {
        g_canvas.fillScreen(C_BG);
        g_needClear = false;
    }

    if (g_mode == MODE_GEN) {
        drawTopBar();
        drawGen();
        drawBottomBar(LEG_GEN_K, LEG_GEN_V, 3);
        g_canvas.pushSprite(0, 0);
        delay(30);
        return;
    }

    // 采集一帧（record 阻塞，约 16ms）
    if (g_running && M5.Mic.isEnabled()) {
        M5.Mic.record(g_samples, SAMPLE_N, SAMPLE_RATE);
        computeMeasurements();
        if (g_mode == MODE_SPECTRUM) computeSpectrum();
    }

    drawTopBar();

    switch (g_mode) {
        case MODE_SCOPE:
            drawScope();
            drawBottomBar(LEG_SCOPE_K, LEG_SCOPE_V, 6);
            break;
        case MODE_SPECTRUM:
            drawSpectrum();
            drawBottomBar(LEG_SPEC_K, LEG_SPEC_V, 3);
            break;
        case MODE_FREQ:
            drawFreqMeter();
            drawBottomBar(LEG_FREQ_K, LEG_FREQ_V, 2);
            break;
        default: break;
    }

    g_canvas.pushSprite(0, 0);
}
