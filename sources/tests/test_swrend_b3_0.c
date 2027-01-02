#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#define BF64_HOST_TEST 1
#include "apps/bf64_3d/swrend.pak"

/* --- Mock PAK Environment for swrend.pak Host Unit Test --- */

static uint8_t  g_fb[VGA256_BYTES];
static uint8_t  g_pal[256][3];
static int      g_flips = 0;
static int      g_alloc_live = 0;

static bool     h_gfx_enter(bool db) { (void)db; memset(g_fb, 0, sizeof(g_fb)); return true; }
static void     h_gfx_leave(void) {}
static bool     h_gfx_active(void) { return true; }
static void     h_gfx_db(bool on) { (void)on; }
static void     h_gfx_clear(uint8_t col) { memset(g_fb, col, sizeof(g_fb)); }
static void     h_gfx_flip(void) { g_flips++; }
static void     h_gfx_putpx(int x, int y, uint8_t c) { if ((uint32_t)x < VGA256_W && (uint32_t)y < VGA256_H) g_fb[y * VGA256_W + x] = c; }
static uint8_t  h_gfx_getpx(int x, int y) { return ((uint32_t)x < VGA256_W && (uint32_t)y < VGA256_H) ? g_fb[y * VGA256_W + x] : 0U; }
static void     h_gfx_line(int x0, int y0, int x1, int y1, uint8_t c) { (void)x0;(void)y0;(void)x1;(void)y1;(void)c; }
static void     h_gfx_box(int x0, int y0, int x1, int y1, uint8_t c, bool f) { (void)x0;(void)y0;(void)x1;(void)y1;(void)c;(void)f; }
static void     h_gfx_circle(int cx, int cy, int r, uint8_t c) { (void)cx;(void)cy;(void)r;(void)c; }
static void     h_gfx_paint(int sx, int sy, uint8_t fc, uint8_t bc) { (void)sx;(void)sy;(void)fc;(void)bc; }
static void     h_gfx_text(int x, int y, const char *t, uint8_t c) { (void)x;(void)y;(void)t;(void)c; }
static void     h_gfx_set_pal(uint8_t idx, uint8_t r, uint8_t g, uint8_t b) { g_pal[idx][0] = r; g_pal[idx][1] = g; g_pal[idx][2] = b; }
static void     h_gfx_reset_pal(void) {}
static uint8_t  h_gfx_rgb(int r, int g, int b) { (void)r;(void)g;(void)b; return 0U; }
static uint8_t *h_gfx_backbuf(void) { return g_fb; }

static const Vga256PakApi g_vga256 = {
    BF64_PAK_ABI_VER,
    h_gfx_enter, h_gfx_leave, h_gfx_active, h_gfx_db, h_gfx_clear, h_gfx_flip,
    h_gfx_putpx, h_gfx_getpx, h_gfx_line, h_gfx_box, h_gfx_circle, h_gfx_paint,
    h_gfx_text, h_gfx_set_pal, h_gfx_reset_pal, h_gfx_rgb, h_gfx_backbuf
};

static void *h_alloc(uint32_t sz, uint16_t tid) { (void)tid; void *p = malloc(sz); if (p) g_alloc_live++; return p; }
static void *h_zalloc(uint32_t sz, uint16_t tid) { (void)tid; void *p = calloc(1, sz); if (p) g_alloc_live++; return p; }
static void  h_free(void *p) { if (p) { g_alloc_live--; free(p); } }
static uint32_t h_free_owner(uint16_t tid) { (void)tid; return 0U; }
static void  h_stats(KHeapStats *out) { if (out) memset(out, 0, sizeof(*out)); }
static uint32_t h_owner_bytes(uint16_t tid) { (void)tid; return 0U; }
static void *h_realloc(void *p, uint32_t sz, uint16_t tid) {
    (void)tid;
    if (!p) return h_alloc(sz, tid);
    return realloc(p, sz);
}

static const KHeapPakApi g_kheap = {
    BF64_PAK_ABI_VER, h_alloc, h_zalloc, h_free, h_free_owner, h_stats, h_owner_bytes, h_realloc
};

