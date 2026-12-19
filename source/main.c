// Haxball Wii - homebrew (libogc / GX)
// Multijugador local con hasta 4 Wiimotes (sostenidas en horizontal).
// Menu: JUGAR / OPCIONES / SALIR

#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <wiiuse/wpad.h>
#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_FIFO_SIZE (256 * 1024)

// 1 = mostrar mensajes de arranque (solo para diagnosticar), 0 = ocultos
#define DEBUG_ARRANQUE 0

static void step(const char *m) {
#if DEBUG_ARRANQUE
    printf("%s\n", m);
    for (int i = 0; i < 90; i++) VIDEO_WaitVSync();
#else
    (void)m;
    for (int i = 0; i < 15; i++) VIDEO_WaitVSync(); // pausa corta, sin texto
#endif
}

// ------------------------------------------------------------------
//  Video / GX
// ------------------------------------------------------------------
static void *xfb[2] = { NULL, NULL };
static int fb = 0;
static GXRModeObj *rmode = NULL;

static void initVideo(void) {
    VIDEO_Init();
    rmode = VIDEO_GetPreferredMode(NULL);
    xfb[0] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
    xfb[1] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
    console_init(xfb[0], 20, 20, rmode->fbWidth, rmode->xfbHeight,
                 rmode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(rmode);
    VIDEO_SetNextFramebuffer(xfb[fb]);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (rmode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
    printf("\x1b[2;0H");
    step("1 - video listo");

    void *fifo = memalign(32, DEFAULT_FIFO_SIZE);
    memset(fifo, 0, DEFAULT_FIFO_SIZE);
    GX_Init(fifo, DEFAULT_FIFO_SIZE);
    step("2 - GX_Init listo");

    GXColor bg = { 24, 28, 34, 255 };
    GX_SetCopyClear(bg, 0x00ffffff);

    f32 yscale = GX_GetYScaleFactor(rmode->efbHeight, rmode->xfbHeight);
    u32 xfbHeight = GX_SetDispCopyYScale(yscale);
    GX_SetScissor(0, 0, rmode->fbWidth, rmode->efbHeight);
    GX_SetDispCopySrc(0, 0, rmode->fbWidth, rmode->efbHeight);
    GX_SetDispCopyDst(rmode->fbWidth, xfbHeight);
    GX_SetCopyFilter(rmode->aa, rmode->sample_pattern, GX_TRUE, rmode->vfilter);
    GX_SetFieldMode(rmode->field_rendering,
                    ((rmode->viHeight == 2 * rmode->xfbHeight) ? GX_ENABLE : GX_DISABLE));
    GX_SetCullMode(GX_CULL_NONE);
    GX_SetViewport(0, 0, rmode->fbWidth, rmode->efbHeight, 0, 1);
    GX_CopyDisp(xfb[fb], GX_TRUE);
    GX_SetDispCopyGamma(GX_GM_1_0);

    // Solo dibujamos formas 2D con color
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XY, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetNumChans(1);
    GX_SetNumTexGens(0);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);

    // Pantalla logica de 640x480
    Mtx44 proj;
    guOrtho(proj, 0, 480, 0, 640, 0, 300);
    GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
    Mtx mv;
    guMtxIdentity(mv);
    GX_LoadPosMtxImm(mv, GX_PNMTX0);
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);

    // Transparencia (sombras, brillos)
    GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    step("3 - configuracion GX completa");
}

static void present(void) {
    GX_SetColorUpdate(GX_TRUE);
    GX_CopyDisp(xfb[fb], GX_TRUE);
    GX_DrawDone();
    fb ^= 1;
    VIDEO_SetNextFramebuffer(xfb[fb]);
    VIDEO_Flush();
    VIDEO_WaitVSync();
}

// ------------------------------------------------------------------
//  Colores y primitivas de dibujo
// ------------------------------------------------------------------
#define COL(r, g, b) ((GXColor){ r, g, b, 255 })
static const GXColor C_WHITE  = { 245, 245, 245, 255 };
static const GXColor C_BLACK  = { 15, 15, 15, 255 };
static const GXColor C_RED    = { 229, 86, 86, 255 };
static const GXColor C_BLUE   = { 86, 137, 229, 255 };
static const GXColor C_YELLOW = { 250, 215, 70, 255 };
static const GXColor C_GREY   = { 160, 168, 160, 255 };
static const GXColor C_LINE   = { 199, 230, 189, 255 };
static const GXColor C_NET    = { 66, 84, 58, 255 };
static const GXColor C_NETLN  = { 118, 140, 106, 255 };
static const GXColor C_SHADOW = { 0, 0, 0, 80 };
static const GXColor C_GLOSS  = { 255, 255, 255, 14 };

static u8 clamp8(float v) { return v < 0 ? 0 : (v > 255 ? 255 : (u8)v); }
static GXColor shade(GXColor c, float k) {
    GXColor r = { clamp8(c.r * k), clamp8(c.g * k), clamp8(c.b * k), c.a };
    return r;
}

static void rectG(float x, float y, float w, float h, GXColor top, GXColor bot) {
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position2f32(x, y);         GX_Color4u8(top.r, top.g, top.b, top.a);
    GX_Position2f32(x + w, y);     GX_Color4u8(top.r, top.g, top.b, top.a);
    GX_Position2f32(x + w, y + h); GX_Color4u8(bot.r, bot.g, bot.b, bot.a);
    GX_Position2f32(x, y + h);     GX_Color4u8(bot.r, bot.g, bot.b, bot.a);
    GX_End();
}

static void rect(float x, float y, float w, float h, GXColor c) { rectG(x, y, w, h, c, c); }

#define SEGS 28
static int segFor(float r) {          // mas segmentos cuanto mas grande es el circulo
    int n = 20 + (int)(r * 0.8f);
    return n > 72 ? 72 : n;
}

// Borde suave: una franja de pocos pixeles que se desvanece (quita el efecto de escalera)
static void softRim(float cx, float cy, float r, float w, GXColor c, int n) {
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT0, 2 * (n + 1));
    for (int i = 0; i <= n; i++) {
        float a = 2.0f * (float)M_PI * i / n;
        float ca = cosf(a), sa = sinf(a);
        GX_Position2f32(cx + ca * r, cy + sa * r);
        GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position2f32(cx + ca * (r + w), cy + sa * (r + w));
        GX_Color4u8(c.r, c.g, c.b, 0);
    }
    GX_End();
}

static void circle(float cx, float cy, float r, GXColor c) {
    int n = segFor(r);
    GX_Begin(GX_TRIANGLEFAN, GX_VTXFMT0, n + 2);
    GX_Position2f32(cx, cy); GX_Color4u8(c.r, c.g, c.b, c.a);
    for (int i = 0; i <= n; i++) {
        float a = 2.0f * (float)M_PI * i / n;
        GX_Position2f32(cx + cosf(a) * r, cy + sinf(a) * r);
        GX_Color4u8(c.r, c.g, c.b, c.a);
    }
    GX_End();
    softRim(cx, cy, r, 1.2f, c, n);
}

// Esfera con volumen: centro claro desplazado hacia arriba-izquierda, borde oscuro
static void sphere(float cx, float cy, float r, GXColor light, GXColor dark) {
    int n = segFor(r);
    GX_Begin(GX_TRIANGLEFAN, GX_VTXFMT0, n + 2);
    GX_Position2f32(cx - r * 0.35f, cy - r * 0.35f);
    GX_Color4u8(light.r, light.g, light.b, light.a);
    for (int i = 0; i <= n; i++) {
        float a = 2.0f * (float)M_PI * i / n;
        GX_Position2f32(cx + cosf(a) * r, cy + sinf(a) * r);
        GX_Color4u8(dark.r, dark.g, dark.b, dark.a);
    }
    GX_End();
    softRim(cx, cy, r, 1.2f, dark, n);
}

static void ngon(float cx, float cy, float r, int n, GXColor c, float rot) {
    GX_Begin(GX_TRIANGLEFAN, GX_VTXFMT0, n + 2);
    GX_Position2f32(cx, cy); GX_Color4u8(c.r, c.g, c.b, c.a);
    for (int i = 0; i <= n; i++) {
        float a = 2.0f * (float)M_PI * i / n - (float)M_PI / 2 + rot;
        GX_Position2f32(cx + cosf(a) * r, cy + sinf(a) * r);
        GX_Color4u8(c.r, c.g, c.b, c.a);
    }
    GX_End();
}

#define RSEG 48
static void ring(float cx, float cy, float r, float t, GXColor c) {
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT0, 2 * (RSEG + 1));
    for (int i = 0; i <= RSEG; i++) {
        float a = 2.0f * (float)M_PI * i / RSEG;
        float ca = cosf(a), sa = sinf(a);
        GX_Position2f32(cx + ca * (r + t / 2), cy + sa * (r + t / 2));
        GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position2f32(cx + ca * (r - t / 2), cy + sa * (r - t / 2));
        GX_Color4u8(c.r, c.g, c.b, c.a);
    }
    GX_End();
    softRim(cx, cy, r + t / 2, 1.2f, c, RSEG);
    softRim(cx, cy, r - t / 2, -1.2f, c, RSEG);
}

// Arco parcial (barra de carga): frac de 0 a 1, empieza arriba y gira a la derecha
static void arc(float cx, float cy, float r, float t, float frac, GXColor c) {
    if (frac <= 0) return;
    if (frac > 1) frac = 1;
    int n = (int)(RSEG * frac);
    if (n < 2) n = 2;
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT0, 2 * (n + 1));
    for (int i = 0; i <= n; i++) {
        float a = -(float)M_PI / 2 + 2.0f * (float)M_PI * frac * i / n;
        float ca = cosf(a), sa = sinf(a);
        GX_Position2f32(cx + ca * (r + t / 2), cy + sa * (r + t / 2));
        GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position2f32(cx + ca * (r - t / 2), cy + sa * (r - t / 2));
        GX_Color4u8(c.r, c.g, c.b, c.a);
    }
    GX_End();
}

// Fuente 5x7: A-Z, 0-9, ':', '-', '!', '>', '<'
static const u8 font[43][7] = {
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, // A
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, // B
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, // C
    {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E}, // D
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, // E
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, // F
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, // G
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, // H
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, // I
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, // J
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, // K
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, // L
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, // M
    {0x11,0x11,0x19,0x15,0x13,0x11,0x11}, // N
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, // O
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, // P
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, // Q
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, // R
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, // S
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, // T
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, // U
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, // V
    {0x11,0x11,0x11,0x15,0x15,0x15,0x0A}, // W
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, // X
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, // Y
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, // Z
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, // 0
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, // 1
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, // 2
    {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}, // 3
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, // 4
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, // 5
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, // 6
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, // 7
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, // 8
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, // 9
    {0x00,0x04,0x00,0x00,0x00,0x04,0x00}, // :
    {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}, // -
    {0x04,0x04,0x04,0x04,0x04,0x00,0x04}, // !
    {0x10,0x08,0x04,0x02,0x04,0x08,0x10}, // >
    {0x01,0x02,0x04,0x08,0x04,0x02,0x01}, // <
    {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}, // .
    {0x19,0x19,0x02,0x04,0x08,0x13,0x13}, // %
};

static int glyphIndex(char ch) {
    if (ch >= 'A' && ch <= 'Z') return ch - 'A';
    if (ch >= '0' && ch <= '9') return 26 + (ch - '0');
    switch (ch) {
        case ':': return 36;
        case '-': return 37;
        case '!': return 38;
        case '>': return 39;
        case '<': return 40;
        case '.': return 41;
        case '%': return 42;
    }
    return -1;
}

static void text(float x, float y, float s, const char *str, GXColor c) {
    for (; *str; str++, x += 6 * s) {
        int g = glyphIndex(*str);
        if (g < 0) continue;
        for (int row = 0; row < 7; row++)
            for (int col = 0; col < 5; col++)
                if (font[g][row] & (0x10 >> col))
                    rect(x + col * s, y + row * s, s, s, c);
    }
}

static float textWidth(const char *str, float s) { return strlen(str) * 6 * s - s; }
static void textCenter(float y, float s, const char *str, GXColor c) {
    text(320.0f - textWidth(str, s) / 2.0f, y, s, str, c);
}
static void textS(float x, float y, float s, const char *str, GXColor c) {
    text(x + s * 0.5f, y + s * 0.5f, s, str, C_BLACK);
    text(x, y, s, str, c);
}
static void textCenterS(float y, float s, const char *str, GXColor c) {
    textS(320.0f - textWidth(str, s) / 2.0f, y, s, str, c);
}

// ------------------------------------------------------------------
//  Juego
// ------------------------------------------------------------------
typedef struct {
    const char *name;
    float fl, fr, ft, fb;       // limites del campo
    float gh, depth;            // mitad de la abertura del arco y profundidad
    GXColor grass, bgTop, bgBot, line;
    float accel, pdamp, bdamp;  // fisica propia de cada cancha
    int nObs;
    float obs[4][3];            // obstaculos: dx, dy, radio (respecto al centro)
    float rest;                 // rebote base de la pelota (0 = usar 0,8)
    float ww, wh, zoom;         // mundo y zoom (0 = pantalla normal de 640x480)
} Field;

#define NFIELDS 11
static const Field FIELDS[NFIELDS] = {
    { "CLASICA", 45, 595, 88, 438, 60, 30,
      { 113, 140, 90, 255 }, { 66, 86, 60, 255 }, { 40, 56, 40, 255 }, { 199, 230, 189, 255 },
      0.42f, 0.90f, 0.992f, 0, { { 0, 0, 0 } }, 0.8f, 0, 0, 0 },
    { "GRANDE", 36, 604, 78, 446, 68, 24,
      { 104, 134, 86, 255 }, { 58, 80, 56, 255 }, { 34, 50, 36, 255 }, { 199, 230, 189, 255 },
      0.42f, 0.90f, 0.992f, 0, { { 0, 0, 0 } }, 0.8f, 0, 0, 0 },
    { "PEQUENA", 130, 510, 128, 388, 45, 30,
      { 120, 146, 96, 255 }, { 70, 90, 62, 255 }, { 42, 58, 42, 255 }, { 199, 230, 189, 255 },
      0.42f, 0.90f, 0.992f, 0, { { 0, 0, 0 } }, 0.8f, 0, 0, 0 },
    { "HIELO", 45, 595, 88, 438, 60, 30,
      { 168, 200, 224, 255 }, { 96, 118, 140, 255 }, { 52, 66, 84, 255 }, { 240, 248, 255, 255 },
      0.17f, 0.965f, 0.9985f, 0, { { 0, 0, 0 } }, 0.8f, 0, 0, 0 },
    { "OBSTACULOS", 45, 595, 88, 438, 60, 30,
      { 108, 134, 96, 255 }, { 62, 82, 62, 255 }, { 38, 52, 40, 255 }, { 199, 230, 189, 255 },
      0.42f, 0.90f, 0.992f, 4,
      { { -130, 0, 18 }, { 130, 0, 18 }, { 0, -100, 16 }, { 0, 100, 16 } }, 0.8f, 0, 0, 0 },
    { "ARENA", 45, 595, 88, 438, 60, 30,
      { 214, 186, 120, 255 }, { 150, 126, 84, 255 }, { 96, 76, 48, 255 }, { 245, 232, 200, 255 },
      0.52f, 0.86f, 0.986f, 0, { { 0, 0, 0 } }, 0.65f, 0, 0, 0 },
    { "NOCHE", 45, 595, 88, 438, 60, 30,
      { 46, 92, 72, 255 }, { 16, 22, 38, 255 }, { 8, 10, 20, 255 }, { 170, 210, 255, 255 },
      0.42f, 0.90f, 0.992f, 0, { { 0, 0, 0 } }, 0.8f, 0, 0, 0 },
    { "FUTSAL", 80, 560, 105, 415, 50, 26,
      { 196, 150, 96, 255 }, { 60, 80, 110, 255 }, { 30, 40, 64, 255 }, { 255, 255, 255, 255 },
      0.42f, 0.90f, 0.990f, 0, { { 0, 0, 0 } }, 0.92f, 0, 0, 0 },
    { "ESPACIO", 45, 595, 88, 438, 60, 30,
      { 62, 54, 112, 255 }, { 16, 12, 38, 255 }, { 6, 4, 18, 255 }, { 200, 190, 255, 255 },
      0.2f, 0.955f, 0.9993f, 0, { { 0, 0, 0 } }, 0.97f, 0, 0, 0 },
    { "LAVA", 45, 595, 88, 438, 60, 30,
      { 98, 46, 40, 255 }, { 70, 24, 12, 255 }, { 26, 8, 6, 255 }, { 255, 190, 120, 255 },
      0.42f, 0.90f, 0.992f, 4,
      { { -90, -90, 16 }, { 90, -90, 16 }, { -90, 90, 16 }, { 90, 90, 16 } }, 0.85f, 0, 0, 0 },
    { "ESTADIO", 60, 1060, 110, 540, 75, 40,
      { 96, 132, 84, 255 }, { 54, 78, 52, 255 }, { 30, 46, 32, 255 }, { 205, 235, 195, 255 },
      0.42f, 0.90f, 0.992f, 0, { { 0, 0, 0 } }, 0.8f, 1120, 600, 0.8f },
};
static const Field *cur = &FIELDS[0];

