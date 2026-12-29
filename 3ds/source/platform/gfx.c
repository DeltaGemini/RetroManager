#include "gfx.h"
#include "../core/util.h"

#include <jpeglib.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static C3D_RenderTarget *top_target, *top_right, *bottom_target;
static float slider;      /* the 3D slider this frame, 0..1 */
static int eye;           /* 0 left, 1 right: which top-screen pass is being drawn */
static float shift;       /* pixels added to x for what is drawn now (stereo depth), 0 on the bottom screen */
#define DEPTH_PIXELS 5.0f /* per eye, at the slider's top and a layer of 1 */
static C2D_TextBuf text_buf;
static C2D_Font font;

int gfx_init(void) {
    gfxInitDefault();
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) return -1;
    if (!C2D_Init(C2D_DEFAULT_MAX_OBJECTS)) return -1;
    C2D_Prepare();
    top_target = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    top_right = C2D_CreateScreenTarget(GFX_TOP, GFX_RIGHT);
    bottom_target = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    text_buf = C2D_TextBufNew(16384);   /* room for two passes of the top screen */
    font = C2D_FontLoadSystem(CFG_REGION_USA);   /* the console's own font; covers Latin, Japanese, Korean, Chinese */
    return text_buf ? 0 : -1;
}

void gfx_exit(void) {
    if (text_buf) C2D_TextBufDelete(text_buf);
    if (font) C2D_FontFree(font);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
}

int gfx_begin(void) {
    if (!aptMainLoop()) return 0;
    slider = osGet3DSliderState();
    if (slider < 0.02f) slider = 0;
    gfxSet3D(slider > 0);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TextBufClear(text_buf);
    return 1;
}

int gfx_top_pass(int pass) {
    if (pass >= (slider > 0 ? 2 : 1)) return 0;
    eye = pass;
    shift = 0;
    C3D_RenderTarget *t = pass ? top_right : top_target;
    C2D_TargetClear(t, C2D_Color32(0x12, 0x14, 0x1a, 0xff));
    C2D_SceneBegin(t);
    return 1;
}

/* What stands out is moved towards the middle for each eye: right in the left eye's picture, left in the right's. */
void gfx_depth(float layer) { shift = (eye ? -1.0f : 1.0f) * slider * layer * DEPTH_PIXELS; }

void gfx_bottom(void) {
    shift = 0;
    C2D_TargetClear(bottom_target, C2D_Color32(0x16, 0x19, 0x21, 0xff));
    C2D_SceneBegin(bottom_target);
}

void gfx_end(void) { C3D_FrameEnd(0); }

void gfx_rect(float x, float y, float w, float h, u32 color) { C2D_DrawRectSolid(x + shift, y, 0.0f, w, h, color); }

static int draw(C2D_Text *t, float x, float y, float size, u32 color, float wrap) {
    C2D_TextOptimize(t);
    C2D_DrawText(t, C2D_WithColor | (wrap > 0 ? C2D_WordWrap : 0), x + shift, y, 0.5f, size, size, color, wrap);
    return 0;
}

float gfx_text_width(const char *s, float size) {
    C2D_Text t;
    float w = 0, h = 0;
    if (!C2D_TextFontParse(&t, font, text_buf, s)) return 0;
    C2D_TextGetDimensions(&t, size, size, &w, &h);
    return w;
}

void gfx_text(float x, float y, float size, u32 color, const char *s, float max_w) {
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s", s);
    for (char *p = tmp; *p; p++) if (*p == '\n') *p = ' ';
    if (max_w > 0) {
        for (int tries = 0; tries < 5; tries++) {
            float w = gfx_text_width(tmp, size);
            size_t len = strlen(tmp);
            if (w <= max_w || len < 4) break;
            size_t cut = (size_t)((float)len * max_w / w) - 2;
            if (cut >= len) cut = len - 1;
            while (cut > 0 && ((unsigned char)tmp[cut] & 0xC0) == 0x80) cut--;   /* not inside a UTF-8 character */
            strcpy(tmp + cut, "...");
        }
    }
    C2D_Text t;
    if (C2D_TextFontParse(&t, font, text_buf, tmp)) draw(&t, x, y, size, color, 0);
}

void gfx_paragraph(float x, float y, float w, float size, u32 color, const char *s, int max_lines) {
    /* the line height is about 1.25 x the size's em; cut the text to what the lines can hold (about w/(size*14) letters a line) */
    size_t room = (size_t)((float)max_lines * w / (size * 15.0f));
    char tmp[900];
    size_t len = strlen(s);
    if (len > room) len = room;
    if (len > sizeof tmp - 4) len = sizeof tmp - 4;
    memcpy(tmp, s, len);
    tmp[len] = 0;
    if (len < strlen(s)) {
        while (len > 0 && ((unsigned char)tmp[len - 1] & 0xC0) == 0x80) tmp[--len] = 0;
        if (len) tmp[--len] = 0;   /* the byte that started a cut character */
        strcat(tmp, "...");
    }
    C2D_Text t;
    if (C2D_TextFontParse(&t, font, text_buf, tmp)) draw(&t, x, y, size, color, w);
}