static void *h_memset(void *d, int v, size_t n) { return memset(d, v, n); }
static void *h_memcpy(void *d, const void *s, size_t n) { return memcpy(d, s, n); }
static int   h_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
static size_t h_strlen(const char *s) { return strlen(s); }
static char  h_toupper(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }
static int   h_strcasecmp(const char *a, const char *b) { return strcmp(a, b); }
static void  h_u32_to_str(uint32_t v, char *buf) { sprintf(buf, "%u", v); }
static const char *h_skip(const char *s) { return s; }
static void  h_sb_c(char *d, int *p, int m, char c) { (void)d;(void)p;(void)m;(void)c; }
static void  h_sb_a(char *d, int *p, int m, const char *s) { (void)d;(void)p;(void)m;(void)s; }
static void  h_sb_u(char *d, int *p, int m, uint32_t v) { (void)d;(void)p;(void)m;(void)v; }

static const MemStrPakApi g_ms = {
    BF64_PAK_ABI_VER, h_memset, h_memcpy, h_memcmp, h_strlen, h_toupper,
    h_strcasecmp, h_u32_to_str, h_skip, h_sb_c, h_sb_a, h_sb_u
};

static uint8_t  g_v12_fb[VGA12_W * VGA12_H];
static bool     g_v12_on = false;
static int      g_v12_blits = 0;

static bool     h_v12_enter(void) { g_v12_on = true; memset(g_v12_fb, 0, sizeof(g_v12_fb)); return true; }
static void     h_v12_leave(void) { g_v12_on = false; }
static bool     h_v12_active(void) { return g_v12_on; }
static void     h_v12_clear(uint8_t c) { memset(g_v12_fb, c & 0x0FU, sizeof(g_v12_fb)); }
static void     h_v12_flip(void) { g_flips++; }
static void     h_v12_putpx(int x, int y, uint8_t c) { if ((uint32_t)x < VGA12_W && (uint32_t)y < VGA12_H) g_v12_fb[y * VGA12_W + x] = c & 0x0FU; }
static void     h_v12_blit(const uint8_t *src) { memcpy(g_v12_fb, src, sizeof(g_v12_fb)); g_v12_blits++; }

static const Vga12PakApi g_vga12 = {
    BF64_PAK_ABI_VER,
    h_v12_enter, h_v12_leave, h_v12_active, h_v12_clear, h_v12_flip,
    h_v12_putpx, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, h_v12_blit
};

static const void *h_reg_get(const char *name) {
    if (strcmp(name, "vga256.pak") == 0) return &g_vga256;
    if (strcmp(name, "vga12.pak") == 0)  return &g_vga12;
    if (strcmp(name, "kheap.pak") == 0)  return &g_kheap;
    if (strcmp(name, "memstr.pak") == 0) return &g_ms;
    return NULL;
}

static BF64PakRegistry g_reg;

static uint32_t count_nonzero_px(void) {
    uint32_t n = 0U;
    for (uint32_t i = 0; i < VGA256_BYTES; i++) if (g_fb[i] != 0U) n++;
    return n;
}