#define FL (cur->fl)
#define FR (cur->fr)
#define FT (cur->ft)
#define FB (cur->fb)
#define CX ((cur->fl + cur->fr) * 0.5f)
#define CY ((cur->ft + cur->fb) * 0.5f)
#define GT (CY - cur->gh)
#define GB (CY + cur->gh)
#define GDEPTH (cur->depth)

#define PLAYER_R 11.0f
#define BALL_R (ballR)
#define POST_R 5.0f
#define KICK 7.0f
#define POWER_MULT 1.7f
static float ballR = 9.0f;   // radio del balon (cambia con el tamano elegido)
#define CHARGE_MS 500    // contacto necesario con el balon para el tiro especial (0,5 s)
#define STICK 0.09f      // cuanto "acompana" la pelota al jugador en contacto
#define CONTACT_EXTRA 26.0f  // distancia extra que cuenta como "contacto" para cargar el tiro
#define GRACE_MS 700         // tiempo que se aguanta la carga si la pelota se aleja un momento
#define KICK_REACH 8.0f      // alcance de la patada (desde el borde del jugador)

#define MAXP 10   // 5 por lado

typedef struct { float x, y, vx, vy, r, im; } Body;

enum { ST_MENU, ST_OPT, ST_CUST, ST_PLAY, ST_GOAL, ST_END };

static volatile bool running = true;
static int state = ST_MENU, menuSel = 0, optSel = 0, timer = 0;
static Body ball, pl[MAXP], post[4], obs[4];
static int nObs = 0;
static bool act[MAXP];
static int team[MAXP];
static int kickCool[MAXP];
static int score[2];
static int lastScorer = 0;
static float ballSpin = 0, ballAng = 0;
static int contactMs[MAXP], graceMs[MAXP], kickBuf[MAXP];
static bool kickSpec[MAXP];

// Personalizacion de jugadores
#define NICONS 24
static const char *ICON_NAMES[NICONS] = {
    "NUMERO", "ESTRELLA", "CORAZON", "RAYO", "CRUZ", "ROMBO", "CARITA", "FUTBOL",
    "MEXICO", "ARGENTINA", "COLOMBIA", "ESPANA", "CHILE", "PERU", "VENEZUELA", "BRASIL",
    "USA", "FRANCIA", "ALEMANIA", "ITALIA", "JAPON", "CORONA", "CALAVERA", "SOL"
};
static const char CHARSET[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
static int iconIdx[MAXP] = { 0 };
static int pnum[MAXP] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };      // numero de camiseta (1 a 12)
static char pname[MAXP][9] = { "        ", "        ", "        ", "        ", "        ", "        ", "        ", "        ", "        ", "        " };
static int custPlayer = 0, custFocus = 0, custCursor = 0, iconScroll = 0;
static bool custEdit = false;
static u32 uiFrame = 0;

static void trimName(int p, char *out) {   // out: 9 bytes
    memcpy(out, pname[p], 8);
    out[8] = 0;
    int n = 8;
    while (n > 0 && out[n - 1] == ' ') out[--n] = 0;
}
static bool reqSpec[MAXP];   // la patada pendiente se pidio con el boton del tiro infinito

// Equipos y bots
static bool human[MAXP], isBot[MAXP];      // quien es persona (Wiimote) y quien es bot
static int botNum[MAXP];                    // numero que lleva cada bot
static bool botsOn = false;                 // rellenar con bots
static int perSide = 3;                     // jugadores por lado (1 a 5)
static int botLevel = 1;                    // 0 facil, 1 normal, 2 dificil, 3 experto
static int botLevelT[2] = { 1, 1 };         // nivel de cada equipo (por ahora el mismo para los dos)
static int humanTeam[4] = { 0, 1, 0, 1 };   // lado de cada Wiimote: 0 rojo, 1 azul
static int slotIdx[MAXP];                   // puesto de formacion de cada jugador
static int botTimer[MAXP];

// Saque: el equipo que NO saca no puede entrar al circulo central hasta que el otro toque la pelota
static bool kickoffActive = false;
static int kickoffTeam = 0;                 // 0 rojo, 1 azul
static int kickoffTimer = 0;
static float botTx[MAXP], botTy[MAXP];

// Mundo y camara (las canchas normales usan la pantalla de 640x480 sin zoom)
static float zoom = 1.0f, worldW = 640, worldH = 480, hudTop = 72;
static float camX = 0, camY = 0;

static void updateCamera(bool snap) {
    float vw = 640.0f / zoom, vh = 480.0f / zoom;
    float tx = ball.x - vw / 2, ty = ball.y - vh / 2;
    float mx = worldW - vw, my = worldH - vh;
    if (mx < 0) mx = 0;
    if (my < 0) my = 0;
    if (tx < 0) tx = 0;
    if (tx > mx) tx = mx;
    if (ty < 0) ty = 0;
    if (ty > my) ty = my;
    if (snap) { camX = tx; camY = ty; }
    else { camX += (tx - camX) * 0.10f; camY += (ty - camY) * 0.10f; }
}

// Opciones de partida
static const int TIME_OPTS[5] = { 3, 4, 5, 6, 0 }; // minutos, 0 = sin tiempo
static int fieldIdx = 0;
static int timeIdx = 0;
static int goalLimit = 5;                          // 1..10
static bool powerOn = false;                       // tiro potente
static bool curveOn = false;                       // tiro curvo
static bool infiniteOn = false;                    // potente infinito (con boton, sin carga)

// Ajustes de jugadores y balon (el indice 2 / NORMAL es el valor original)
static const int SPEED_OPTS[6] = { 60, 80, 100, 120, 140, 160 };    // velocidad (%)
static const int KICK_OPTS[6]  = { 50, 75, 100, 125, 150, 200 };    // fuerza de tiro (%)
static const int SIZE_OPTS[6]  = { 60, 80, 100, 130, 160, 200 };    // tamano del balon (%)
static const char *LEVEL_NAMES[5] = { "MINIMO", "BAJO", "NORMAL", "ALTO", "MAXIMO" };
static const float ENERGY_F[5] = { 4.0f, 2.0f, 1.0f, 0.5f, 0.2f }; // friccion de la pelota
static const float REST_M[5]   = { 0.45f, 0.75f, 1.0f, 1.2f, 1.3f }; // rebote de la pelota
#define NTEX 8
static const char *TEX_NAMES[NTEX] = {
    "CLASICO", "BASQUET", "TENIS", "BEISBOL", "DORADO", "PLATA", "FUEGO", "HIELO"
};
static int speedIdx = 2, slideIdx = 2, kickIdx = 2, energyIdx = 2, bounceIdx = 2, sizeIdx = 2, texIdx = 0;
static float effAccel = 0.42f, effPDamp = 0.90f, effBDamp = 0.992f, ballRest = 0.8f, kickMult = 1.0f;

// Reloj
static int remainMs = 0;
static bool sudden = false;
static u32 dtMs = 16;

static void onPower(void) { running = false; }
static void onWpadPower(s32 chan) { (void)chan; running = false; }

static int countConnected(void) {
    int n = 0;
    u32 type;
    for (int i = 0; i < 4; i++)
        if (WPAD_Probe(i, &type) == WPAD_ERR_NONE) n++;
    return n;
}

// Puestos de inicio de un equipo de n jugadores (k = 0..n-1).
// fx = fraccion del ancho de la cancha desde el centro, fy = desplazamiento vertical
static void formacion(int n, int k, float *fx, float *fy) {
    static const float F1[1][2] = { { 0.31f, 0 } };
    static const float F2[2][2] = { { 0.31f, -45 }, { 0.31f, 45 } };
    static const float F3[3][2] = { { 0.18f, 0 }, { 0.31f, -70 }, { 0.31f, 70 } };
    static const float F4[4][2] = { { 0.18f, -55 }, { 0.18f, 55 }, { 0.31f, -75 }, { 0.31f, 75 } };
    static const float F5[5][2] = { { 0.17f, -70 }, { 0.17f, 70 }, { 0.30f, 0 }, { 0.40f, -90 }, { 0.40f, 90 } };
    const float (*f)[2] = F5;
    if (n <= 1) f = F1; else if (n == 2) f = F2; else if (n == 3) f = F3; else if (n == 4) f = F4;
    if (k < 0) k = 0;
    if (n > 5) n = 5;
    if (k >= n) k = n - 1;
    *fx = f[k][0];
    *fy = f[k][1];
    float lim = (320.0f / zoom - 60.0f) / (FR - FL);   // que entre en la pantalla (estadio con zoom)
    if (*fx > lim) *fx = lim;
}

static void setKickoff(int t) {
    int cnt[2] = { 0, 0 };
    for (int i = 0; i < MAXP; i++) if (act[i]) cnt[team[i]]++;
    if (cnt[t] == 0) t = 1 - t;
    kickoffActive = (cnt[0] + cnt[1]) > 0 && cnt[t] > 0;
    kickoffTeam = t;
    kickoffTimer = 0;
}

// Mantiene a un jugador fuera del circulo central (el circulo mas su propio radio)
static void keepOutCenter(Body *p) {
    float R = (FB - FT) * 0.2f + p->r;
    float dx = p->x - CX, dy = p->y - CY;
    float d2 = dx * dx + dy * dy;
    if (d2 >= R * R) return;
    float d = sqrtf(d2);
    if (d < 0.001f) { dx = 1.0f; dy = 0; d = 1.0f; }
    p->x = CX + dx / d * R;
    p->y = CY + dy / d * R;
    float vn = (p->vx * dx + p->vy * dy) / d;       // quita la velocidad que lo empuja hacia el centro
    if (vn < 0) { p->vx -= vn * dx / d; p->vy -= vn * dy / d; }
}

static void resetPositions(void) {
    int cnt[2] = { 0, 0 }, idx[2] = { 0, 0 };
    float w = FR - FL;
    float hs = (FB - FT) / 350.0f;
    if (hs > 1.0f) hs = 1.0f;
    for (int i = 0; i < MAXP; i++) if (act[i]) cnt[team[i]]++;
    for (int i = 0; i < MAXP; i++) {
        if (!act[i]) continue;
        int t = team[i];
        float fx, fy;
        formacion(cnt[t], idx[t], &fx, &fy);
        slotIdx[i] = idx[t]++;
        pl[i].x = (t == 0) ? CX - fx * w : CX + fx * w;
        pl[i].y = CY + fy * hs;
        pl[i].vx = pl[i].vy = 0;
        kickCool[i] = 0;
        contactMs[i] = graceMs[i] = kickBuf[i] = 0;
        kickSpec[i] = false;
        reqSpec[i] = false;
        botTimer[i] = rand() % 12;   // cada bot arranca con un retraso distinto (el saque no siempre lo gana el mismo)
    }
    ball.x = CX; ball.y = CY; ball.vx = ball.vy = 0;
    ballSpin = 0;
}

static void startMatch(void) {
    u32 type;
    cur = &FIELDS[fieldIdx];
    {   // fisica efectiva: la cancha + los ajustes elegidos
        float d0 = cur->pdamp;
        float vmax = cur->accel * d0 / (1.0f - d0) * SPEED_OPTS[speedIdx] / 100.0f;
        effPDamp = d0 + (slideIdx - 2) * 0.03f;
        if (effPDamp < 0.70f) effPDamp = 0.70f;
        if (effPDamp > 0.985f) effPDamp = 0.985f;
        effAccel = vmax * (1.0f - effPDamp) / effPDamp;   // la velocidad maxima no cambia con el deslice
        effBDamp = 1.0f - (1.0f - cur->bdamp) * ENERGY_F[energyIdx];
        float baseRest = (cur->rest > 0) ? cur->rest : 0.8f;
        ballRest = baseRest * REST_M[bounceIdx];
        if (ballRest > 1.0f) ballRest = 1.0f;
        kickMult = KICK_OPTS[kickIdx] / 100.0f;
        ballR = 9.0f * SIZE_OPTS[sizeIdx] / 100.0f;
        // mundo y zoom de la cancha (las normales: pantalla completa, sin zoom)
        zoom = (cur->zoom > 0) ? cur->zoom : 1.0f;
        worldW = (cur->ww > 0) ? cur->ww : 640.0f;
        worldH = (cur->wh > 0) ? cur->wh : 480.0f;
        hudTop = 72.0f / zoom;
    }
    // Personas: cada Wiimote juega en el lado que eligio
    int hum[2] = { 0, 0 };
    for (int i = 0; i < MAXP; i++) { human[i] = false; isBot[i] = false; }
    for (int i = 0; i < 4; i++) {
        human[i] = (WPAD_Probe(i, &type) == WPAD_ERR_NONE);
        if (human[i]) { team[i] = humanTeam[i]; hum[team[i]]++; }
    }
    // Bots: rellenan los dos equipos hasta igualar el numero de jugadores por lado
    if (botsOn) {
        int n = perSide;
        if (hum[0] > n) n = hum[0];
        if (hum[1] > n) n = hum[1];
        for (int t = 0; t < 2; t++) {
            int need = n - hum[t];
            bool usado[14] = { false };
            for (int i = 0; i < 4; i++)
                if (human[i] && team[i] == t && pnum[i] >= 1 && pnum[i] <= 12) usado[pnum[i]] = true;
            for (int i = 0; i < MAXP && need > 0; i++) {
                if (human[i] || isBot[i]) continue;
                int num = 1;
                while (num <= 12 && usado[num]) num++;
                usado[num <= 12 ? num : 13] = true;
                isBot[i] = true; team[i] = t; botNum[i] = (num <= 12) ? num : 12; need--;
            }
        }
    }
    botLevelT[0] = botLevelT[1] = botLevel;   // nivel elegido en el menu para los dos equipos
    for (int i = 0; i < MAXP; i++) {
        act[i] = human[i] || isBot[i];
        pl[i].r = PLAYER_R; pl[i].im = 1.0f;
    }
    ball.r = BALL_R; ball.im = 2.0f;
    post[0] = (Body){ FL, GT, 0, 0, POST_R, 0 };
    post[1] = (Body){ FL, GB, 0, 0, POST_R, 0 };
    post[2] = (Body){ FR, GT, 0, 0, POST_R, 0 };
    post[3] = (Body){ FR, GB, 0, 0, POST_R, 0 };
    nObs = cur->nObs;
    for (int k = 0; k < nObs; k++)
        obs[k] = (Body){ CX + cur->obs[k][0], CY + cur->obs[k][1], 0, 0, cur->obs[k][2], 0 };
    score[0] = score[1] = 0;
    remainMs = TIME_OPTS[timeIdx] * 60000;
    sudden = false;
    resetPositions();
    setKickoff(rand() % 2);          // al empezar, saca un equipo al azar
    updateCamera(true);
    state = ST_PLAY;
}