/* ---- pictures ---- */

typedef struct {
    struct jpeg_error_mgr pub;
    jmp_buf jump;
} JpegErr;

static void jpeg_fail(j_common_ptr c) { longjmp(((JpegErr *)c->err)->jump, 1); }

static unsigned pow2_at_least(unsigned n) {
    unsigned p = 8;
    while (p < n) p <<= 1;
    return p;
}

int pic_load_jpeg(Pic *p, const unsigned char *data, size_t len) {
    memset(p, 0, sizeof *p);
    struct jpeg_decompress_struct cinfo;
    JpegErr err;
    cinfo.err = jpeg_std_error(&err.pub);
    err.pub.error_exit = jpeg_fail;
    unsigned char *row = NULL;
    int have_tex = 0;
    if (setjmp(err.jump)) {
        jpeg_destroy_decompress(&cinfo);
        free(row);
        if (have_tex) C3D_TexDelete(&p->tex);
        memset(p, 0, sizeof *p);
        return -1;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, data, len);
    jpeg_read_header(&cinfo, TRUE);
    cinfo.out_color_space = JCS_RGB;
    /* the GPU takes textures up to 1024, but ours are small: shrink anything past 256 either way */
    cinfo.scale_num = 1;
    cinfo.scale_denom = 1;
    while ((cinfo.image_width / cinfo.scale_denom > 256 || cinfo.image_height / cinfo.scale_denom > 256) && cinfo.scale_denom < 8) cinfo.scale_denom *= 2;
    jpeg_start_decompress(&cinfo);
    unsigned w = cinfo.output_width, h = cinfo.output_height;
    if (w > 512 || h > 512 || !w || !h) { jpeg_abort_decompress(&cinfo); jpeg_destroy_decompress(&cinfo); return -1; }
    unsigned tw = pow2_at_least(w), th = pow2_at_least(h);
    if (!C3D_TexInit(&p->tex, (u16)tw, (u16)th, GPU_RGBA8)) { jpeg_abort_decompress(&cinfo); jpeg_destroy_decompress(&cinfo); return -1; }
    have_tex = 1;
    row = malloc((size_t)w * 3);
    if (!row) longjmp(err.jump, 1);
    /* The texture is filled by the CPU, in the GPU's own order (tiles, Z order), the picture's first row in memory row 0, which
       the GPU reads at v = 1 (see tex_memory_row). The display transfer's flip put it at the other end: upside down, cut off. */
    u32 *texels = (u32 *)p->tex.data;
    memset(texels, 0, (size_t)tw * th * 4);
    while (cinfo.output_scanline < h) {
        unsigned y = cinfo.output_scanline;
        JSAMPROW rp = row;
        jpeg_read_scanlines(&cinfo, &rp, 1);
        unsigned tex_row = tex_memory_row(y, th);
        for (unsigned x = 0; x < w; x++)
            texels[tex_tile_offset(tw, x, tex_row)] = ((u32)row[x * 3] << 24) | ((u32)row[x * 3 + 1] << 16) | ((u32)row[x * 3 + 2] << 8) | 0xFF;
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    free(row);
    row = NULL;
    GSPGPU_FlushDataCache(p->tex.data, tw * th * 4);
    C3D_TexSetFilter(&p->tex, GPU_LINEAR, GPU_LINEAR);

    p->sub.width = (u16)w;
    p->sub.height = (u16)h;
    p->sub.left = 0.0f;
    p->sub.top = 1.0f;
    p->sub.right = (float)w / (float)tw;
    p->sub.bottom = 1.0f - (float)h / (float)th;
    p->img.tex = &p->tex;
    p->img.subtex = &p->sub;
    p->ok = 1;
    return 0;
}

void pic_free(Pic *p) {
    if (p->ok) C3D_TexDelete(&p->tex);
    memset(p, 0, sizeof *p);
}

int pic_width(const Pic *p) { return p->ok ? p->sub.width : 0; }
int pic_height(const Pic *p) { return p->ok ? p->sub.height : 0; }

void pic_draw_fit(const Pic *p, float x, float y, float w, float h) {
    if (!p->ok) return;
    float s = w / p->sub.width;
    if (h / p->sub.height < s) s = h / p->sub.height;
    float dw = p->sub.width * s, dh = p->sub.height * s;
    C2D_DrawImageAt(p->img, shift + x + (w - dw) / 2, y + (h - dh) / 2, 0.4f, NULL, s, s);
}