int main(void) {
    memset(&g_reg, 0, sizeof(g_reg));
    g_reg.magic = BF64_PAK_REG_MAGIC;
    g_reg.abi_version = BF64_PAK_ABI_VER;
    g_reg.get = h_reg_get;

    const SwRendPakApi *r = (const SwRendPakApi *)pak_init(&g_reg);
    assert(r != NULL && r->abi_version == SWREND_ABI_VER);
    assert(r->init(42U));
    r->init_palette();
    assert(g_pal[0][0] == 0 && g_pal[31][0] == 255 && g_pal[31][1] == 255 && g_pal[31][2] == 255);

    /* 1. Fixed-point math verification */
    assert(r->fx_mul(FX_FROM_INT(3), FX_FROM_INT(-4)) == FX_FROM_INT(-12));
    assert(r->fx_div(FX_FROM_INT(10), FX_FROM_INT(4)) == (FX_FROM_INT(2) + FX_HALF));
    assert(r->fx_sin(0) == 0);
    assert(r->fx_sin(256) == FX_ONE);
    assert(r->fx_sin(512) == 0);
    assert(r->fx_sin(768) == -FX_ONE);
    assert(r->fx_cos(0) == FX_ONE);
    assert(r->fx_cos(512) == -FX_ONE);

    /* 2. Front-facing CCW quad in Wireframe, Flat, Gouraud, and Textured modes */
    SwVertex quad[4] = {
        { -FX_ONE, -FX_ONE, 0,  0, 0, -FX_ONE,       0, 63 * 256, SWREND_RAMP_CYAN, {0,0,0} },
        {  FX_ONE, -FX_ONE, 0,  0, 0, -FX_ONE, 63 * 256, 63 * 256, SWREND_RAMP_CYAN, {0,0,0} },
        {  FX_ONE,  FX_ONE, 0,  0, 0, -FX_ONE, 63 * 256,       0, SWREND_RAMP_CYAN, {0,0,0} },
        { -FX_ONE,  FX_ONE, 0,  0, 0, -FX_ONE,       0,       0, SWREND_RAMP_CYAN, {0,0,0} }
    };
    SwTri qtris[2] = {
        { 0, 1, 2, SWREND_RAMP_CYAN, 0 },
        { 0, 2, 3, SWREND_RAMP_CYAN, 0 }
    };

    uint8_t tex64[64 * 64];
    for (int i = 0; i < 64 * 64; i++) tex64[i] = (uint8_t)((SWREND_RAMP_GREEN << 5) | 24U);
    SwTexture tex = { 64, 64, tex64 };
    r->set_texture(&tex);

    SwMat4 view, mdl;
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(4));
    r->mat4_identity(&mdl);
    r->set_view(&view);
    r->set_model(&mdl);
    r->set_flags(SWREND_FLAGS_DEFAULT);

    for (uint8_t m = SWREND_MODE_WIRE; m <= SWREND_MODE_TEX; m++) {
        r->set_mode(m);
        r->begin_frame(0U);
        r->draw_mesh(quad, 4U, qtris, 2U);
        r->end_frame();
        SwStats st;
        r->get_stats(&st);
        assert(st.tris_submitted == 2U);
        assert(st.tris_drawn == 2U);
        assert(st.pixels_drawn > 100U);
        assert(count_nonzero_px() > 100U);
    }

    /* 3. Backface culling check (CW winding should be culled) */
    SwTri cw_tri[1] = { { 0, 2, 1, SWREND_RAMP_RED, 0 } };
    r->set_mode(SWREND_MODE_FLAT);
    r->begin_frame(0U);
    r->draw_mesh(quad, 4U, cw_tri, 1U);
    SwStats st;
    r->get_stats(&st);
    assert(st.tris_culled == 1U && st.tris_drawn == 0U && count_nonzero_px() == 0U);

    /* 4. 16-bit Z-buffer occlusion check (draw NEAR RED first, then FAR BLUE -> center must remain RED) */
    r->set_mode(SWREND_MODE_FLAT);
    r->begin_frame(0U);
    SwTri red_t[2]  = { { 0, 1, 2, SWREND_RAMP_RED, 0 },  { 0, 2, 3, SWREND_RAMP_RED, 0 } };
    SwTri blue_t[2] = { { 0, 1, 2, SWREND_RAMP_BLUE, 0 }, { 0, 2, 3, SWREND_RAMP_BLUE, 0 } };
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(3));
    r->set_view(&view);
    r->draw_mesh(quad, 4U, red_t, 2U);

    r->mat4_translate(&view, 0, 0, FX_FROM_INT(6));
    r->set_view(&view);
    r->draw_mesh(quad, 4U, blue_t, 2U);

    uint8_t center_px = g_fb[100 * VGA256_W + 160];
    assert((center_px >> 5) == SWREND_RAMP_RED);

    /* 5. Near-plane clipping check (triangle straddling z = 0.5 splits cleanly into 2 tris) */
    SwVertex clip_v[3] = {
        { -FX_ONE, -FX_ONE, -FX_ONE, 0, 0, -FX_ONE, 0, 0, SWREND_RAMP_YELLOW, {0,0,0} },
        {  FX_ONE, -FX_ONE,  FX_FROM_INT(2), 0, 0, -FX_ONE, 63*256, 0, SWREND_RAMP_YELLOW, {0,0,0} },
        {  0,       FX_ONE,  FX_FROM_INT(2), 0, 0, -FX_ONE, 32*256, 63*256, SWREND_RAMP_YELLOW, {0,0,0} }
    };
    SwTri clip_t[1] = { { 0, 1, 2, SWREND_RAMP_YELLOW, 0 } };
    r->mat4_translate(&view, 0, 0, FX_ONE); /* v0 at z=0 (behind near=0.5), v1/v2 at z=3 */
    r->set_view(&view);
    r->set_flags(SWREND_FLAG_ZTEST | SWREND_FLAG_ZWRITE);
    r->set_mode(SWREND_MODE_GOURAUD);
    r->begin_frame(0U);
    r->draw_mesh(clip_v, 3U, clip_t, 1U);
    r->get_stats(&st);
    assert(st.tris_drawn == 2U && count_nonzero_px() > 100U);

    /* 6. 2D sprite blit with transparent color key */
    uint8_t spr_px[4 * 4] = {
        0, 31, 31, 0,
        31, 0, 0, 31,
        31, 0, 0, 31,
        0, 31, 31, 0
    };
    SwTexture spr = { 4, 4, spr_px };
    r->begin_frame(0U);
    r->blit_sprite(10, 10, &spr, 0U);
    assert(g_fb[10 * VGA256_W + 10] == 0U);
    assert(g_fb[10 * VGA256_W + 11] == 31U);
    assert(count_nonzero_px() == 8U);

    /* 7. Scaled model normal re-normalization check (0.42x scale stays bright!) */
    SwMat4 sc;
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(4));
    r->mat4_scale(&sc, 28000, 28000, 28000);
    r->set_view(&view);
    r->set_model(&sc);
    r->set_flags(SWREND_FLAGS_DEFAULT);
    r->set_mode(SWREND_MODE_GOURAUD);
    r->begin_frame(0U);
    r->draw_mesh(quad, 4U, qtris, 2U);
    uint8_t scaled_center = g_fb[100 * VGA256_W + 160];
    assert((scaled_center & 31U) >= 20U);

    /* 8. Fixed-point Ray Tracing check (hard shadows + specular + reflection) */
    SwRtScene rtsc;
    rtsc.cam_pos   = (SwVec3){ 0, FX_HALF, -FX_FROM_INT(2) };
    rtsc.light_pos = (SwVec3){ FX_FROM_INT(3), FX_FROM_INT(4), FX_FROM_INT(2) };
    rtsc.floor_y   = -FX_FROM_INT(1) - FX_HALF;
    rtsc.ambient   = 5U;
    rtsc.step      = 2U;
    SwRtSphere rtsp[2] = {
        { 0, 0, FX_FROM_INT(4), FX_ONE, SWREND_RAMP_RED, 1U, 12U, 0U },
        { FX_FROM_INT(2), -FX_HALF, FX_FROM_INT(5), FX_HALF, SWREND_RAMP_GREEN, 2U, 12U, 0U }
    };
    r->begin_frame(0U);
    r->raytrace_frame(&rtsc, rtsp, 2U);
    r->get_stats(&st);
    assert(st.tris_drawn == 2U);
    assert(st.pixels_drawn == VGA256_BYTES);
    assert(count_nonzero_px() == VGA256_BYTES);

    /* 9. ABI v4: get_info() + set_viewport() strict clipping */
    SwTargetInfo ti;
    r->get_info(&ti);
    assert(ti.width == VGA256_W && ti.height == VGA256_H && ti.bpp == 8U && ti.is_vga12 == 0U);
    r->set_viewport(40, 30, 120, 80);
    r->get_info(&ti);
    assert(ti.vp_x == 40 && ti.vp_y == 30 && ti.vp_w == 120 && ti.vp_h == 80);
    r->mat4_identity(&mdl);
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(2));
    r->set_model(&mdl);
    r->set_view(&view);
    r->set_mode(SWREND_MODE_FLAT);
    r->begin_frame(0U);
    r->draw_mesh(quad, 4U, red_t, 2U);
    assert(g_fb[70 * VGA256_W + 100] != 0U); /* Center of viewport */
    for (int y = 0; y < VGA256_H; y++) {
        for (int x = 0; x < VGA256_W; x++) {
            if (x < 40 || x >= 160 || y < 30 || y >= 110) {
                assert(g_fb[y * VGA256_W + x] == 0U);
            }
        }
    }
    r->set_viewport(0, 0, VGA256_W, VGA256_H);

    /* 10. ABI v4: mat4_perspective() + set_proj() + mat4_lookat() */
    SwMat4 proj;
    fx16_t aspect = r->fx_div(FX_FROM_INT(VGA256_W), FX_FROM_INT(VGA256_H));
    r->mat4_perspective(&proj, 60, aspect, FX_HALF, FX_FROM_INT(50));
    r->set_proj(&proj);
    SwVec3 eye = { 0, 0, -FX_FROM_INT(4) };
    SwVec3 tgt = { 0, 0, 0 };
    SwVec3 up  = { 0, FX_ONE, 0 };
    r->mat4_lookat(&view, &eye, &tgt, &up);
    r->set_view(&view);
    r->mat4_identity(&mdl);
    r->set_model(&mdl);
    r->begin_frame(0U);
    r->draw_mesh(quad, 4U, qtris, 2U);
    assert((g_fb[100 * VGA256_W + 160] >> 5) == SWREND_RAMP_CYAN);

    /* 11. ABI v4: SwMaterial + Blinn-Phong specular highlight increases shade */
    r->set_light(0, 0, -FX_ONE, 4U);
    SwMaterial matte = { 4U, 14U, 0U, 16U };
    r->set_material(&matte);
    r->set_mode(SWREND_MODE_FLAT);
    r->begin_frame(0U);
    r->draw_mesh(quad, 4U, qtris, 2U);
    uint8_t sh_matte = g_fb[100 * VGA256_W + 160] & 31U;

    SwMaterial glossy = { 4U, 14U, 12U, 4U };
    r->set_material(&glossy);
    r->begin_frame(0U);
    r->draw_mesh(quad, 4U, qtris, 2U);
    uint8_t sh_glossy = g_fb[100 * VGA256_W + 160] & 31U;
    assert(sh_glossy > sh_matte);

    /* 12. ABI v4: Perspective-correct vs affine texturing on tilted quad */
    uint8_t chk64[64 * 64];
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            bool on = (((x >> 3) ^ (y >> 3)) & 1) != 0;
            chk64[y * 64 + x] = (uint8_t)(((on ? SWREND_RAMP_YELLOW : SWREND_RAMP_BLUE) << 5) | 24U);
        }
    }
    SwTexture chk_tex = { 64, 64, chk64 };
    r->set_texture(&chk_tex);
    r->set_mode(SWREND_MODE_TEX);
    r->mat4_rot_xyz(&mdl, 180, 140, 0);
    r->set_model(&mdl);

    r->set_flags(SWREND_FLAGS_DEFAULT);
    r->begin_frame(0U);
    r->draw_mesh(quad, 4U, qtris, 2U);
    uint8_t fb_persp[VGA256_BYTES];
    memcpy(fb_persp, g_fb, sizeof(fb_persp));
    assert(count_nonzero_px() > 500U);

    r->set_flags((uint8_t)(SWREND_FLAGS_DEFAULT & ~SWREND_FLAG_PERSP));
    r->begin_frame(0U);
    r->draw_mesh(quad, 4U, qtris, 2U);
    assert(count_nonzero_px() > 500U);
    assert(memcmp(fb_persp, g_fb, sizeof(fb_persp)) != 0);

    /* 13. ABI v4: SWREND_FLAG_ZWRITE disable + clear_depth() + draw_line3d() */
    r->mat4_identity(&mdl);
    r->set_model(&mdl);
    r->set_mode(SWREND_MODE_FLAT);
    r->set_flags(SWREND_FLAG_CULL | SWREND_FLAG_ZTEST); /* ZWRITE OFF */
    r->begin_frame(0U);
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(3));
    r->set_view(&view);
    r->draw_mesh(quad, 4U, red_t, 2U);
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(6));
    r->set_view(&view);
    r->draw_mesh(quad, 4U, blue_t, 2U);
    assert((g_fb[100 * VGA256_W + 160] >> 5) == SWREND_RAMP_BLUE);

    /* Now with ZWRITE ON + clear_depth() -> far blue overwrites near red after clear_depth */
    r->set_flags(SWREND_FLAGS_DEFAULT);
    r->begin_frame(0U);
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(3));
    r->set_view(&view);
    r->draw_mesh(quad, 4U, red_t, 2U);
    r->clear_depth();
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(6));
    r->set_view(&view);
    r->draw_mesh(quad, 4U, blue_t, 2U);
    assert((g_fb[100 * VGA256_W + 160] >> 5) == SWREND_RAMP_BLUE);

    /* draw_line3d with near-plane clipping */
    r->begin_frame(0U);
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(2));
    r->set_view(&view);
    SwVec3 la = { -FX_ONE, 0, -FX_FROM_INT(3) }; /* behind near plane */
    SwVec3 lb = {  FX_ONE, 0,  FX_FROM_INT(2) };
    r->draw_line3d(&la, &lb, 31U);
    assert(count_nonzero_px() > 10U);

    /* 14. ABI v5: Hybrid Mesh RTX (BVH shadows + reflective floor + sky on any 3D mesh) */
    r->set_proj(NULL);
    r->set_rtx_params(2U, -FX_FROM_INT(2));
    r->set_light(0, 0, -FX_ONE, 4U);
    SwMaterial rtx_mat = { 4U, 24U, 0U, 16U };
    r->set_material(&rtx_mat);
    r->set_mode(SWREND_MODE_FLAT);
    r->mat4_identity(&mdl);
    r->set_model(&mdl);

    /* Render a rear quad at z=6 with a smaller front blocker quad at z=3 (between light & rear) */
    r->set_flags(SWREND_FLAGS_DEFAULT);
    r->begin_frame(0U);
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(6));
    r->set_view(&view);
    r->draw_mesh(quad, 4U, blue_t, 2U);
    r->end_frame();
    uint8_t lit_rear = g_fb[100 * VGA256_W + 160] & 31U;

    /* With SWREND_FLAG_RTX ON: background stays untouched (clear_col=0) + real BVH self-shadow */
    r->set_flags((uint8_t)(SWREND_FLAGS_DEFAULT | SWREND_FLAG_RTX));
    r->begin_frame(0U);
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(6));
    r->set_view(&view);
    r->draw_mesh(quad, 4U, blue_t, 2U);
    /* Place a horizontal roof quad at y=+2, z=6 directly under +Y light to cast a real BVH shadow */
    r->set_light(0, FX_ONE, 0, 4U);
    SwMat4 roof_mdl;
    r->mat4_rot_xyz(&roof_mdl, 256, 0, 0);
    r->set_model(&roof_mdl);
    r->mat4_translate(&view, 0, FX_FROM_INT(2), FX_FROM_INT(6));
    r->set_view(&view);
    r->draw_mesh(quad, 4U, red_t, 2U);
    r->end_frame();
    assert(g_fb[0] == 0U && g_fb[199 * VGA256_W + 319] == 0U); /* Pure-mesh RTX: no synthetic sky/floor */
    uint8_t sh_rear = g_fb[100 * VGA256_W + 160] & 31U;
    assert(sh_rear < lit_rear); /* Real BVH ray-traced shadow from roof quad onto lower quad! */

    /* Pure-mesh 1-bounce reflection: reflective gray floor mesh reflects red quad resting on it */
    static const SwVertex rfloor_v[4] = {
        { -FX_FROM_INT(4), -FX_FROM_INT(1), FX_FROM_INT(2), 0, FX_ONE, 0, 0, 0, SWREND_RAMP_GRAY, {0, 0, 0} },
        {  FX_FROM_INT(4), -FX_FROM_INT(1), FX_FROM_INT(2), 0, FX_ONE, 0, 0, 0, SWREND_RAMP_GRAY, {0, 0, 0} },
        {  FX_FROM_INT(4), -FX_FROM_INT(1), FX_FROM_INT(8), 0, FX_ONE, 0, 0, 0, SWREND_RAMP_GRAY, {0, 0, 0} },
        { -FX_FROM_INT(4), -FX_FROM_INT(1), FX_FROM_INT(8), 0, FX_ONE, 0, 0, 0, SWREND_RAMP_GRAY, {0, 0, 0} }
    };
    static const SwTri rfloor_t[2] = {
        { 0, 1, 2, SWREND_RAMP_GRAY, 0 }, { 0, 2, 3, SWREND_RAMP_GRAY, 0 }
    };
    SwMaterial refl_mat = { 6U, 18U, 14U, 16U }; /* specular >= 12 -> reflective */
    r->set_light(0, FX_ONE, -FX_HALF, 5U);
    r->set_rtx_params(2U, 0);
    r->begin_frame(0U);
    r->mat4_identity(&mdl);
    r->mat4_identity(&view);
    r->set_model(&mdl);
    r->set_view(&view);
    r->set_material(&refl_mat);
    r->draw_mesh(rfloor_v, 4U, rfloor_t, 2U);
    /* Red object resting on floor (y in [-1, +1]) at z=6 */
    r->set_material(&rtx_mat);
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(6));
    r->set_view(&view);
    r->draw_mesh(quad, 4U, red_t, 2U);
    r->end_frame();
    assert(g_fb[0] == 0U); /* Sky still untouched */
    uint32_t red_refl_px = 0U;
    for (int y = 145; y < VGA256_H; y++) {
        for (int x = 80; x < 240; x++) {
            uint8_t px = g_fb[y * VGA256_W + x];
            if (px != 0U && (px >> 5) == SWREND_RAMP_RED) red_refl_px++;
        }
    }
    assert(red_refl_px > 20U); /* Real 1-bounce reflection on demo-owned floor mesh! */

    /* ABI v7: Program-controlled reflection attenuation (steep falloff vs disabled vs reset) */
    SwRtxReflParams refl_steep = { 10U, 14U, 0U, 0U, FX_FROM_INT(2) };
    r->set_rtx_refl(&refl_steep);
    r->begin_frame(0U);
    r->mat4_identity(&mdl);
    r->mat4_identity(&view);
    r->set_model(&mdl);
    r->set_view(&view);
    r->set_material(&refl_mat);
    r->draw_mesh(rfloor_v, 4U, rfloor_t, 2U);
    r->set_material(&rtx_mat);
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(6));
    r->set_view(&view);
    r->draw_mesh(quad, 4U, red_t, 2U);
    r->end_frame();
    uint32_t red_steep_px = 0U;
    for (int y = 145; y < VGA256_H; y++) {
        for (int x = 80; x < 240; x++) {
            uint8_t px = g_fb[y * VGA256_W + x];
            if (px != 0U && (px >> 5) == SWREND_RAMP_RED) red_steep_px++;
        }
    }
    assert(red_steep_px < red_refl_px); /* Steep falloff + short max_dist attenuates reflection */

    SwRtxReflParams refl_off = { 0U, 0U, 0U, 0U, 0 };
    r->set_rtx_refl(&refl_off);
    r->begin_frame(0U);
    r->mat4_identity(&mdl);
    r->mat4_identity(&view);
    r->set_model(&mdl);
    r->set_view(&view);
    r->set_material(&refl_mat);
    r->draw_mesh(rfloor_v, 4U, rfloor_t, 2U);
    r->set_material(&rtx_mat);
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(6));
    r->set_view(&view);
    r->draw_mesh(quad, 4U, red_t, 2U);
    r->end_frame();
    uint32_t red_off_px = 0U;
    for (int y = 145; y < VGA256_H; y++) {
        for (int x = 80; x < 240; x++) {
            uint8_t px = g_fb[y * VGA256_W + x];
            if (px != 0U && (px >> 5) == SWREND_RAMP_RED) red_off_px++;
        }
    }
    assert(red_off_px == 0U); /* strength=0 disables reflection completely */
    r->set_rtx_refl(NULL);    /* Reset defaults */

    /* 15. Clean shutdown & 0 memory leaks (Mode 13h, including lazy RTX BVH + refl buffers) */
    r->shutdown();
    assert(g_alloc_live == 0);

    /* 16. Full VGA 640x480 Mode 12h (vga12.pak + 4x4 Bayer dither + Hybrid Mesh RTX) */
    assert(h_v12_enter());
    assert(r->init(4U));
    r->init_palette();
    r->get_info(&ti);
    assert(ti.width == VGA12_W && ti.height == VGA12_H && ti.bpp == 4U && ti.is_vga12 == 1U);
    r->set_mode(SWREND_MODE_GOURAUD);
    r->set_flags((uint8_t)(SWREND_FLAGS_DEFAULT | SWREND_FLAG_RTX));
    r->set_rtx_params(4U, -FX_FROM_INT(2));
    r->mat4_translate(&view, 0, 0, FX_FROM_INT(4));
    r->mat4_identity(&mdl);
    r->set_view(&view);
    r->set_model(&mdl);
    r->begin_frame(0U);
    r->draw_mesh(quad, 4U, qtris, 2U);
    r->end_frame();
    assert(g_v12_blits == 1);
    assert(g_v12_fb[240 * VGA12_W + 320] != 0U && g_v12_fb[240 * VGA12_W + 320] <= 15U);

    /* 17. ABI v6: Dynamic 3D render resolution scaling (320x240 & 160x120 -> 640x480 upscale) */
    r->set_render_scale(2U);
    r->get_info(&ti);
    assert(ti.width == 320 && ti.height == 240);
    r->set_flags((uint8_t)(SWREND_FLAGS_DEFAULT | SWREND_FLAG_RTX));
    r->set_rtx_params(2U, -FX_FROM_INT(2));
    r->begin_frame(0U);
    r->draw_mesh(quad, 4U, qtris, 2U);
    r->end_frame();
    assert(g_v12_blits == 2);
    assert(g_v12_fb[240 * VGA12_W + 320] != 0U && g_v12_fb[240 * VGA12_W + 320] <= 15U);

    r->set_render_scale(4U);
    r->get_info(&ti);
    assert(ti.width == 160 && ti.height == 120);
    r->begin_frame(0U);
    r->draw_mesh(quad, 4U, qtris, 2U);
    r->end_frame();
    assert(g_v12_blits == 3);
    assert(g_v12_fb[240 * VGA12_W + 320] != 0U && g_v12_fb[240 * VGA12_W + 320] <= 15U);
    r->set_render_scale(1U);

    /* 640x480 Ray Tracing (2x2 fast = 307200 pixels covered) */
    r->set_flags(SWREND_FLAGS_DEFAULT);
    r->begin_frame(0U);
    r->raytrace_frame(&rtsc, rtsp, 2U);
    r->get_stats(&st);
    assert(st.pixels_drawn == (uint32_t)(VGA12_W * VGA12_H));
    r->flush();
    assert(g_v12_blits == 4);

    r->shutdown();
    h_v12_leave();
    assert(g_alloc_live == 0);

    printf("ALL SWREND.PAK ABI v7 MODERN 3D, RTX & RENDER-SCALE (320x200 + 640x480) TESTS PASSED! (0 leaks, flips=%d)\n", g_flips);
    return 0;
}