static void collide(Body *a, Body *b, float rest) {
    float dx = b->x - a->x, dy = b->y - a->y;
    float rs = a->r + b->r;
    float d2 = dx * dx + dy * dy;
    if (d2 >= rs * rs || d2 < 0.0001f) return;
    float d = sqrtf(d2);
    float nx = dx / d, ny = dy / d;
    float tot = a->im + b->im;
    if (tot <= 0) return;
    float pen = rs - d;
    a->x -= nx * pen * a->im / tot; a->y -= ny * pen * a->im / tot;
    b->x += nx * pen * b->im / tot; b->y += ny * pen * b->im / tot;
    float rv = (b->vx - a->vx) * nx + (b->vy - a->vy) * ny;
    if (rv > 0) return;
    float j = -(1.0f + rest) * rv / tot;
    a->vx -= j * a->im * nx; a->vy -= j * a->im * ny;
    b->vx += j * b->im * nx; b->vy += j * b->im * ny;
}

// El balon NO puede salir de la cancha (solo entra a los arcos)
static void wallsBall(void) {
    Body *b = &ball;
    float r = b->r, rest = ballRest;
    bool mouth = (b->y > GT && b->y < GB);

    if (b->x - r < FL) {
        if (!mouth) { b->x = FL + r; if (b->vx < 0) b->vx = -b->vx * rest; }
        else if (b->x - r < FL - GDEPTH) { b->x = FL - GDEPTH + r; if (b->vx < 0) b->vx = -b->vx * rest; }
    }
    if (b->x + r > FR) {
        if (!mouth) { b->x = FR - r; if (b->vx > 0) b->vx = -b->vx * rest; }
        else if (b->x + r > FR + GDEPTH) { b->x = FR + GDEPTH - r; if (b->vx > 0) b->vx = -b->vx * rest; }
    }
    float top = FT, bot = FB;
    if (b->x < FL || b->x > FR) { top = GT; bot = GB; } // dentro del arco
    if (b->y - r < top) { b->y = top + r; if (b->vy < 0) b->vy = -b->vy * rest; }
    if (b->y + r > bot) { b->y = bot - r; if (b->vy > 0) b->vy = -b->vy * rest; }
}

// Los jugadores SI pueden salir de la cancha: solo los frena el borde de la pantalla
static void wallsPlayer(Body *p) {
    float r = p->r;
    float minX = r + 4, maxX = worldW - 4 - r, minY = hudTop + r, maxY = worldH - 4 - r;
    if (p->x < minX) { p->x = minX; if (p->vx < 0) p->vx = 0; }
    if (p->x > maxX) { p->x = maxX; if (p->vx > 0) p->vx = 0; }
    if (p->y < minY) { p->y = minY; if (p->vy < 0) p->vy = 0; }
    if (p->y > maxY) { p->y = maxY; if (p->vy > 0) p->vy = 0; }
}

// Tipos de expansion que informa WPAD_Probe
#define EXPT_NUNCHUK 1
#define EXPT_CLASSIC 2

static void stickXY(float ang, float mag, float *x, float *y) {
    if (mag < 0.2f) { *x = 0; *y = 0; return; }
    if (mag > 1.0f) mag = 1.0f;
    float r = ang * (float)M_PI / 180.0f;   // 0 = arriba, sentido horario
    *x = sinf(r) * mag;
    *y = -cosf(r) * mag;
}

// Lee el control del jugador i: Wiimote horizontal, Wiimote + Nunchuk o Classic Controller
static void readControls(int i, float *ax, float *ay, bool *kick, bool *spec) {
    u32 h = WPAD_ButtonsHeld(i), dn = WPAD_ButtonsDown(i);
    u32 type = 0;
    WPAD_Probe(i, &type);
    float x = 0, y = 0;
    u32 kmask, smask;   // patada normal / boton del tiro infinito

    if (type == EXPT_NUNCHUK) {
        WPADData *wd = WPAD_Data(i);
        if (wd) stickXY(wd->exp.nunchuk.js.ang, wd->exp.nunchuk.js.mag, &x, &y);
        kmask = WPAD_BUTTON_A | WPAD_NUNCHUK_BUTTON_Z;
        smask = WPAD_NUNCHUK_BUTTON_C | WPAD_BUTTON_B;   // infinito: C o B
    } else if (type == EXPT_CLASSIC) {
        WPADData *wd = WPAD_Data(i);
        if (wd) stickXY(wd->exp.classic.ljs.ang, wd->exp.classic.ljs.mag, &x, &y);
        if (h & WPAD_CLASSIC_BUTTON_LEFT)  x -= 1.0f;
        if (h & WPAD_CLASSIC_BUTTON_RIGHT) x += 1.0f;
        if (h & WPAD_CLASSIC_BUTTON_UP)    y -= 1.0f;
        if (h & WPAD_CLASSIC_BUTTON_DOWN)  y += 1.0f;
        float m = sqrtf(x * x + y * y);
        if (m > 1.0f) { x /= m; y /= m; }
        kmask = WPAD_CLASSIC_BUTTON_A | WPAD_CLASSIC_BUTTON_X | WPAD_CLASSIC_BUTTON_Y |
                WPAD_CLASSIC_BUTTON_ZL | WPAD_CLASSIC_BUTTON_ZR |
                WPAD_CLASSIC_BUTTON_FULL_L | WPAD_CLASSIC_BUTTON_FULL_R;
        smask = WPAD_CLASSIC_BUTTON_B;                   // infinito: B
    } else {
        // Wiimote sola en horizontal (1 y 2 a la derecha)
        //   WPAD ARRIBA = izquierda | ABAJO = derecha | DERECHA = arriba | IZQUIERDA = abajo
        x = ((h & WPAD_BUTTON_DOWN) ? 1.f : 0.f) - ((h & WPAD_BUTTON_UP) ? 1.f : 0.f);
        y = ((h & WPAD_BUTTON_LEFT) ? 1.f : 0.f) - ((h & WPAD_BUTTON_RIGHT) ? 1.f : 0.f);
        if (x != 0 && y != 0) { x *= 0.7071f; y *= 0.7071f; }
        kmask = WPAD_BUTTON_A | WPAD_BUTTON_B | WPAD_BUTTON_2;
        smask = WPAD_BUTTON_1;                           // infinito: 1
    }
    // Sin INFINITO, el boton especial es una patada normal
    if (!infiniteOn) { kmask |= smask; smask = 0; }

    *ax = x; *ay = y;
    *kick = (dn & kmask) != 0;
    *spec = (dn & smask) != 0;
}

// Botones recien pulsados para los menus (traduce Nunchuk y Classic a botones de Wiimote)
static u32 menuButtons(void) {
    u32 out = 0;
    for (int i = 0; i < 4; i++) {
        u32 d = WPAD_ButtonsDown(i);
        out |= d & 0xFFFF;
        if (d & WPAD_CLASSIC_BUTTON_UP)    out |= WPAD_BUTTON_UP;
        if (d & WPAD_CLASSIC_BUTTON_DOWN)  out |= WPAD_BUTTON_DOWN;
        if (d & WPAD_CLASSIC_BUTTON_LEFT)  out |= WPAD_BUTTON_LEFT;
        if (d & WPAD_CLASSIC_BUTTON_RIGHT) out |= WPAD_BUTTON_RIGHT;
        if (d & (WPAD_CLASSIC_BUTTON_A | WPAD_NUNCHUK_BUTTON_Z)) out |= WPAD_BUTTON_A;
        if (d & (WPAD_CLASSIC_BUTTON_B | WPAD_NUNCHUK_BUTTON_C)) out |= WPAD_BUTTON_B;
        if (d & WPAD_CLASSIC_BUTTON_HOME)  out |= WPAD_BUTTON_HOME;
    }
    return out;
}

// Gol: se comprueba en cada sub-paso para no perder goles si la pelota rebota
// en el fondo del arco y vuelve a salir dentro del mismo cuadro.
static void checkGoal(void) {
    if (state != ST_PLAY) return;
    // Con balon grande no cabe entero detras de la linea: se pide pasar hasta donde
    // el fondo del arco lo permite (con el balon normal sigue siendo la pelota entera).
    float goalT = BALL_R;
    if (goalT > GDEPTH - BALL_R - 3.0f) goalT = GDEPTH - BALL_R - 3.0f;
    if (goalT < 1.0f) goalT = 1.0f;
    int scorer = -1;
    if (ball.x < FL - goalT) scorer = 1;        // arco izquierdo (rojo) -> punto azul
    else if (ball.x > FR + goalT) scorer = 0;   // arco derecho (azul) -> punto rojo
    if (scorer >= 0) {
        score[scorer]++;
        lastScorer = scorer;
        kickoffActive = false;
        state = ST_GOAL;
        timer = 120;
    }
}

// Niveles de los bots. Aqui se iran definiendo sus habilidades poco a poco:
//  speed   = fraccion de la velocidad maxima
//  react   = cuadros entre una decision y la siguiente (menos = mas rapido)
//  chasers = cuantos bots del equipo persiguen el balon (los demas guardan su puesto)
//  behind  = rodean el balon para empujarlo hacia la porteria rival
//  err     = error de punteria (pixeles)
//  lead    = cuadros que se adelantan a la trayectoria del balon
//  kick    = probabilidad (%) de patear por cuadro cuando estan bien colocados
typedef struct { float speed; int react; int chasers; bool behind; float err; float lead; int kick; } BotLevel;
static const BotLevel BOT_LEVELS[4] = {
    { 0.55f, 18, 9, false, 14.0f, 0.0f,   6 },   // FACIL: solo sigue el balon
    { 0.75f, 10, 2, true,   8.0f, 0.0f,  20 },   // NORMAL
    { 0.90f,  5, 1, true,   3.0f, 3.0f,  40 },   // DIFICIL
    { 1.00f,  2, 1, true,   1.5f, 6.0f, 100 },   // EXPERTO
};
static const char *BOT_NAMES[4] = { "FACIL", "NORMAL", "DIFICIL", "EXPERTO" };

static float dist2(const Body *a, const Body *b) {
    float dx = a->x - b->x, dy = a->y - b->y;
    return dx * dx + dy * dy;
}

static void botControls(int i, float *ax, float *ay, bool *kick) {
    int t = team[i];
    const BotLevel *L = &BOT_LEVELS[botLevelT[t]];
    float gx = (t == 0) ? FR : FL;               // porteria rival
    float gy = CY;

    // los bots mas cercanos al balon de su equipo lo persiguen
    int rank = 0;
    float di = dist2(&pl[i], &ball);
    for (int j = 0; j < MAXP; j++)
        if (j != i && isBot[j] && team[j] == t && dist2(&pl[j], &ball) < di) rank++;
    bool chase = rank < L->chasers;
    if (kickoffActive && t != kickoffTeam) chase = false;   // el que no saca espera

    if (--botTimer[i] <= 0) {
        botTimer[i] = L->react + rand() % 3;
        float tx, ty;
        if (chase) {
            float bx = ball.x + ball.vx * L->lead, by = ball.y + ball.vy * L->lead;
            tx = bx; ty = by;
            if (L->behind) {
                float gdx = gx - bx, gdy = gy - by;
                float gl = sqrtf(gdx * gdx + gdy * gdy);
                if (gl < 1.0f) gl = 1.0f;
                gdx /= gl; gdy /= gl;
                float ux = pl[i].x - bx, uy = pl[i].y - by;
                float ul = sqrtf(ux * ux + uy * uy);
                if (ul < 1.0f) ul = 1.0f;
                // si todavia no esta detras del balon, lo rodea
                if ((ux * gdx + uy * gdy) / ul > -0.25f) {
                    tx = bx - gdx * (PLAYER_R + BALL_R + 12);
                    ty = by - gdy * (PLAYER_R + BALL_R + 12);
                }
            }
        } else {
            // guarda su puesto de formacion, desplazandose un poco con el balon
            float fx, fy;
            int n = 0;
            for (int j = 0; j < MAXP; j++) if (act[j] && team[j] == t) n++;
            formacion(n, slotIdx[i], &fx, &fy);
            float hs = (FB - FT) / 350.0f;
            if (hs > 1.0f) hs = 1.0f;
            float hx = (t == 0) ? CX - fx * (FR - FL) : CX + fx * (FR - FL);
            tx = hx + (ball.x - CX) * 0.35f;
            ty = CY + fy * hs + (ball.y - CY) * 0.30f;
        }
        if (L->err > 0) {
            tx += ((rand() % 201) - 100) / 100.0f * L->err;
            ty += ((rand() % 201) - 100) / 100.0f * L->err;
        }
        botTx[i] = tx; botTy[i] = ty;
    }

    float dx = botTx[i] - pl[i].x, dy = botTy[i] - pl[i].y;
    float d = sqrtf(dx * dx + dy * dy);
    *ax = 0; *ay = 0;
    if (d > 4.0f) {
        float sp = L->speed * ((d < 24.0f) ? d / 24.0f : 1.0f);
        *ax = dx / d * sp;
        *ay = dy / d * sp;
    }

    // patada: tocando el balon y, si rodea, con el balon entre el bot y la porteria rival
    float bd = sqrtf(dist2(&pl[i], &ball));
    bool tocando = bd < PLAYER_R + BALL_R + KICK_REACH - 2.0f;
    bool alineado = true;
    if (L->behind) {
        float tgx = gx - ball.x, tgy = gy - ball.y;
        float bx = ball.x - pl[i].x, by = ball.y - pl[i].y;
        alineado = (bx * tgx + by * tgy) > 0;
    }
    *kick = tocando && alineado && kickCool[i] == 0 && (rand() % 100) < L->kick;
}

