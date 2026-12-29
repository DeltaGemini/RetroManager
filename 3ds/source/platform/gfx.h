/* Drawing and input on the 3DS: two screens, text, pictures. */
#ifndef RM_GFX_H
#define RM_GFX_H
#include <3ds.h>
#include <citro2d.h>
#include <stddef.h>

#define TOP_W 400
#define BOT_W 320
#define SCREEN_H 240

/* A frame is: gfx_begin, the top screen drawn inside FOR_TOP_EYES { ... }, gfx_bottom(), draw, gfx_end. gfx_begin returns 0 once
   the app should quit.
   With the console's 3D slider up, FOR_TOP_EYES runs its block twice, once per eye; with it down, once. Inside it, gfx_depth(layer)
   sets how far what is drawn next stands out of the screen (0: in it; 1: the most; the slider scales it). The drawing must be
   repeatable: no state changes inside. */
int gfx_init(void);
void gfx_exit(void);
int gfx_begin(void);
int gfx_top_pass(int pass);   /* see FOR_TOP_EYES: 1 while there is a pass `pass` to draw, else 0 */
#define FOR_TOP_EYES for (int gfx_pass_ = 0; gfx_top_pass(gfx_pass_); gfx_pass_++)
void gfx_depth(float layer);
void gfx_bottom(void);
void gfx_end(void);

void gfx_clear_text(void);
void gfx_rect(float x, float y, float w, float h, u32 color);
/* One line, cut with "..." to fit `max_w` (0: no limit). */
void gfx_text(float x, float y, float size, u32 color, const char *s, float max_w);
/* Wrapped text in a box; stops after `max_lines`. */
void gfx_paragraph(float x, float y, float w, float size, u32 color, const char *s, int max_lines);
float gfx_text_width(const char *s, float size);

typedef struct {
    C3D_Tex tex;
    Tex3DS_SubTexture sub;
    C2D_Image img;
    int ok;
} Pic;

/* Decode a JPEG into a texture. 0 on success. */
int pic_load_jpeg(Pic *p, const unsigned char *data, size_t len);
void pic_free(Pic *p);
/* Draw it scaled to fit the box, centred. */
void pic_draw_fit(const Pic *p, float x, float y, float w, float h);
int pic_width(const Pic *p);
int pic_height(const Pic *p);

#endif
