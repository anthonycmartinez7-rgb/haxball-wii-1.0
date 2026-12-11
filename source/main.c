// DIAGNOSTICO: muestra cada paso del arranque en pantalla
#include <gccore.h>
#include <wiiuse/wpad.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_FIFO_SIZE (256 * 1024)

static void *xfb = NULL;
static GXRModeObj *rmode = NULL;

static void step(const char *m) {
    printf("%s\n", m);
    for (int i = 0; i < 90; i++) VIDEO_WaitVSync();
}

int main(void) {
    VIDEO_Init();
    rmode = VIDEO_GetPreferredMode(NULL);
    xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
    console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight,
                 rmode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(rmode);
    VIDEO_SetNextFramebuffer(xfb);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (rmode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();

    printf("\x1b[2;0H");
    step("1 - video listo");

    void *fifo = memalign(32, DEFAULT_FIFO_SIZE);
    if (!fifo) { step("ERROR: no hay memoria para el FIFO"); exit(0); }
    memset(fifo, 0, DEFAULT_FIFO_SIZE);
    step("2 - memoria FIFO reservada");

    GX_Init(fifo, DEFAULT_FIFO_SIZE);
    step("3 - GX_Init listo");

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
    GX_SetDispCopyGamma(GX_GM_1_0);
    step("4 - configuracion de pantalla GX lista");

    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XY, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetNumChans(1);
    GX_SetNumTexGens(0);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
    Mtx44 proj;
    guOrtho(proj, 0, 480, 0, 640, 0, 300);
    GX_LoadProjectionMtx(proj, GX_ORTHOGRAPHIC);
    Mtx mv;
    guMtxIdentity(mv);
    GX_LoadPosMtxImm(mv, GX_PNMTX0);
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    step("5 - formato de dibujo listo");

    WPAD_Init();
    step("6 - WPAD_Init listo");

    step("7 - dibujando un cuadro rojo (debe aparecer 5 segundos)");

    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position2f32(200, 140); GX_Color4u8(230, 40, 40, 255);
    GX_Position2f32(440, 140); GX_Color4u8(230, 40, 40, 255);
    GX_Position2f32(440, 340); GX_Color4u8(230, 40, 40, 255);
    GX_Position2f32(200, 340); GX_Color4u8(230, 40, 40, 255);
    GX_End();
    GX_SetColorUpdate(GX_TRUE);
    GX_CopyDisp(xfb, GX_TRUE);
    GX_DrawDone();
    VIDEO_Flush();

    for (int i = 0; i < 300; i++) VIDEO_WaitVSync();
    exit(0);
    return 0;
}