static void stepGame(void) {
    // Entrada: Wiimote horizontal (1 y 2 a la derecha)
    //   WPAD ARRIBA = izquierda | ABAJO = derecha | DERECHA = arriba | IZQUIERDA = abajo
    for (int i = 0; i < MAXP; i++) {
        if (!act[i]) continue;
        float ax, ay;
        bool kickPressed, specPressed = false;
        if (isBot[i]) botControls(i, &ax, &ay, &kickPressed);
        else readControls(i, &ax, &ay, &kickPressed, &specPressed);
        if (state == ST_PLAY) { pl[i].vx += ax * effAccel; pl[i].vy += ay * effAccel; }

        // Contacto con el balon (con 0,3 s de tolerancia si se separa un instante)
        float dx = ball.x - pl[i].x, dy = ball.y - pl[i].y;
        float d = sqrtf(dx * dx + dy * dy);
        if (d < PLAYER_R + BALL_R + CONTACT_EXTRA) {
            contactMs[i] += (int)dtMs;
            if (contactMs[i] > CHARGE_MS) contactMs[i] = CHARGE_MS;
            graceMs[i] = 0;
        } else {
            graceMs[i] += (int)dtMs;
            if (graceMs[i] > GRACE_MS) {          // la carga baja de a poco, no se pierde de golpe
                contactMs[i] -= (int)dtMs;
                if (contactMs[i] < 0) contactMs[i] = 0;
            }
        }

        // Patada al pulsar (con un pequeno margen de 6 cuadros)
        if (kickCool[i] > 0) kickCool[i]--;
        if (specPressed) { kickBuf[i] = 6; reqSpec[i] = true; }        // boton del tiro infinito
        else if (kickPressed) { kickBuf[i] = 6; reqSpec[i] = false; }  // patada normal
        else if (kickBuf[i] > 0) kickBuf[i]--;

        if (kickBuf[i] > 0 && kickCool[i] == 0 && d < PLAYER_R + BALL_R + KICK_REACH && d > 0.001f) {
            float nx = dx / d, ny = dy / d;
            // Tiros especiales: solo con 0,5 s de contacto seguido
            bool charged = (contactMs[i] >= CHARGE_MS);
            bool pw = false, cv = false;
            if (infiniteOn) {
                // INFINITO: el boton lanza SOLO el tiro elegido, sin cargar
                // (potente, curvo, o los dos juntos si se eligieron ambos)
                if (reqSpec[i]) { pw = powerOn; cv = curveOn; }
            } else {
                pw = powerOn && charged;
                cv = curveOn && charged;
            }
            if (kickoffActive && team[i] == kickoffTeam) kickoffActive = false;   // patear tambien cuenta
            float power = KICK * kickMult * (pw ? POWER_MULT : 1.0f);
            ball.vx += nx * power;
            ball.vy += ny * power;
            if (cv) {
                // efecto segun el movimiento lateral del jugador al patear
                float lat = pl[i].vx * (-ny) + pl[i].vy * nx;
                float sp = lat * 0.012f;
                if (fabsf(sp) < 0.02f) sp = (sp < 0) ? -0.02f : 0.02f;
                if (sp > 0.05f) sp = 0.05f;
                if (sp < -0.05f) sp = -0.05f;
                ballSpin = sp;
            } else {
                ballSpin = 0;
            }
            kickSpec[i] = pw || cv;
            kickCool[i] = 10;
            kickBuf[i] = 0;
            reqSpec[i] = false;
            contactMs[i] = 0;
            graceMs[i] = 0;
        }
        // Control del balon: en contacto, la pelota acompana al jugador y casi no rebota
        if (kickCool[i] == 0 && d < PLAYER_R + BALL_R + 5.0f) {
            float rvx = ball.vx - pl[i].vx, rvy = ball.vy - pl[i].vy;
            if (rvx * rvx + rvy * rvy < 36.0f) { // los remates muy fuertes si rebotan
                ball.vx += (pl[i].vx - ball.vx) * STICK;
                ball.vy += (pl[i].vy - ball.vy) * STICK;
            }
        }

        pl[i].vx *= effPDamp; pl[i].vy *= effPDamp;
    }
    ball.vx *= effBDamp; ball.vy *= effBDamp;

    // Efecto (curva): gira la direccion de la pelota poco a poco
    if (fabsf(ballSpin) > 0.0004f) {
        float c = cosf(ballSpin), s = sinf(ballSpin);
        float nvx = ball.vx * c - ball.vy * s;
        float nvy = ball.vx * s + ball.vy * c;
        ball.vx = nvx; ball.vy = nvy;
        ballSpin *= 0.985f;
    } else {
        ballSpin = 0;
    }
    ballAng += ball.vx * 0.04f + ballSpin * 4.0f;

    // Dos sub-pasos por cuadro para que la pelota rapida no atraviese nada
    for (int sub = 0; sub < 2; sub++) {
        for (int i = 0; i < MAXP; i++) {
            if (!act[i]) continue;
            pl[i].x += pl[i].vx * 0.5f; pl[i].y += pl[i].vy * 0.5f;
        }
        ball.x += ball.vx * 0.5f; ball.y += ball.vy * 0.5f;

        for (int i = 0; i < MAXP; i++) {
            if (!act[i]) continue;
            if (kickoffActive) {
                if (team[i] != kickoffTeam) keepOutCenter(&pl[i]);       // el otro equipo no puede acercarse
                else {                                                    // el que saca: al tocar la pelota termina el saque
                    float rs = pl[i].r + ball.r + 1.5f;
                    if (dist2(&pl[i], &ball) < rs * rs) kickoffActive = false;
                }
            }
            collide(&pl[i], &ball, ballRest * 0.375f);
            for (int j = i + 1; j < MAXP; j++)
                if (act[j]) collide(&pl[i], &pl[j], 0.5f);
            for (int k = 0; k < 4; k++) collide(&post[k], &pl[i], 0.3f);
            for (int k = 0; k < nObs; k++) collide(&obs[k], &pl[i], 0.2f);
            wallsPlayer(&pl[i]);
            if (kickoffActive && team[i] != kickoffTeam) keepOutCenter(&pl[i]);
        }
        for (int k = 0; k < 4; k++) collide(&post[k], &ball, ballRest);
        for (int k = 0; k < nObs; k++) collide(&obs[k], &ball, ballRest + 0.1f > 1.0f ? 1.0f : ballRest + 0.1f);
        wallsBall();
        checkGoal();
    }

    if (state == ST_PLAY) {
        if (TIME_OPTS[timeIdx] > 0 && !sudden) {
            // Reloj de partido
            remainMs -= (int)dtMs;
            if (remainMs <= 0) {
                remainMs = 0;
                if (score[0] != score[1]) state = ST_END;
                else sudden = true; // empate: muerte subita
            }
        }
    } else if (state == ST_GOAL) {
        if (--timer <= 0) {
            if (sudden || score[0] >= goalLimit || score[1] >= goalLimit) state = ST_END;
            else { resetPositions(); setKickoff(1 - lastScorer); state = ST_PLAY; }
        }
    }
    if (kickoffActive && state == ST_PLAY && ++kickoffTimer > 900) kickoffActive = false;   // por si el que saca no se mueve
    updateCamera(false);
}

// ------------------------------------------------------------------
//  Dibujo: campo y partido
// ------------------------------------------------------------------
static void drawField(void) {
    GXColor line = cur->line;
    GXColor netFill = shade(cur->bgBot, 1.15f);
    GXColor netLine = shade(cur->grass, 0.98f);

    // fondo exterior con degradado
    rectG(0, 0, worldW, worldH, cur->bgTop, cur->bgBot);

    // pasto: franjas con degradado y lineas de corte
    int nStripes = (int)((FR - FL) / 55.0f + 0.5f);
    if (nStripes < 4) nStripes = 4;
    float sw = (FR - FL) / nStripes;
    for (int i = 0; i < nStripes; i++) {
        if (i & 1) rectG(FL + i * sw, FT, sw, FB - FT, shade(cur->grass, 1.11f), shade(cur->grass, 0.95f));
        else       rectG(FL + i * sw, FT, sw, FB - FT, shade(cur->grass, 1.03f), shade(cur->grass, 0.89f));
    }
    for (float y = FT + 8; y < FB; y += 14) rect(FL, y, FR - FL, 1, C_GLOSS);
    // detalle del pasto: motas claras y oscuras (siempre en el mismo sitio)
    int nSpecks = (int)(420.0f * (FR - FL) * (FB - FT) / (550.0f * 350.0f));
    for (u32 k = 0; k < (u32)nSpecks; k++) {
        u32 h1 = k * 2654435761u, h2 = (k ^ 0x9E3779B9u) * 2246822519u;
        float px = FL + 4 + (float)((h1 >> 7) % (u32)(FR - FL - 8));
        float py = FT + 4 + (float)((h2 >> 9) % (u32)(FB - FT - 8));
        rect(px, py, 1.5f, 3.0f, (k & 1) ? (GXColor){ 255, 255, 255, 20 } : (GXColor){ 0, 0, 0, 24 });
    }

    // sombra interior de los bordes
    rectG(FL, FT, FR - FL, 16, (GXColor){ 0, 0, 0, 70 }, (GXColor){ 0, 0, 0, 0 });
    rectG(FL, FB - 16, FR - FL, 16, (GXColor){ 0, 0, 0, 0 }, (GXColor){ 0, 0, 0, 70 });

    // redes de los arcos
    rect(FL - GDEPTH, GT, GDEPTH, GB - GT, netFill);
    rect(FR, GT, GDEPTH, GB - GT, netFill);
    for (float x = 0; x < GDEPTH; x += 6) {
        rect(FL - GDEPTH + x, GT, 1, GB - GT, netLine);
        rect(FR + x, GT, 1, GB - GT, netLine);
    }
    for (float y = GT; y < GB; y += 6) {
        rect(FL - GDEPTH, y, GDEPTH, 1, netLine);
        rect(FR, y, GDEPTH, 1, netLine);
    }
    // contorno de los arcos
    rect(FL - GDEPTH, GT - 1.5f, GDEPTH, 3, line);
    rect(FL - GDEPTH, GB - 1.5f, GDEPTH, 3, line);
    rect(FL - GDEPTH - 1.5f, GT - 1.5f, 3, GB - GT + 3, line);
    rect(FR, GT - 1.5f, GDEPTH, 3, line);
    rect(FR, GB - 1.5f, GDEPTH, 3, line);
    rect(FR + GDEPTH - 1.5f, GT - 1.5f, 3, GB - GT + 3, line);

    // lineas del campo
    rect(FL - 1.5f, FT - 1.5f, FR - FL + 3, 3, line);
    rect(FL - 1.5f, FB - 1.5f, FR - FL + 3, 3, line);
    rect(FL - 1.5f, FT - 1.5f, 3, GT - FT + 1.5f, line);
    rect(FL - 1.5f, GB, 3, FB - GB + 1.5f, line);
    rect(FR - 1.5f, FT - 1.5f, 3, GT - FT + 1.5f, line);
    rect(FR - 1.5f, GB, 3, FB - GB + 1.5f, line);

    // linea de gol de cada equipo
    rect(FL - 2, GT, 4, GB - GT, C_RED);
    rect(FR - 2, GT, 4, GB - GT, C_BLUE);

    // centro
    rect(CX - 1.5f, FT, 3, FB - FT, line);
    ring(CX, CY, (FB - FT) * 0.2f, 3, line);
    circle(CX, CY, 3.5f, line);

    // obstaculos
    for (int k = 0; k < nObs; k++) {
        circle(obs[k].x + 2, obs[k].y + 4, obs[k].r + 2, C_SHADOW);
        circle(obs[k].x, obs[k].y, obs[k].r + 2, C_BLACK);
        sphere(obs[k].x, obs[k].y, obs[k].r, COL(190, 196, 204), COL(84, 90, 100));
    }

    // postes
    for (int k = 0; k < 4; k++) {
        GXColor tc = (k < 2) ? C_RED : C_BLUE;
        circle(post[k].x + 1.5f, post[k].y + 3, POST_R + 1.5f, C_SHADOW);
        circle(post[k].x, post[k].y, POST_R + 1.5f, C_BLACK);
        sphere(post[k].x, post[k].y, POST_R, shade(tc, 1.4f), shade(tc, 0.7f));
    }
}

// ------------------------------------------------------------------
//  Iconos de los jugadores
// ------------------------------------------------------------------
static void lineQ(float x1, float y1, float x2, float y2, float t, GXColor c) {
    float dx = x2 - x1, dy = y2 - y1;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.001f) return;
    float nx = -dy / len * t / 2, ny = dx / len * t / 2;
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position2f32(x1 + nx, y1 + ny); GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_Position2f32(x2 + nx, y2 + ny); GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_Position2f32(x2 - nx, y2 - ny); GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_Position2f32(x1 - nx, y1 - ny); GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_End();
}

static void diamond(float cx, float cy, float hw, float hh, GXColor c) {
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position2f32(cx, cy - hh);  GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_Position2f32(cx + hw, cy);  GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_Position2f32(cx, cy + hh);  GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_Position2f32(cx - hw, cy);  GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_End();
}

// Formas blancas (iconos 1 a 6 y 21 a 23). top = false: solo la silueta de la sombra
static void iconShape(int id, float cx, float cy, float r, GXColor c, bool top) {
    switch (id) {
    case 1: { // estrella
        GX_Begin(GX_TRIANGLEFAN, GX_VTXFMT0, 12);
        GX_Position2f32(cx, cy); GX_Color4u8(c.r, c.g, c.b, c.a);
        for (int k = 0; k <= 10; k++) {
            float a = -(float)M_PI / 2 + k * (float)M_PI / 5;
            float rr = (k & 1) ? r * 0.45f : r * 1.2f;
            GX_Position2f32(cx + cosf(a) * rr, cy + sinf(a) * rr);
            GX_Color4u8(c.r, c.g, c.b, c.a);
        }
        GX_End();
        break; }
    case 2: // corazon
        circle(cx - 0.5f * r, cy - 0.35f * r, 0.6f * r, c);
        circle(cx + 0.5f * r, cy - 0.35f * r, 0.6f * r, c);
        ngon(cx, cy - 0.1f * r, 1.2f * r, 3, c, (float)M_PI);
        break;
    case 3: // rayo
        lineQ(cx + 0.45f * r, cy - 1.05f * r, cx - 0.45f * r, cy + 0.05f * r, 0.5f * r, c);
        lineQ(cx - 0.45f * r, cy + 0.05f * r, cx + 0.35f * r, cy - 0.05f * r, 0.5f * r, c);
        lineQ(cx + 0.35f * r, cy - 0.05f * r, cx - 0.45f * r, cy + 1.05f * r, 0.5f * r, c);
        break;
    case 4: // cruz
        rect(cx - 0.3f * r, cy - r, 0.6f * r, 2 * r, c);
        rect(cx - r, cy - 0.3f * r, 2 * r, 0.6f * r, c);
        break;
    case 5: // rombo
        ngon(cx, cy, 1.2f * r, 4, c, 0);
        break;
    case 6: { // carita
        ring(cx, cy, r * 0.95f, r * 0.2f, c);
        circle(cx - 0.38f * r, cy - 0.28f * r, 0.17f * r, c);
        circle(cx + 0.38f * r, cy - 0.28f * r, 0.17f * r, c);
        for (int k = 0; k < 6; k++) {
            float a1 = 0.2f * (float)M_PI + k * 0.1f * (float)M_PI;
            float a2 = a1 + 0.1f * (float)M_PI;
            lineQ(cx + cosf(a1) * 0.55f * r, cy + 0.1f * r + sinf(a1) * 0.55f * r,
                  cx + cosf(a2) * 0.55f * r, cy + 0.1f * r + sinf(a2) * 0.55f * r, 0.18f * r, c);
        }
        break; }
    case 21: { // corona
        static const float px[7] = { -1.0f, -1.0f, -0.45f, 0.0f, 0.45f, 1.0f, 1.0f };
        static const float py[7] = {  0.5f, -0.7f, -0.05f, -0.9f, -0.05f, -0.7f, 0.5f };
        GX_Begin(GX_TRIANGLEFAN, GX_VTXFMT0, 8);
        GX_Position2f32(cx, cy + 0.5f * r); GX_Color4u8(c.r, c.g, c.b, c.a);
        for (int k = 0; k < 7; k++) {
            GX_Position2f32(cx + px[k] * r, cy + py[k] * r);
            GX_Color4u8(c.r, c.g, c.b, c.a);
        }
        GX_End();
        rect(cx - r, cy + 0.5f * r, 2 * r, 0.4f * r, c);
        break; }
    case 22: // calavera
        circle(cx, cy - 0.15f * r, 0.85f * r, c);
        rect(cx - 0.45f * r, cy + 0.45f * r, 0.9f * r, 0.55f * r, c);
        if (top) {
            circle(cx - 0.33f * r, cy - 0.15f * r, 0.22f * r, C_BLACK);
            circle(cx + 0.33f * r, cy - 0.15f * r, 0.22f * r, C_BLACK);
            ngon(cx, cy + 0.2f * r, 0.15f * r, 3, C_BLACK, 0);
            rect(cx - 0.15f * r, cy + 0.65f * r, 0.08f * r, 0.35f * r, C_BLACK);
            rect(cx + 0.07f * r, cy + 0.65f * r, 0.08f * r, 0.35f * r, C_BLACK);
        }
        break;
    case 23: // sol
        circle(cx, cy, 0.5f * r, c);
        for (int k = 0; k < 8; k++) {
            float a = k * (float)M_PI / 4;
            lineQ(cx + cosf(a) * 0.72f * r, cy + sinf(a) * 0.72f * r,
                  cx + cosf(a) * 1.15f * r, cy + sinf(a) * 1.15f * r, 0.22f * r, c);
        }
        break;
    }
}

// Estrella hecha a mano, pixel por pixel (nitida aunque sea muy pequena)
static void pixStar(float x, float y, int size, GXColor c) {
    static const u8 s5[5] = { 0x04, 0x0E, 0x1F, 0x0E, 0x0A };   // 5x5
    static const u8 s3[3] = { 0x02, 0x07, 0x02 };               // 3x3
    float ox = floorf(x + 0.5f) - size / 2, oy = floorf(y + 0.5f) - size / 2;
    if (size >= 5) {
        for (int row = 0; row < 5; row++)
            for (int col = 0; col < 5; col++)
                if (s5[row] & (0x10 >> col)) rect(ox + col, oy + row, 1, 1, c);
    } else if (size >= 3) {
        for (int row = 0; row < 3; row++)
            for (int col = 0; col < 3; col++)
                if (s3[row] & (0x04 >> col)) rect(ox + col, oy + row, 1, 1, c);
    } else {
        rect(ox, oy, 1, 1, c);
    }
}

// Rectangulo dentro de la bandera, con coordenadas de 0 a 1
static void frect(float fx, float fy, float fw, float fh,
                  float u0, float v0, float u1, float v1, GXColor c) {
    rect(fx + u0 * fw, fy + v0 * fh, (u1 - u0) * fw, (v1 - v0) * fh, c);
}

// Banderas (iconos 8 a 20), dibujadas con formas simples
static void drawFlag(int id, float cx, float cy, float r) {
    float fw = 2.0f * r, fh = 1.4f * r;
    float fx = cx - fw / 2, fy = cy - fh / 2;
    float o = r * 0.09f;
    if (o < 0.6f) o = 0.6f;
    const float t = 1.0f / 3.0f;
    GXColor white = COL(250, 250, 250), red = COL(206, 17, 38);
    rect(fx - o, fy - o, fw + 2 * o, fh + 2 * o, C_BLACK);
    switch (id) {
    case 8: // Mexico
        frect(fx, fy, fw, fh, 0, 0, t, 1, COL(0, 104, 71));
        frect(fx, fy, fw, fh, t, 0, 2 * t, 1, white);
        frect(fx, fy, fw, fh, 2 * t, 0, 1, 1, red);
        circle(cx, cy, fh * 0.14f, COL(150, 110, 60));
        break;
    case 9: // Argentina
        frect(fx, fy, fw, fh, 0, 0, 1, 1, COL(116, 172, 223));
        frect(fx, fy, fw, fh, 0, t, 1, 2 * t, white);
        circle(cx, cy, fh * 0.1f, COL(246, 180, 14));
        break;
    case 10: // Colombia
        frect(fx, fy, fw, fh, 0, 0, 1, 0.5f, COL(252, 209, 22));
        frect(fx, fy, fw, fh, 0, 0.5f, 1, 0.75f, COL(0, 56, 147));
        frect(fx, fy, fw, fh, 0, 0.75f, 1, 1, red);
        break;
    case 11: // Espana
        frect(fx, fy, fw, fh, 0, 0, 1, 1, COL(170, 21, 27));
        frect(fx, fy, fw, fh, 0, 0.25f, 1, 0.75f, COL(241, 191, 0));
        break;
    case 12: // Chile
        frect(fx, fy, fw, fh, 0, 0, 1, 0.5f, white);
        frect(fx, fy, fw, fh, 0, 0.5f, 1, 1, COL(213, 43, 30));
        frect(fx, fy, fw, fh, 0, 0, 0.33f, 0.5f, COL(0, 57, 166));
        iconShape(1, fx + 0.165f * fw, fy + 0.25f * fh, fh * 0.17f, white, true);
        break;
    case 13: // Peru
        frect(fx, fy, fw, fh, 0, 0, t, 1, COL(217, 16, 35));
        frect(fx, fy, fw, fh, t, 0, 2 * t, 1, white);
        frect(fx, fy, fw, fh, 2 * t, 0, 1, 1, COL(217, 16, 35));
        break;
    case 14: // Venezuela
        frect(fx, fy, fw, fh, 0, 0, 1, t, COL(255, 204, 0));
        frect(fx, fy, fw, fh, 0, t, 1, 2 * t, COL(0, 36, 125));
        frect(fx, fy, fw, fh, 0, 2 * t, 1, 1, COL(207, 20, 43));
        {   // 8 estrellas en arco sobre la franja azul; el tamano depende del espacio
            float pitch = 0.76f * fw / 7.0f;
            int ss = (pitch >= 5.6f) ? 5 : (pitch >= 3.4f ? 3 : 1);
            for (int k = 0; k < 8; k++) {
                float tt = (k - 3.5f) / 3.5f;
                pixStar(cx + tt * 0.38f * fw, cy - 0.04f * fh + tt * tt * 0.07f * fh, ss, white);
            }
        }
        break;
    case 15: // Brasil
        frect(fx, fy, fw, fh, 0, 0, 1, 1, COL(0, 155, 58));
        diamond(cx, cy, 0.42f * fw, 0.4f * fh, COL(254, 223, 0));
        circle(cx, cy, fh * 0.2f, COL(0, 39, 118));
        break;
    case 16: // Estados Unidos
        for (int k = 0; k < 7; k++)
            frect(fx, fy, fw, fh, 0, k / 7.0f, 1, (k + 1) / 7.0f, (k & 1) ? white : COL(178, 34, 52));
        frect(fx, fy, fw, fh, 0, 0, 0.45f, 4.0f / 7.0f, COL(60, 59, 110));
        break;
    case 17: // Francia
        frect(fx, fy, fw, fh, 0, 0, t, 1, COL(0, 85, 164));
        frect(fx, fy, fw, fh, t, 0, 2 * t, 1, white);
        frect(fx, fy, fw, fh, 2 * t, 0, 1, 1, COL(239, 65, 53));
        break;
    case 18: // Alemania
        frect(fx, fy, fw, fh, 0, 0, 1, t, COL(10, 10, 10));
        frect(fx, fy, fw, fh, 0, t, 1, 2 * t, COL(221, 0, 0));
        frect(fx, fy, fw, fh, 0, 2 * t, 1, 1, COL(255, 206, 0));
        break;
    case 19: // Italia
        frect(fx, fy, fw, fh, 0, 0, t, 1, COL(0, 146, 70));
        frect(fx, fy, fw, fh, t, 0, 2 * t, 1, white);
        frect(fx, fy, fw, fh, 2 * t, 0, 1, 1, COL(206, 43, 55));
        break;
    case 20: // Japon
        frect(fx, fy, fw, fh, 0, 0, 1, 1, white);
        circle(cx, cy, fh * 0.3f, COL(188, 0, 45));
        break;
    }
}

// id 0 = numero, 7 = balon, 8 a 20 = banderas, el resto = formas blancas con sombra
static void drawIcon(int id, float cx, float cy, float r, int num) {
    if (id == 0) {
        char n[4];
        snprintf(n, sizeof(n), "%d", num);
        float s = r * (num >= 10 ? 0.17f : 0.2f);
        text(cx - textWidth(n, s) / 2, cy - 3.5f * s, s, n, C_BLACK);
        return;
    }
    if (id == 7) {
        circle(cx, cy, r + r * 0.1f, C_BLACK);
        sphere(cx, cy, r, COL(255, 255, 255), COL(176, 180, 186));
        ngon(cx, cy, r * 0.42f, 5, COL(45, 48, 54), 0);
        return;
    }
    if (id >= 8 && id <= 20) { drawFlag(id, cx, cy, r); return; }
    iconShape(id, cx + r * 0.1f, cy + r * 0.12f, r, (GXColor){ 0, 0, 0, 150 }, false);
    iconShape(id, cx, cy, r, C_WHITE, true);
}

// Circulo de jugador grande (para los menus)
static void drawBadge(float cx, float cy, float sc, int team, int icon, int num, bool withRing) {
    GXColor tc = (team == 0) ? C_RED : C_BLUE;
    float R = PLAYER_R * sc;
    circle(cx + sc, cy + 1.5f * sc, R + 1.5f * sc, C_SHADOW);
    if (withRing) ring(cx, cy, R + 7.5f * sc, 2.4f * sc, C_WHITE);
    circle(cx, cy, R + 1.5f * sc, C_BLACK);
    sphere(cx, cy, R, shade(tc, 1.35f), shade(tc, 0.72f));
    drawIcon(icon, cx, cy, R * 0.68f, num);
}

// Dos costuras en forma de ")(" que giran con la pelota
static void ballSeams(float cx, float cy, float R, float ang, float t, GXColor c) {
    float ca = cosf(ang), sa = sinf(ang);
    for (int side = -1; side <= 1; side += 2) {
        float px = 0, py = 0;
        for (int k = 0; k <= 8; k++) {
            float th = -0.8f + 1.6f * k / 8.0f;
            float lx = side * 1.2f * R - side * 0.9f * R * cosf(th);
            float ly = 0.9f * R * sinf(th);
            float x = cx + lx * ca - ly * sa, y = cy + lx * sa + ly * ca;
            if (k > 0) lineQ(px, py, x, y, t, c);
            px = x; py = y;
        }
    }
}

// Dibuja la pelota con la textura elegida (R = radio)
static void drawBallSkin(float cx, float cy, float R, int tex, float ang) {
    float ca = cosf(ang), sa = sinf(ang);
    switch (tex) {
    case 1: // basquet
        sphere(cx, cy, R, COL(250, 150, 60), COL(170, 76, 18));
        lineQ(cx - ca * R * 0.98f, cy - sa * R * 0.98f, cx + ca * R * 0.98f, cy + sa * R * 0.98f, R * 0.14f, C_BLACK);
        lineQ(cx + sa * R * 0.98f, cy - ca * R * 0.98f, cx - sa * R * 0.98f, cy + ca * R * 0.98f, R * 0.14f, C_BLACK);
        ballSeams(cx, cy, R, ang, R * 0.12f, C_BLACK);
        break;
    case 2: // tenis
        sphere(cx, cy, R, COL(222, 240, 80), COL(140, 168, 30));
        ballSeams(cx, cy, R, ang, R * 0.15f, COL(250, 250, 250));
        break;
    case 3: // beisbol
        sphere(cx, cy, R, COL(255, 255, 255), COL(188, 188, 194));
        ballSeams(cx, cy, R, ang, R * 0.14f, COL(200, 30, 40));
        break;
    case 4: // dorado
        sphere(cx, cy, R, COL(255, 232, 130), COL(170, 120, 18));
        ngon(cx, cy, R * 0.38f, 5, COL(150, 104, 12), ang);
        break;
    case 5: // plata
        sphere(cx, cy, R, COL(246, 250, 255), COL(112, 124, 142));
        ngon(cx, cy, R * 0.38f, 5, COL(64, 72, 88), ang);
        break;
    case 6: // fuego
        sphere(cx, cy, R, COL(255, 220, 100), COL(210, 46, 20));
        ngon(cx, cy, R * 0.5f, 4, COL(255, 244, 160), ang);
        break;
    case 7: // hielo
        sphere(cx, cy, R, COL(220, 248, 255), COL(84, 146, 204));
        ngon(cx, cy, R * 0.5f, 6, (GXColor){ 255, 255, 255, 160 }, ang);
        break;
    default: // clasico
        sphere(cx, cy, R, COL(255, 255, 255), COL(176, 180, 186));
        ngon(cx, cy, R * 0.38f, 5, COL(45, 48, 54), ang);
        break;
    }
    if (tex != 0) circle(cx - 0.35f * R, cy - 0.4f * R, 0.18f * R, (GXColor){ 255, 255, 255, 70 });
}

static void drawBall(void) {
    circle(ball.x + 2, ball.y + 3, BALL_R + 2, C_SHADOW);
    circle(ball.x, ball.y, BALL_R + 1.5f, C_BLACK);
    drawBallSkin(ball.x, ball.y, BALL_R, texIdx, ballAng);
}

static void drawPlayer(int i) {
    GXColor tc = (team[i] == 0) ? C_RED : C_BLUE;
    float x = pl[i].x, y = pl[i].y;
    circle(x + 2, y + 3, PLAYER_R + 3.5f, C_SHADOW);

    // aro blanco permanente, un poco mas grande que el jugador
    ring(x, y, PLAYER_R + 7.5f, 3, C_WHITE);

    // INFINITO: aro dorado siempre listo (no hace falta cargar)
    if (infiniteOn && (powerOn || curveOn) && !isBot[i]) {
        ring(x, y, PLAYER_R + 7.5f, 3.2f, C_YELLOW);
        ring(x, y, PLAYER_R + 13.5f, 2, (GXColor){ 250, 215, 70, 110 });
    }
    // barra de carga del tiro especial (se llena con 0,5 s de contacto)
    else if (!infiniteOn && !isBot[i] && (powerOn || curveOn) && contactMs[i] > 0) {
        float f = contactMs[i] / (float)CHARGE_MS;
        if (f >= 1.0f) {
            ring(x, y, PLAYER_R + 7.5f, 3.2f, C_YELLOW);
            ring(x, y, PLAYER_R + 13.5f, 2, (GXColor){ 250, 215, 70, 110 });
        } else {
            arc(x, y, PLAYER_R + 7.5f, 3.2f, f, C_YELLOW);
        }
    }
    // destello al patear (dorado si fue tiro especial)
    if (kickCool[i] > 4) ring(x, y, PLAYER_R + 11, 4, kickSpec[i] ? C_YELLOW : C_WHITE);

    circle(x, y, PLAYER_R + 1.5f, C_BLACK);
    sphere(x, y, PLAYER_R, shade(tc, 1.35f), shade(tc, 0.72f));
    drawIcon(isBot[i] ? 0 : iconIdx[i], x, y, PLAYER_R * 0.68f, isBot[i] ? botNum[i] : pnum[i]);

    // nombre del jugador
    char nm[9];
    nm[0] = 0;
    if (!isBot[i]) trimName(i, nm);
    if (nm[0]) {
        float tw = textWidth(nm, 1.5f);
        float ty = (y < 110) ? y + PLAYER_R + 15 : y - PLAYER_R - 26;
        textS(x - tw / 2, ty, 1.5f, nm, C_WHITE);
    }
}

static void drawHud(void) {
    rectG(0, 0, 640, 68, COL(54, 62, 58), COL(18, 22, 20));
    rect(0, 66, 640, 3, C_LINE);

    // cajas de equipo
    rect(28, 10, 194, 48, C_BLACK);
    rectG(30, 12, 190, 44, shade(C_RED, 1.1f), shade(C_RED, 0.6f));
    textS(30 + (190 - textWidth("ROJO", 4)) / 2, 22, 4, "ROJO", C_WHITE);
    rect(418, 10, 194, 48, C_BLACK);
    rectG(420, 12, 190, 44, shade(C_BLUE, 1.1f), shade(C_BLUE, 0.6f));
    textS(420 + (190 - textWidth("AZUL", 4)) / 2, 22, 4, "AZUL", C_WHITE);

    // marcador y reloj
    char s[24];
    snprintf(s, sizeof(s), "%d - %d", score[0], score[1]);
    textCenterS(10, 4, s, C_WHITE);
    if (sudden) {
        textCenterS(46, 2, "MUERTE SUBITA", C_YELLOW);
    } else if (TIME_OPTS[timeIdx] > 0) {
        int sec = (remainMs + 999) / 1000;
        snprintf(s, sizeof(s), "%d:%02d", sec / 60, sec % 60);
        textCenterS(46, 2, s, (sec <= 10) ? C_RED : C_WHITE);
    } else {
        textCenterS(46, 2, "SIN TIEMPO", C_GREY);
    }

    // pie
    snprintf(s, sizeof(s), "META: %d GOLES", goalLimit);
    textS(12, 452, 2, s, C_LINE);
    textS(628 - textWidth("HOME: MENU", 2), 452, 2, "HOME: MENU", C_LINE);
    if (powerOn || curveOn) {
        const char *m;
        if (infiniteOn) m = (powerOn && curveOn) ? "COMBO INFINITO" : (powerOn ? "POTENTE INFINITO" : "CURVO INFINITO");
        else if (powerOn && curveOn) m = "POTENTE Y CURVO";
        else if (powerOn) m = "TIRO POTENTE";
        else m = "TIRO CURVO";
        textCenterS(452, 2, m, C_YELLOW);
    }
}

static void drawWinner(void) {
    bool red = score[0] > score[1];
    GXColor tc = red ? C_RED : C_BLUE;
    rect(100, 108, 440, 296, C_LINE);
    rectG(104, 112, 432, 288, COL(40, 48, 44), COL(14, 18, 16));
    rect(104, 112, 432, 6, tc);
    rect(104, 394, 432, 6, tc);

    textCenterS(128, 8, "GANA", C_WHITE);
    textCenterS(196, 15, red ? "ROJO" : "AZUL", tc);
    char s[16];
    snprintf(s, sizeof(s), "%d - %d", score[0], score[1]);
    textCenterS(314, 5, s, C_WHITE);
    textCenterS(362, 3, "PRESIONA A", C_YELLOW);
}

// Ventana del mundo que se ve en pantalla (zoom y camara)
static void setView(float x, float y, float w, float h) {
    Mtx44 proj;
    guOrtho(proj, y, y + h, x, x + w, 0, 300);
    GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
}

// Circulo central marcado con el color del equipo que NO puede entrar
static void drawKickoffZone(void) {
    if (!kickoffActive) return;
    GXColor c = (kickoffTeam == 0) ? C_BLUE : C_RED;           // color del equipo que espera
    float R = (FB - FT) * 0.2f;
    float pulso = 0.5f + 0.5f * sinf(uiFrame * 0.1f);
    GXColor fill = { c.r, c.g, c.b, (u8)(26 + pulso * 26) };
    GXColor edge = { c.r, c.g, c.b, (u8)(150 + pulso * 90) };
    circle(CX, CY, R, fill);
    ring(CX, CY, R, 4, edge);
}

static void drawGame(void) {
    setView(camX, camY, 640.0f / zoom, 480.0f / zoom);
    drawField();
    drawKickoffZone();
    drawBall();
    for (int i = 0; i < MAXP; i++)
        if (act[i]) drawPlayer(i);
    setView(0, 0, 640, 480);          // marcador y letreros: siempre en la pantalla

    drawHud();
    if (kickoffActive && state == ST_PLAY) {
        const char *t = (kickoffTeam == 0) ? "SAQUE ROJO" : "SAQUE AZUL";
        GXColor tc = (kickoffTeam == 0) ? C_RED : C_BLUE;
        float w = textWidth(t, 1.5f) + 20;
        rect(320 - w / 2, 70, w, 16, (GXColor){ 0, 0, 0, 190 });
        rect(320 - w / 2, 70, w, 2, tc);
        rect(320 - w / 2, 84, w, 2, tc);
        rect(320 - w / 2, 70, 2, 16, tc);
        rect(320 + w / 2 - 2, 70, 2, 16, tc);
        textCenterS(73, 1.5f, t, C_WHITE);
    }
    if (state == ST_GOAL) {
        textCenterS(222, 12, "GOL!", lastScorer == 0 ? C_RED : C_BLUE);
    }
    if (state == ST_END) drawWinner();
}

// ------------------------------------------------------------------
//  Dibujo: menus
// ------------------------------------------------------------------
static void bevel(float x, float y, float w, float h, GXColor light, GXColor dark) {
    rect(x, y, w, 1, light);
    rect(x, y, 1, h, light);
    rect(x, y + h - 1, w, 1, dark);
    rect(x + w - 1, y, 1, h, dark);
}

static void menuBackground(void) {
    GXColor lineA = { 215, 240, 205, 48 };
    rectG(0, 0, 640, 480, COL(122, 156, 106), COL(58, 86, 60));
    // franjas de cesped
    for (int i = 0; i < 16; i++) {
        if (i & 1) rect(i * 40, 0, 40, 480, (GXColor){ 255, 255, 255, 16 });
        else       rect(i * 40, 0, 40, 480, (GXColor){ 0, 0, 0, 8 });
    }
    // marcas de cancha tenues
    ring(320, 300, 190, 5, lineA);
    rect(0, 298, 640, 4, lineA);
    ring(320, 300, 8, 8, lineA);
    // vineta arriba y abajo
    rectG(0, 0, 640, 100, (GXColor){ 0, 0, 0, 45 }, (GXColor){ 0, 0, 0, 0 });
    rectG(0, 380, 640, 100, (GXColor){ 0, 0, 0, 0 }, (GXColor){ 0, 0, 0, 55 });
}

static void button(float y, const char *label, bool selected) {
    float x = 170, w = 300, h = 58;
    rect(x - 6, y - 6, w + 12, h + 12, C_BLACK);
    rect(x - 4, y - 4, w + 8, h + 8, selected ? C_YELLOW : COL(128, 150, 132));
    rectG(x, y, w, h, selected ? COL(255, 232, 120) : COL(118, 138, 124),
                       selected ? COL(222, 176, 40) : COL(60, 76, 66));
    rectG(x, y, w, h / 2, (GXColor){ 255, 255, 255, 60 }, (GXColor){ 255, 255, 255, 8 });
    rect(x, y + h - 3, w, 3, (GXColor){ 0, 0, 0, 55 });
    bevel(x, y, w, h, (GXColor){ 255, 255, 255, 100 }, (GXColor){ 0, 0, 0, 100 });
    float sc = 4.0f;
    while (sc > 2.0f && textWidth(label, sc) > w - 24) sc -= 0.5f;
    float ty = y + (h - 7 * sc) / 2;
    if (selected) textCenter(ty, sc, label, C_BLACK);
    else textCenterS(ty, sc, label, C_WHITE);
}

static void drawMenu(void) {
    menuBackground();
    // pelotas decorativas
    for (int k = 0; k < 2; k++) {
        float x = k ? 570 : 70;
        GXColor tc = k ? C_BLUE : C_RED;
        circle(x + 3, 105, 34, C_SHADOW);
        circle(x, 100, 32, C_BLACK);
        sphere(x, 100, 29, shade(tc, 1.4f), shade(tc, 0.7f));
        circle(x - 10, 90, 7, (GXColor){ 255, 255, 255, 55 });
    }
    textCenterS(66, 9, "HAXBALL", C_WHITE);
    textCenterS(140, 3, "WII", C_YELLOW);

    button(185, "JUGAR", menuSel == 0);
    button(255, "PERSONALIZACION", menuSel == 1);
    button(325, "SALIR", menuSel == 2);

    char s[40];
    snprintf(s, sizeof(s), "WIIMOTES CONECTADOS: %d", countConnected());
    textCenterS(406, 2, s, C_LINE);
    textCenterS(428, 2, "WIIMOTE HORIZONTAL  NUNCHUK  CLASSIC", C_WHITE);
    textCenterS(450, 2, "A: ELEGIR  HOME: SALIR", C_GREY);
}

// Filas del menu de partida
enum { R_CANCHA, R_TIEMPO, R_GOLES, R_POR_LADO, R_BOTS, R_NIVEL, R_EQ1, R_EQ2, R_EQ3, R_EQ4,
       R_POTENTE, R_CURVO, R_INFINITO, R_VEL, R_DESL, R_FUERZA, R_ENERGIA, R_REBOTE, R_TAM, R_TEX,
       NSET };
#define OPT_START NSET          // fila del boton EMPEZAR
#define OPT_ROWS (NSET + 1)
static int optScroll = 0;

static const char *FIELD_DESC[NFIELDS] = {
    "CAMPO ESTANDAR", "MAS ESPACIO", "PARTIDA RAPIDA", "SE RESBALA", "CON BOLARDOS",
    "MAS FRICCION", "DE NOCHE", "PISO REBOTADOR", "SIN FRICCION", "CAMPO DE FUEGO",
    "5 CONTRA 5"
};
static const char *OPT_LABELS[NSET] = {
    "CANCHA", "TIEMPO", "GOLES", "JUG POR LADO", "BOTS", "NIVEL BOT",
    "EQUIPO J1", "EQUIPO J2", "EQUIPO J3", "EQUIPO J4",
    "TIRO POTENTE", "TIRO CURVO", "INFINITO",
    "VELOCIDAD", "DESLICE", "FUERZA TIRO", "ENERGIA BALON", "REBOTE BALON", "TAMANO BALON", "TEXTURA BALON"
};

static void textC(float cx, float y, float sc, const char *str, GXColor c) {
    textS(cx - textWidth(str, sc) / 2.0f, y, sc, str, c);
}

// Miniatura de la cancha elegida
static void fieldPreview(const Field *f, float bx, float by, float bw, float bh) {
    float fw = f->fr - f->fl, fh = f->fb - f->ft;
    float sc = (bw - 28) / (fw + 2 * f->depth);
    float sc2 = (bh - 16) / fh;
    if (sc2 < sc) sc = sc2;
    float fwS = fw * sc, fhS = fh * sc;
    float ox = bx + bw / 2 - fwS / 2;
    float oy = by + bh / 2 - fhS / 2;
    float dep = f->depth * sc;
    float gt = oy + (fh / 2 - f->gh) * sc, gb = oy + (fh / 2 + f->gh) * sc;

    rectG(bx, by, bw, bh, f->bgTop, f->bgBot);
    float sw = fwS / 10.0f;
    for (int i = 0; i < 10; i++)
        rectG(ox + i * sw, oy, sw, fhS,
              shade(f->grass, (i & 1) ? 1.11f : 1.03f), shade(f->grass, (i & 1) ? 0.95f : 0.89f));
    // redes
    GXColor net = shade(f->bgBot, 1.15f);
    rect(ox - dep, gt, dep, gb - gt, net);
    rect(ox + fwS, gt, dep, gb - gt, net);
    // lineas
    rect(ox - 1, oy - 1, fwS + 2, 2, f->line);
    rect(ox - 1, oy + fhS - 1, fwS + 2, 2, f->line);
    rect(ox - 1, oy - 1, 2, gt - oy + 1, f->line);
    rect(ox - 1, gb, 2, oy + fhS - gb + 1, f->line);
    rect(ox + fwS - 1, oy - 1, 2, gt - oy + 1, f->line);
    rect(ox + fwS - 1, gb, 2, oy + fhS - gb + 1, f->line);
    rect(ox + fwS / 2 - 0.5f, oy, 1, fhS, f->line);
    ring(ox + fwS / 2, oy + fhS / 2, fhS * 0.2f, 1.5f, f->line);
    rect(ox - 1.5f, gt, 3, gb - gt, C_RED);
    rect(ox + fwS - 1.5f, gt, 3, gb - gt, C_BLUE);
    // obstaculos
    for (int k = 0; k < f->nObs; k++) {
        float r = f->obs[k][2] * sc;
        sphere(ox + fwS / 2 + f->obs[k][0] * sc, oy + fhS / 2 + f->obs[k][1] * sc, r,
               COL(200, 206, 214), COL(84, 90, 100));
    }
}

static void optionRow(float y, const char *label, const char *value, bool sel, GXColor vcol) {
    float x = 24, w = 384, h = 40;
    rect(x - 4, y - 4, w + 8, h + 8, C_BLACK);
    rect(x - 2, y - 2, w + 4, h + 4, sel ? C_YELLOW : COL(128, 150, 132));
    rectG(x, y, w, h, sel ? COL(146, 166, 150) : COL(104, 122, 110),
                      sel ? COL(72, 88, 76) : COL(56, 70, 62));
    rectG(x, y, w, h / 2, (GXColor){ 255, 255, 255, 46 }, (GXColor){ 255, 255, 255, 6 });
    rect(x, y + h - 3, w, 3, (GXColor){ 0, 0, 0, 60 });
    bevel(x, y, w, h, (GXColor){ 255, 255, 255, 80 }, (GXColor){ 0, 0, 0, 90 });
    rectG(x, y, 6, h, sel ? COL(255, 238, 140) : COL(186, 204, 190),
                      sel ? COL(222, 176, 40) : COL(110, 128, 116));
    rect(x + 6, y, 1, h, (GXColor){ 0, 0, 0, 90 });
    float ls = (strlen(label) >= 12) ? 2.5f : 3.0f;
    textS(x + 18, y + (h - 7 * ls) / 2, ls, label, C_WHITE);

    char v[40];
    snprintf(v, sizeof(v), "< %s >", value);
    float avail = w - 18 - textWidth(label, ls) - 40;
    float vs = 3.0f;
    while (vs > 1.5f && textWidth(v, vs) > avail) vs -= 0.5f;
    float vw = textWidth(v, vs);
    // caja hundida para el valor
    rect(x + w - 20 - vw, y + 6, vw + 16, h - 12, (GXColor){ 0, 0, 0, 60 });
    bevel(x + w - 20 - vw, y + 6, vw + 16, h - 12, (GXColor){ 0, 0, 0, 120 }, (GXColor){ 255, 255, 255, 60 });
    textS(x + w - 12 - vw, y + (h - 7 * vs) / 2, vs, v, vcol);
}

static void optChange(int row, int dir) {
    switch (row) {
    case R_CANCHA:   fieldIdx = (fieldIdx + NFIELDS + dir) % NFIELDS; break;
    case R_TIEMPO:   timeIdx = (timeIdx + 5 + dir) % 5; break;
    case R_GOLES:    goalLimit = (goalLimit - 1 + 10 + dir) % 10 + 1; break;
    case R_POR_LADO: perSide = (perSide - 1 + 5 + dir) % 5 + 1; break;
    case R_BOTS:     botsOn = !botsOn; break;
    case R_NIVEL:    botLevel = (botLevel + 4 + dir) % 4; break;
    case R_EQ1: case R_EQ2: case R_EQ3: case R_EQ4:
        humanTeam[row - R_EQ1] = !humanTeam[row - R_EQ1]; break;
    case R_POTENTE:  powerOn = !powerOn; break;
    case R_CURVO:    curveOn = !curveOn; break;
    case R_INFINITO: infiniteOn = !infiniteOn; break;
    case R_VEL:      speedIdx = (speedIdx + 6 + dir) % 6; break;
    case R_DESL:     slideIdx = (slideIdx + 5 + dir) % 5; break;
    case R_FUERZA:   kickIdx = (kickIdx + 6 + dir) % 6; break;
    case R_ENERGIA:  energyIdx = (energyIdx + 5 + dir) % 5; break;
    case R_REBOTE:   bounceIdx = (bounceIdx + 5 + dir) % 5; break;
    case R_TAM:      sizeIdx = (sizeIdx + 6 + dir) % 6; break;
    case R_TEX:      texIdx = (texIdx + NTEX + dir) % NTEX; break;
    }
}

// Personas por lado segun los Wiimotes conectados y el lado que eligio cada uno
static void composicion(int *h, int *b) {
    u32 type;
    h[0] = h[1] = 0;
    for (int i = 0; i < 4; i++)
        if (WPAD_Probe(i, &type) == WPAD_ERR_NONE) h[humanTeam[i]]++;
    int n = perSide;
    if (h[0] > n) n = h[0];
    if (h[1] > n) n = h[1];
    for (int t = 0; t < 2; t++) b[t] = botsOn ? n - h[t] : 0;
}

// Texto y color del valor de cada fila (en azul si no es el valor normal)
static void optionText(int row, char *buf, size_t n, GXColor *col, bool sel) {
    GXColor on = COL(120, 232, 120), off = COL(214, 120, 120), mod = COL(150, 215, 255);
    *col = sel ? C_YELLOW : C_WHITE;
    switch (row) {
    case R_CANCHA:   snprintf(buf, n, "%s", FIELDS[fieldIdx].name); break;
    case R_TIEMPO:
        if (TIME_OPTS[timeIdx] > 0) snprintf(buf, n, "%d:00", TIME_OPTS[timeIdx]);
        else snprintf(buf, n, "SIN TIEMPO");
        break;
    case R_GOLES:    snprintf(buf, n, "%d", goalLimit); break;
    case R_POR_LADO: snprintf(buf, n, "%d", perSide); break;
    case R_BOTS:     snprintf(buf, n, "%s", botsOn ? "SI" : "NO"); *col = botsOn ? on : off; break;
    case R_NIVEL:    snprintf(buf, n, "%s", BOT_NAMES[botLevel]); if (botLevel != 1) *col = mod; break;
    case R_EQ1: case R_EQ2: case R_EQ3: case R_EQ4: {
        int t = humanTeam[row - R_EQ1];
        snprintf(buf, n, "%s", t ? "AZUL" : "ROJO");
        *col = t ? COL(130, 170, 255) : COL(255, 130, 130);
        break; }
    case R_POTENTE:  snprintf(buf, n, "%s", powerOn ? "SI" : "NO");    *col = powerOn ? on : off; break;
    case R_CURVO:    snprintf(buf, n, "%s", curveOn ? "SI" : "NO");    *col = curveOn ? on : off; break;
    case R_INFINITO: snprintf(buf, n, "%s", infiniteOn ? "SI" : "NO"); *col = infiniteOn ? on : off; break;
    case R_VEL:      snprintf(buf, n, "%d%%", SPEED_OPTS[speedIdx]);   if (speedIdx != 2) *col = mod; break;
    case R_DESL:     snprintf(buf, n, "%s", LEVEL_NAMES[slideIdx]);    if (slideIdx != 2) *col = mod; break;
    case R_FUERZA:   snprintf(buf, n, "%d%%", KICK_OPTS[kickIdx]);     if (kickIdx != 2) *col = mod; break;
    case R_ENERGIA:  snprintf(buf, n, "%s", LEVEL_NAMES[energyIdx]);   if (energyIdx != 2) *col = mod; break;
    case R_REBOTE:   snprintf(buf, n, "%s", LEVEL_NAMES[bounceIdx]);   if (bounceIdx != 2) *col = mod; break;
    case R_TAM:      snprintf(buf, n, "%d%%", SIZE_OPTS[sizeIdx]);     if (sizeIdx != 2) *col = mod; break;
    case R_TEX:      snprintf(buf, n, "%s", TEX_NAMES[texIdx]);        if (texIdx != 0) *col = mod; break;
    default: buf[0] = 0; break;
    }
}

static void drawOptions(void) {
    menuBackground();
    textCenterS(14, 6, "PARTIDA", C_WHITE);
    GXColor on = COL(120, 232, 120), off = COL(214, 120, 120), mod = COL(150, 215, 255);

    // lista de ajustes: se ven 6 filas y se desplaza
    if (optSel < OPT_START) {
        if (optSel < optScroll) optScroll = optSel;
        if (optSel > optScroll + 5) optScroll = optSel - 5;
    }
    for (int i = 0; i < 6; i++) {
        int row = optScroll + i;
        char v[24];
        GXColor vc;
        optionText(row, v, sizeof(v), &vc, optSel == row);
        optionRow(68 + i * 44, OPT_LABELS[row], v, optSel == row, vc);
    }
    // barra de desplazamiento a la izquierda
    float th = 260.0f * 6 / NSET;
    rect(7, 68, 9, 260, (GXColor){ 0, 0, 0, 110 });
    rectG(8, 68 + optScroll * (260 - th) / (NSET - 6), 7, th, COL(232, 242, 228), COL(150, 168, 150));

    // tarjeta de la derecha: cancha o balon segun la fila
    bool teamRows = (optSel >= R_POR_LADO && optSel <= R_EQ4);
    bool tirosRows = (optSel >= R_POTENTE && optSel <= R_INFINITO);
    bool playerRows = (optSel >= R_VEL && optSel <= R_FUERZA);
    bool ballRows = (optSel >= R_ENERGIA && optSel <= R_TEX);
    const Field *f = &FIELDS[fieldIdx];
    char l[40];
    rect(417, 66, 206, 264, C_BLACK);
    rect(420, 69, 200, 258, optSel == R_CANCHA ? C_YELLOW : COL(128, 150, 132));
    rectG(424, 72, 192, 252, COL(112, 132, 118), COL(54, 68, 60));
    rectG(424, 72, 192, 70, (GXColor){ 255, 255, 255, 34 }, (GXColor){ 255, 255, 255, 0 });
    rect(430, 78, 180, 120, C_BLACK);
    if (ballRows) {
        // jugador de referencia y balon al mismo tamano relativo
        rectG(432, 80, 176, 116, shade(f->grass, 1.05f), shade(f->grass, 0.82f));
        float ps = 1.8f;
        drawBadge(474, 140, ps, 0, iconIdx[0], pnum[0], false);
        float br = 9.0f * SIZE_OPTS[sizeIdx] / 100.0f * ps;
        circle(570, 143, br + 2, C_SHADOW);
        circle(570, 140, br + 1.5f, C_BLACK);
        drawBallSkin(570, 140, br, texIdx, 0.6f);
    } else {
        fieldPreview(f, 432, 80, 176, 116);
    }
    rectG(432, 80, 176, 16, (GXColor){ 0, 0, 0, 90 }, (GXColor){ 0, 0, 0, 0 });
    bevel(432, 80, 176, 116, (GXColor){ 0, 0, 0, 120 }, (GXColor){ 255, 255, 255, 70 });
    if (ballRows) {
        textC(520, 204, 3, TEX_NAMES[texIdx], C_WHITE);
        textC(520, 228, 2, "TEXTURA DEL BALON", C_LINE);
    } else {
        textC(520, 204, 3, f->name, C_WHITE);
        textC(520, 228, 2, FIELD_DESC[fieldIdx], C_LINE);
    }
    rect(436, 250, 168, 2, (GXColor){ 199, 230, 189, 70 });
    rect(436, 252, 168, 1, (GXColor){ 0, 0, 0, 90 });
    if (ballRows) {
        textC(520, 258, 2, "BALON", C_GREY);
        snprintf(l, sizeof(l), "ENERGIA: %s", LEVEL_NAMES[energyIdx]);
        textC(520, 276, 2, l, energyIdx != 2 ? mod : C_WHITE);
        snprintf(l, sizeof(l), "REBOTE: %s", LEVEL_NAMES[bounceIdx]);
        textC(520, 292, 2, l, bounceIdx != 2 ? mod : C_WHITE);
        snprintf(l, sizeof(l), "TAMANO: %d%%", SIZE_OPTS[sizeIdx]);
        textC(520, 308, 2, l, sizeIdx != 2 ? mod : C_WHITE);
    } else if (playerRows) {
        textC(520, 258, 2, "JUGADORES", C_GREY);
        snprintf(l, sizeof(l), "VELOCIDAD: %d%%", SPEED_OPTS[speedIdx]);
        textC(520, 276, 2, l, speedIdx != 2 ? mod : C_WHITE);
        snprintf(l, sizeof(l), "DESLICE: %s", LEVEL_NAMES[slideIdx]);
        textC(520, 292, 2, l, slideIdx != 2 ? mod : C_WHITE);
        snprintf(l, sizeof(l), "FUERZA: %d%%", KICK_OPTS[kickIdx]);
        textC(520, 308, 2, l, kickIdx != 2 ? mod : C_WHITE);
    } else if (teamRows) {
        int h[2], b[2];
        composicion(h, b);
        textC(520, 258, 2, "EQUIPOS", C_GREY);
        snprintf(l, sizeof(l), "ROJO: %d JUG + %d BOT", h[0], b[0]);
        textC(520, 278, 1.5f, l, COL(255, 140, 140));
        snprintf(l, sizeof(l), "AZUL: %d JUG + %d BOT", h[1], b[1]);
        textC(520, 294, 1.5f, l, COL(140, 175, 255));
        if (botsOn) snprintf(l, sizeof(l), "NIVEL BOT: %s", BOT_NAMES[botLevel]);
        else snprintf(l, sizeof(l), "SIN BOTS");
        textC(520, 310, 1.5f, l, botsOn ? C_WHITE : C_GREY);
    } else {
        textC(520, 258, 2, "TIROS ESPECIALES", C_GREY);
        textC(520, 276, 2, powerOn ? "POTENTE: SI" : "POTENTE: NO", powerOn ? on : off);
        textC(520, 292, 2, curveOn ? "CURVO: SI" : "CURVO: NO", curveOn ? on : off);
        textC(520, 308, 2, infiniteOn ? "INFINITO: SI" : "INFINITO: NO", infiniteOn ? on : off);
    }
    (void)tirosRows;

    if (optSel == R_INFINITO) {
        textCenterS(333, 1.5f, "BOTON: WIIMOTE 1   NUNCHUK C O B   CLASSIC B", C_YELLOW);
        if (powerOn && curveOn) textCenterS(348, 1.5f, "LANZA EL COMBO: POTENTE Y CURVO A LA VEZ, SIN CARGAR", C_WHITE);
        else if (powerOn)       textCenterS(348, 1.5f, "LANZA EL TIRO POTENTE SIN CARGAR", C_WHITE);
        else if (curveOn)       textCenterS(348, 1.5f, "LANZA EL TIRO CURVO SIN CARGAR", C_WHITE);
        else                    textCenterS(348, 1.5f, "ACTIVA TIRO POTENTE Y O TIRO CURVO PARA USARLO", COL(255, 170, 150));
    } else if (teamRows) {
        textCenterS(338, 2, botsOn ? "LOS BOTS RELLENAN HASTA IGUALAR LOS EQUIPOS"
                                   : "ACTIVA LOS BOTS PARA RELLENAR LOS EQUIPOS", botsOn ? C_YELLOW : C_GREY);
    } else if (optSel >= R_VEL && optSel <= R_TEX) {
        textCenterS(338, 2, "EN AZUL: DISTINTO DEL VALOR NORMAL", mod);
    } else {
        textCenterS(338, 2, "TIROS ESPECIALES: 0.5 S DE CONTACTO",
                    (powerOn || curveOn) ? C_YELLOW : C_GREY);
    }

    button(366, "EMPEZAR", optSel == OPT_START);
    textCenterS(436, 2, "ARRIBA ABAJO: MOVER  A: SIGUIENTE  B: ANTERIOR", C_GREY);
    textCenterS(452, 2, "HOME: VOLVER AL MENU", C_GREY);
}

// ------------------------------------------------------------------
//  Menu de personalizacion (iconos y nombres)
// ------------------------------------------------------------------
#define NAV_U 1
#define NAV_D 2
#define NAV_L 4
#define NAV_R 8

// Direcciones en pantalla segun el tipo de control (Wiimote horizontal, Nunchuk o Classic)
static u32 navHeld(void) {
    u32 out = 0;
    for (int i = 0; i < 4; i++) {
        u32 type = 0;
        if (WPAD_Probe(i, &type) != WPAD_ERR_NONE) continue;
        u32 h = WPAD_ButtonsHeld(i);
        if (type == EXPT_CLASSIC) {
            if (h & WPAD_CLASSIC_BUTTON_UP)    out |= NAV_U;
            if (h & WPAD_CLASSIC_BUTTON_DOWN)  out |= NAV_D;
            if (h & WPAD_CLASSIC_BUTTON_LEFT)  out |= NAV_L;
            if (h & WPAD_CLASSIC_BUTTON_RIGHT) out |= NAV_R;
        } else if (type == EXPT_NUNCHUK) {
            if (h & WPAD_BUTTON_UP)    out |= NAV_U;
            if (h & WPAD_BUTTON_DOWN)  out |= NAV_D;
            if (h & WPAD_BUTTON_LEFT)  out |= NAV_L;
            if (h & WPAD_BUTTON_RIGHT) out |= NAV_R;
        } else {
            // Wiimote horizontal: DERECHA = arriba | IZQUIERDA = abajo | ARRIBA = izquierda | ABAJO = derecha
            if (h & WPAD_BUTTON_RIGHT) out |= NAV_U;
            if (h & WPAD_BUTTON_LEFT)  out |= NAV_D;
            if (h & WPAD_BUTTON_UP)    out |= NAV_L;
            if (h & WPAD_BUTTON_DOWN)  out |= NAV_R;
        }
    }
    return out;
}

// Pulsacion nueva, con repeticion si se mantiene
static u32 navEdge(void) {
    static u32 prev = 0;
    static int hold[4];
    u32 cur = navHeld(), out = 0;
    for (int b = 0; b < 4; b++) {
        u32 bit = 1u << b;
        if (cur & bit) {
            if (!(prev & bit)) { out |= bit; hold[b] = 0; }
            else {
                hold[b]++;
                if (hold[b] >= 18 && ((hold[b] - 18) % 4) == 0) out |= bit;
            }
        } else hold[b] = 0;
    }
    prev = cur;
    return out;
}

static void updateCust(u32 down, u32 nav) {
    bool a = (down & (WPAD_BUTTON_A | WPAD_BUTTON_2)) != 0;
    bool b = (down & (WPAD_BUTTON_B | WPAD_BUTTON_1)) != 0;
    bool home = (down & WPAD_BUTTON_HOME) != 0;
    char *nm = pname[custPlayer];

    if (custEdit) { // escribiendo el nombre
        if ((nav & NAV_L) && custCursor > 0) custCursor--;
        if ((nav & NAV_R) && custCursor < 7) custCursor++;
        if (nav & (NAV_U | NAV_D)) {
            const char *p = strchr(CHARSET, nm[custCursor]);
            int n = (int)strlen(CHARSET);
            int idx = p ? (int)(p - CHARSET) : 0;
            idx = (nav & NAV_U) ? (idx + 1) % n : (idx + n - 1) % n;
            nm[custCursor] = CHARSET[idx];
        }
        if (b) { nm[custCursor] = ' '; if (custCursor > 0) custCursor--; }
        if (a || home) custEdit = false;
        return;
    }
    if (home) { state = ST_MENU; return; }

    // secciones: 0 pestanas, 1 iconos, 2 numero, 3 nombre, 4 volver
    switch (custFocus) {
    case 0: // pestanas de jugador
        if (nav & NAV_L) custPlayer = (custPlayer + 3) % 4;
        if (nav & NAV_R) custPlayer = (custPlayer + 1) % 4;
        if ((nav & NAV_D) || a) custFocus = 1;
        break;
    case 1: { // iconos (se aplican al instante)
        int k = iconIdx[custPlayer];
        if ((nav & NAV_L) && k % 4 > 0) k--;
        if ((nav & NAV_R) && k % 4 < 3 && k + 1 < NICONS) k++;
        if (nav & NAV_D) {
            if (k + 4 < NICONS) k += 4;
            else if (k / 4 < (NICONS - 1) / 4) k = NICONS - 1;   // ultima fila incompleta
            else custFocus = 2;
        }
        if (nav & NAV_U) { if (k >= 4) k -= 4; else custFocus = 0; }
        iconIdx[custPlayer] = k;
        if (a) custFocus = 2;
        if (b) custFocus = 0;
        break; }
    case 2: // numero del jugador (1 a 12); al cambiarlo se muestra el icono NUMERO
        if (nav & NAV_L) { pnum[custPlayer] = (pnum[custPlayer] > 1) ? pnum[custPlayer] - 1 : 12; iconIdx[custPlayer] = 0; }
        if (nav & NAV_R) { pnum[custPlayer] = (pnum[custPlayer] < 12) ? pnum[custPlayer] + 1 : 1; iconIdx[custPlayer] = 0; }
        if (nav & NAV_U) custFocus = 1;
        if ((nav & NAV_D) || a) custFocus = 3;
        if (b) custFocus = 1;
        break;
    case 3: // barra de nombre
        if (nav & NAV_U) custFocus = 2;
        if (nav & NAV_D) custFocus = 4;
        if (a) {
            custEdit = true;
            custCursor = 7;
            for (int k = 0; k < 8; k++) if (nm[k] == ' ') { custCursor = k; break; }
        }
        if (b) custFocus = 2;
        break;
    case 4: // volver
        if (nav & NAV_U) custFocus = 3;
        if (a) state = ST_MENU;
        if (b) custFocus = 3;
        break;
    }
}

static void drawCust(void) {
    menuBackground();
    GXColor frameOff = COL(128, 150, 132);

    // linea superior: pestanas de jugador
    for (int p = 0; p < 4; p++) {
        float x = 20 + p * 152, y = 10, w = 144, h = 40;
        bool selTab = (p == custPlayer);
        bool focus = selTab && custFocus == 0;
        GXColor tc = (p & 1) ? C_BLUE : C_RED;
        rect(x - 3, y - 3, w + 6, h + 6, C_BLACK);
        rect(x - 1, y - 1, w + 2, h + 2, focus ? C_YELLOW : (selTab ? C_WHITE : frameOff));
        rectG(x, y, w, h, selTab ? shade(tc, 1.25f) : shade(tc, 0.65f),
                           selTab ? shade(tc, 0.75f) : shade(tc, 0.35f));
        rectG(x, y, w, h / 2, (GXColor){ 255, 255, 255, 50 }, (GXColor){ 255, 255, 255, 6 });
        rect(x, y + h - 4, w, 4, tc);
        char t[16];
        snprintf(t, sizeof(t), "JUGADOR %d", p + 1);
        textS(x + (w - textWidth(t, 2)) / 2, y + 5, 2, t, C_WHITE);
        char nm[9];
        trimName(p, nm);
        if (nm[0]) textS(x + (w - textWidth(nm, 2)) / 2, y + 21, 2, nm, C_YELLOW);
    }

    // tarjeta de vista previa
    char nm[9];
    trimName(custPlayer, nm);
    rect(17, 59, 206, 220, C_BLACK);
    rect(20, 62, 200, 214, frameOff);
    rectG(23, 65, 194, 208, COL(112, 132, 118), COL(54, 68, 60));
    rectG(23, 65, 194, 70, (GXColor){ 255, 255, 255, 34 }, (GXColor){ 255, 255, 255, 0 });
    drawBadge(120, 138, 3.0f, custPlayer & 1, iconIdx[custPlayer], pnum[custPlayer], true);
    if (nm[0]) textS(120 - textWidth(nm, 3) / 2, 206, 3, nm, C_WHITE);
    else textS(120 - textWidth("SIN NOMBRE", 2) / 2, 210, 2, "SIN NOMBRE", C_GREY);
    textS(120 - textWidth((custPlayer & 1) ? "EQUIPO AZUL" : "EQUIPO ROJO", 2) / 2, 242, 2,
          (custPlayer & 1) ? "EQUIPO AZUL" : "EQUIPO ROJO", (custPlayer & 1) ? C_BLUE : C_RED);

    // cuadricula de iconos: se ven 2 filas y se desplaza al moverte
    {
        int selRow = iconIdx[custPlayer] / 4;
        if (selRow < iconScroll) iconScroll = selRow;
        if (selRow > iconScroll + 1) iconScroll = selRow - 1;
        for (int k = iconScroll * 4; k < NICONS && k < (iconScroll + 2) * 4; k++) {
            float x = 236 + (k % 4) * 98, y = 62 + (k / 4 - iconScroll) * 88, w = 90, h = 80;
            bool sel = (iconIdx[custPlayer] == k);
            bool focus = sel && custFocus == 1;
            rect(x - 3, y - 3, w + 6, h + 6, C_BLACK);
            rect(x - 1, y - 1, w + 2, h + 2, focus ? C_YELLOW : (sel ? C_WHITE : frameOff));
            rectG(x, y, w, h, sel ? COL(122, 142, 126) : COL(84, 100, 90), sel ? COL(60, 74, 64) : COL(40, 50, 44));
            rectG(x, y, w, h / 2, (GXColor){ 255, 255, 255, 40 }, (GXColor){ 255, 255, 255, 5 });
            bevel(x, y, w, h, (GXColor){ 255, 255, 255, 70 }, (GXColor){ 0, 0, 0, 90 });
            if (k >= 8 && k <= 20) drawFlag(k, x + w / 2, y + 32, 27.0f);   // banderas grandes y claras
            else drawBadge(x + w / 2, y + 33, 2.0f, custPlayer & 1, k, pnum[custPlayer], false);
            textS(x + (w - textWidth(ICON_NAMES[k], 1.5f)) / 2, y + 64, 1.5f, ICON_NAMES[k],
                  focus ? C_YELLOW : C_WHITE);
        }
        // barra de desplazamiento
        int rows = (NICONS + 3) / 4;
        float th = 168.0f * 2 / rows;
        float ty = 62 + (rows > 2 ? iconScroll * (168 - th) / (rows - 2) : 0);
        rect(625, 62, 8, 168, (GXColor){ 0, 0, 0, 110 });
        rectG(626, ty, 6, th, COL(232, 242, 228), COL(150, 168, 150));
    }

    // fila del numero de jugador (1 a 12)
    {
        float x = 236, y = 238, w = 384, h = 36;
        bool focus = (custFocus == 2);
        rect(x - 3, y - 3, w + 6, h + 6, C_BLACK);
        rect(x - 1, y - 1, w + 2, h + 2, focus ? C_YELLOW : frameOff);
        rectG(x, y, w, h, focus ? COL(112, 130, 116) : COL(70, 84, 76), focus ? COL(52, 66, 56) : COL(34, 44, 38));
        rectG(x, y, w, h / 2, (GXColor){ 255, 255, 255, 46 }, (GXColor){ 255, 255, 255, 6 });
        bevel(x, y, w, h, (GXColor){ 255, 255, 255, 70 }, (GXColor){ 0, 0, 0, 90 });
        rectG(x, y, 6, h, focus ? COL(255, 238, 140) : COL(186, 204, 190), focus ? COL(222, 176, 40) : COL(110, 128, 116));
        textS(x + 18, y + 8, 3, "NUMERO", C_WHITE);
        char v[16];
        snprintf(v, sizeof(v), "< %d >", pnum[custPlayer]);
        textS(x + w - 14 - textWidth(v, 3), y + 8, 3, v, focus ? C_YELLOW : C_WHITE);
    }

    // barra de nombre
    float by = 290;
    textS(24, by + 10, 3, "NOMBRE", C_WHITE);
    for (int k = 0; k < 8; k++) {
        float x = 190 + k * 54, w = 50, h = 40;
        bool cur = custEdit && k == custCursor;
        rect(x - 2, by - 2, w + 4, h + 4, C_BLACK);
        rect(x - 1, by - 1, w + 2, h + 2, cur ? C_YELLOW : (custFocus == 3 ? C_YELLOW : frameOff));
        rectG(x, by, w, h, COL(22, 30, 26), COL(50, 62, 54));
        if (cur) rect(x, by, w, h, (GXColor){ 250, 215, 70, 50 });
        bevel(x, by, w, h, (GXColor){ 0, 0, 0, 130 }, (GXColor){ 255, 255, 255, 60 });
        char ch[2] = { pname[custPlayer][k], 0 };
        if (ch[0] != ' ') textS(x + (w - 15) / 2, by + (h - 21) / 2, 3, ch, C_WHITE);
        else rect(x + 14, by + h - 11, 22, 3, (GXColor){ 255, 255, 255, 70 });
        if (cur && ((uiFrame / 20) & 1)) rect(x + 8, by + h - 6, 34, 4, C_YELLOW);
    }

    button(352, "VOLVER", custFocus == 4);

    const char *h1, *h2;
    if (custEdit)               { h1 = "IZQ DER: MOVER  ARRIBA ABAJO: LETRA"; h2 = "A: LISTO  B: BORRAR  HOME: SALIR"; }
    else if (custFocus == 0)    { h1 = "IZQUIERDA DERECHA: ELEGIR JUGADOR";    h2 = "ABAJO: ICONOS  HOME: VOLVER"; }
    else if (custFocus == 1)    { h1 = "MUEVE PARA ELEGIR EL ICONO";           h2 = "A: SIGUIENTE  B: JUGADORES  HOME: VOLVER"; }
    else if (custFocus == 2)    { h1 = "IZQUIERDA DERECHA: NUMERO DEL 1 AL 12"; h2 = "ARRIBA ABAJO: CAMBIAR DE SECCION"; }
    else if (custFocus == 3)    { h1 = "A: ESCRIBIR EL NOMBRE";                h2 = "ARRIBA ABAJO: CAMBIAR DE SECCION"; }
    else                        { h1 = "A: VOLVER AL MENU";                    h2 = "ARRIBA: SECCION ANTERIOR"; }
    textCenterS(430, 2, h1, C_WHITE);
    textCenterS(448, 2, h2, C_GREY);
}

// ------------------------------------------------------------------
//  main
// ------------------------------------------------------------------
int main(void) {
    initVideo();

    WPAD_Init();
    step("4 - WPAD_Init listo");
    WPAD_SetDataFormat(WPAD_CHAN_ALL, WPAD_FMT_BTNS_ACC_IR);
    step("5 - formato de datos WPAD listo");
    SYS_SetPowerCallback(onPower);
    WPAD_SetPowerButtonCallback(onWpadPower);
    step("6 - callbacks de apagado listos");
    step("7 - iniciando el juego...");

    srand((unsigned)gettime());   // el saque inicial depende de la hora
    int frames = 0;
    u64 lastT = gettime();
    while (running) {
        WPAD_ScanPads();
        u32 down = 0;
        // Ignorar botones el primer segundo (el A con el que se abrio el juego)
        if (++frames > 60) down = menuButtons();
        u32 nav = navEdge();
        if (frames <= 60) nav = 0;
        uiFrame++;

        u64 now = gettime();
        dtMs = ticks_to_millisecs(now - lastT);
        if (dtMs > 100) dtMs = 100;
        lastT = now;

        if (state == ST_MENU) {
            if ((down & (WPAD_BUTTON_UP | WPAD_BUTTON_RIGHT)) && menuSel > 0) menuSel--;
            if ((down & (WPAD_BUTTON_DOWN | WPAD_BUTTON_LEFT)) && menuSel < 2) menuSel++;
            if (down & (WPAD_BUTTON_A | WPAD_BUTTON_1 | WPAD_BUTTON_2)) {
                if (menuSel == 0) { state = ST_OPT; optSel = OPT_START; }            // JUGAR abre la partida
                else if (menuSel == 1) { state = ST_CUST; custFocus = 0; custEdit = false; }
                else running = false;
            }
            if (down & WPAD_BUTTON_HOME) running = false;
            if (state == ST_MENU) drawMenu();
            else if (state == ST_OPT) drawOptions();
            else drawCust();
        } else if (state == ST_CUST) {
            updateCust(down, nav);
            if (state == ST_CUST) drawCust(); else drawMenu();
        } else if (state == ST_OPT) {
            if ((down & (WPAD_BUTTON_UP | WPAD_BUTTON_RIGHT)) && optSel > 0) optSel--;
            if ((down & (WPAD_BUTTON_DOWN | WPAD_BUTTON_LEFT)) && optSel < OPT_ROWS - 1) optSel++;
            if (down & (WPAD_BUTTON_A | WPAD_BUTTON_2)) {
                if (optSel == OPT_START) startMatch(); else optChange(optSel, +1);
            }
            if (down & (WPAD_BUTTON_B | WPAD_BUTTON_1)) {
                if (optSel == OPT_START) state = ST_MENU; else optChange(optSel, -1);
            }
            if (down & WPAD_BUTTON_HOME) state = ST_MENU;
            if (state == ST_OPT) drawOptions();
            else if (state == ST_MENU) drawMenu();
            else drawGame();
        } else {
            if (down & WPAD_BUTTON_HOME) state = ST_MENU;
            else if (state == ST_END) {
                if (down & WPAD_BUTTON_A) state = ST_MENU;
            } else stepGame();
            if (state == ST_MENU) drawMenu(); else drawGame();
        }
        present();
    }
    exit(0); // vuelve al Homebrew Channel
    return 0;
}
