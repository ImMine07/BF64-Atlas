#include "../../pak/pak_abi.h"
#include "swrend_abi.h"

/* =========================================================================
 * BF64 3D Demo - Modern Software Renderer & Universal Mesh RTX Showcase
 *   - Dynamically loads swrend.pak (ABI v5) from disk (LBA 64) or C:\SYSTEM\PAK\
 *   - 6 Interactive 3D Object Scenes (ALL support real-time RTX Ray Tracing!):
 *     [1] Textured Castle   (Stone walls, 4 corner towers, roofs, wood gate)
 *     [2] Textured Items    (3D Broadsword + Ornate Treasure Chest)
 *     [3] High-Poly Item    (2,080-tri Lathed Royal Chalice on kheap)
 *     [4] Smooth Torus      (Fixed outward CCW winding)
 *     [5] UV Sphere         (Smooth analytical normals)
 *     [6] Multi-Object Orbit(Z-Buffer occlusion + multi-object RTX shadows)
 *   - Input: Mouse (L=Mode, R=Scene, Wheel=Zoom) + ESC for Control Menu ([X]=RTX)
 * ========================================================================= */

#define APP_OWNER_TID    4U
#define TORUS_U_SEG      18
#define TORUS_V_SEG      10
#define SPHERE_SEG_U     16
#define SPHERE_SEG_V     10
#define HIPOLY_SEG_U     40
#define HIPOLY_SEG_V     26
#define FLOOR_SEG        8
#define TEX_SZ           64
#define SCENE_COUNT      6U

static const Vga12PakApi   *s_v12;
static const VgaPakApi     *s_vga;
static const KbdPakApi     *s_kbd;
static const MousePakApi   *s_mouse;
static const MemStrPakApi  *s_ms;
static const FsPakApi      *s_fs;
static const TimingPakApi  *s_time;
static const KHeapPakApi   *s_heap;
static const SwRendPakApi  *s_r3d;

static uint8_t   s_sec0[512];
static uint8_t   s_tex_stone[TEX_SZ * TEX_SZ];
static uint8_t   s_tex_roof[TEX_SZ * TEX_SZ];
static uint8_t   s_tex_wood[TEX_SZ * TEX_SZ];
static uint8_t   s_tex_tech[TEX_SZ * TEX_SZ];
static SwTexture s_textures[4]; /* 0=Stone, 1=Roof, 2=Wood/Gold, 3=Tech */

/* Static low/mid-poly meshes */
static SwVertex  s_cube_v[24];
static SwTri     s_cube_t[12];
static SwVertex  s_cone_v[26];
static SwTri     s_cone_t[12];
static uint32_t  s_cone_vc, s_cone_tc;

static SwVertex  s_torus_v[(TORUS_U_SEG + 1) * (TORUS_V_SEG + 1)];
static SwTri     s_torus_t[TORUS_U_SEG * TORUS_V_SEG * 2];
static uint32_t  s_torus_vc, s_torus_tc;

static SwVertex  s_sphere_v[(SPHERE_SEG_U + 1) * (SPHERE_SEG_V + 1)];
static SwTri     s_sphere_t[SPHERE_SEG_U * SPHERE_SEG_V * 2];
static uint32_t  s_sphere_vc, s_sphere_tc;

/* Demo-owned reflective 3D floor mesh (drawn by demo, not synthesized by swrend.pak) */
static SwVertex  s_floor_v[(FLOOR_SEG + 1) * (FLOOR_SEG + 1)];
static SwTri     s_floor_t[FLOOR_SEG * FLOOR_SEG * 2];
static uint32_t  s_floor_vc, s_floor_tc;

/* High-Poly Royal Chalice (allocated on kheap: 1,092 verts / 2,080 tris) */
static SwVertex *s_hipoly_v = NULL;
static SwTri    *s_hipoly_t = NULL;
static uint32_t  s_hipoly_vc = 0, s_hipoly_tc = 0;

/* --- Procedural 64x64 Texture Generators --- */

static void build_textures(void) {
    /* 0: Castle Stone Masonry (Gray + subtle mortar & bevel) */
    for (int y = 0; y < TEX_SZ; y++) {
        int row = y >> 3;
        int shift = (row & 1) ? 8 : 0;
        for (int x = 0; x < TEX_SZ; x++) {
            int gx = (x + shift) & 15;
            int gy = y & 7;
            uint8_t ramp = SWREND_RAMP_GRAY;
            uint8_t luma;
            if (gy == 0 || gx == 0) {
                luma = 7U;
            } else if (gy == 1 || gx == 1) {
                luma = 24U;
            } else {
                uint32_t n = (uint32_t)((x * 13 + y * 29 + row * 7) & 7);
                luma = (uint8_t)(14U + n);
            }
            s_tex_stone[y * TEX_SZ + x] = (uint8_t)((ramp << 5) | luma);
        }
    }

    /* 1: Castle Crimson Roof Shingles */
    for (int y = 0; y < TEX_SZ; y++) {
        int row = y >> 3;
        int shift = (row & 1) ? 4 : 0;
        for (int x = 0; x < TEX_SZ; x++) {
            int gx = (x + shift) & 7;
            int gy = y & 7;
            uint8_t ramp = ((row + ((x + shift) >> 3)) & 1) ? SWREND_RAMP_RED : SWREND_RAMP_ORANGE;
            uint8_t luma = (gy == 7 || gx == 0) ? 9U : (uint8_t)(16U + (7 - gy));
            if (luma > 31U) luma = 31U;
            s_tex_roof[y * TEX_SZ + x] = (uint8_t)((ramp << 5) | luma);
        }
    }

    /* 2: Ornate Wood Planks & Gold Trim (for Gate & Treasure Chest) */
    for (int y = 0; y < TEX_SZ; y++) {
        for (int x = 0; x < TEX_SZ; x++) {
            uint8_t ramp, luma;
            if (x < 4 || x >= TEX_SZ - 4 || y < 4 || y >= TEX_SZ - 4 || (y >= 29 && y <= 34)) {
                ramp = SWREND_RAMP_YELLOW; /* Gold band / lock trim */
                luma = (uint8_t)(20U + ((x + y) & 7));
            } else {
                int plank = y & 7;
                ramp = SWREND_RAMP_ORANGE;
                luma = (plank == 0) ? 8U : (uint8_t)(12U + ((x * 5 + y * 3) & 7));
            }
            s_tex_wood[y * TEX_SZ + x] = (uint8_t)((ramp << 5) | luma);
        }
    }

    /* 3: Atlas Tech Checker (Cyan / Blue / Gold border) */
    for (int y = 0; y < TEX_SZ; y++) {
        for (int x = 0; x < TEX_SZ; x++) {
            uint8_t ramp, luma;
            if (x < 2 || y < 2 || x >= TEX_SZ - 2 || y >= TEX_SZ - 2) {
                ramp = SWREND_RAMP_YELLOW; luma = 26U;
            } else if (((x >> 4) ^ (y >> 4)) & 1) {
                ramp = SWREND_RAMP_CYAN; luma = (uint8_t)(16U + ((x & 15) + (y & 15)) / 3U);
            } else {
                ramp = SWREND_RAMP_BLUE; luma = (uint8_t)(14U + (((x ^ y) & 15) / 2U));
            }
            if (luma > 31U) luma = 31U;
            s_tex_tech[y * TEX_SZ + x] = (uint8_t)((ramp << 5) | luma);
        }
    }

    s_textures[0] = (SwTexture){ TEX_SZ, TEX_SZ, s_tex_stone };
    s_textures[1] = (SwTexture){ TEX_SZ, TEX_SZ, s_tex_roof  };
    s_textures[2] = (SwTexture){ TEX_SZ, TEX_SZ, s_tex_wood  };
    s_textures[3] = (SwTexture){ TEX_SZ, TEX_SZ, s_tex_tech  };
}

/* --- Procedural 3D Mesh Builders (Outward CCW Winding) --- */

static void set_v(SwVertex *v, fx16_t x, fx16_t y, fx16_t z,
                  fx16_t nx, fx16_t ny, fx16_t nz, int16_t u, int16_t tv, uint8_t ramp) {
    v->x = x; v->y = y; v->z = z;
    v->nx = nx; v->ny = ny; v->nz = nz;
    v->u = u; v->v = tv;
    v->ramp = ramp;
}

static void build_cube(void) {
    const fx16_t s = FX_ONE;
    const int16_t u0 = 0, u1 = 63 * 256;
    /* Front (-Z) */
    set_v(&s_cube_v[0],  -s, -s, -s,  0, 0, -FX_ONE, u0, u1, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[1],   s, -s, -s,  0, 0, -FX_ONE, u1, u1, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[2],   s,  s, -s,  0, 0, -FX_ONE, u1, u0, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[3],  -s,  s, -s,  0, 0, -FX_ONE, u0, u0, SWREND_RAMP_GRAY);
    /* Back (+Z) */
    set_v(&s_cube_v[4],   s, -s,  s,  0, 0,  FX_ONE, u0, u1, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[5],  -s, -s,  s,  0, 0,  FX_ONE, u1, u1, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[6],  -s,  s,  s,  0, 0,  FX_ONE, u1, u0, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[7],   s,  s,  s,  0, 0,  FX_ONE, u0, u0, SWREND_RAMP_GRAY);
    /* Right (+X) */
    set_v(&s_cube_v[8],   s, -s, -s,  FX_ONE, 0, 0, u0, u1, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[9],   s, -s,  s,  FX_ONE, 0, 0, u1, u1, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[10],  s,  s,  s,  FX_ONE, 0, 0, u1, u0, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[11],  s,  s, -s,  FX_ONE, 0, 0, u0, u0, SWREND_RAMP_GRAY);
    /* Left (-X) */
    set_v(&s_cube_v[12], -s, -s,  s, -FX_ONE, 0, 0, u0, u1, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[13], -s, -s, -s, -FX_ONE, 0, 0, u1, u1, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[14], -s,  s, -s, -FX_ONE, 0, 0, u1, u0, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[15], -s,  s,  s, -FX_ONE, 0, 0, u0, u0, SWREND_RAMP_GRAY);
    /* Top (+Y) */
    set_v(&s_cube_v[16], -s,  s, -s,  0,  FX_ONE, 0, u0, u1, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[17],  s,  s, -s,  0,  FX_ONE, 0, u1, u1, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[18],  s,  s,  s,  0,  FX_ONE, 0, u1, u0, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[19], -s,  s,  s,  0,  FX_ONE, 0, u0, u0, SWREND_RAMP_GRAY);
    /* Bottom (-Y) */
    set_v(&s_cube_v[20], -s, -s,  s,  0, -FX_ONE, 0, u0, u1, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[21],  s, -s,  s,  0, -FX_ONE, 0, u1, u1, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[22],  s, -s, -s,  0, -FX_ONE, 0, u1, u0, SWREND_RAMP_GRAY);
    set_v(&s_cube_v[23], -s, -s, -s,  0, -FX_ONE, 0, u0, u0, SWREND_RAMP_GRAY);

    static const uint8_t k_ramps[6] = {
        SWREND_RAMP_CYAN, SWREND_RAMP_RED, SWREND_RAMP_GREEN,
        SWREND_RAMP_BLUE, SWREND_RAMP_YELLOW, SWREND_RAMP_MAGENTA
    };
    for (int f = 0; f < 6; f++) {
        uint16_t b = (uint16_t)(f * 4);
        s_cube_t[f * 2 + 0] = (SwTri){ b, (uint16_t)(b + 1U), (uint16_t)(b + 2U), k_ramps[f], 0U };
        s_cube_t[f * 2 + 1] = (SwTri){ b, (uint16_t)(b + 2U), (uint16_t)(b + 3U), k_ramps[f], 0U };
    }
}

/* 12-sided conical tower roof (apex at +1, base at -1, outward CCW) */
static void build_cone(void) {
    const int seg = 12;
    s_cone_vc = 0;
    s_cone_tc = 0;
    set_v(&s_cone_v[s_cone_vc++], 0, FX_ONE, 0, 0, FX_ONE, 0, 32 * 256, 0, SWREND_RAMP_RED);
    for (int i = 0; i <= seg; i++) {
        int32_t a = (i * 1024) / seg;
        fx16_t ca = s_r3d->fx_cos(a), sa = s_r3d->fx_sin(a);
        set_v(&s_cone_v[s_cone_vc++], ca, -FX_ONE, sa, ca, FX_HALF, sa,
              (int16_t)((i * 63 * 256) / seg), 63 * 256, SWREND_RAMP_RED);
    }
    for (int i = 0; i < seg; i++) {
        s_cone_t[s_cone_tc++] = (SwTri){ 0U, (uint16_t)(i + 1), (uint16_t)(i + 2), SWREND_RAMP_RED, 0U };
    }
}

static void build_torus(void) {
    const fx16_t maj_r = FX_FROM_INT(1) + FX_HALF;
    const fx16_t min_r = FX_HALF + (FX_ONE / 10);
    s_torus_vc = 0; s_torus_tc = 0;

    for (int iu = 0; iu <= TORUS_U_SEG; iu++) {
        int32_t au = (iu * 1024) / TORUS_U_SEG;
        fx16_t cu = s_r3d->fx_cos(au), su = s_r3d->fx_sin(au);
        for (int iv = 0; iv <= TORUS_V_SEG; iv++) {
            int32_t av = (iv * 1024) / TORUS_V_SEG;
            fx16_t cv = s_r3d->fx_cos(av), sv = s_r3d->fx_sin(av);
            fx16_t rr = maj_r + s_r3d->fx_mul(min_r, cv);
            fx16_t x  = s_r3d->fx_mul(rr, cu);
            fx16_t y  = s_r3d->fx_mul(min_r, sv);
            fx16_t z  = s_r3d->fx_mul(rr, su);
            fx16_t nx = s_r3d->fx_mul(cv, cu);
            fx16_t ny = sv;
            fx16_t nz = s_r3d->fx_mul(cv, su);
            int16_t u = (int16_t)((iu * 126 * 256) / TORUS_U_SEG);
            int16_t v = (int16_t)((iv * 63 * 256) / TORUS_V_SEG);
            set_v(&s_torus_v[s_torus_vc++], x, y, z, nx, ny, nz, u, v, SWREND_RAMP_ORANGE);
        }
    }

    int stride = TORUS_V_SEG + 1;
    for (int iu = 0; iu < TORUS_U_SEG; iu++) {
        for (int iv = 0; iv < TORUS_V_SEG; iv++) {
            uint16_t a = (uint16_t)(iu * stride + iv);
            uint16_t b = (uint16_t)((iu + 1) * stride + iv);
            uint16_t c = (uint16_t)((iu + 1) * stride + iv + 1);
            uint16_t d = (uint16_t)(iu * stride + iv + 1);
            uint8_t rp = (uint8_t)(((iu + iv) & 1) ? SWREND_RAMP_ORANGE : SWREND_RAMP_YELLOW);
            /* Outward CCW winding: (a, b, c) and (a, c, d) */
            s_torus_t[s_torus_tc++] = (SwTri){ a, b, c, rp, 0U };
            s_torus_t[s_torus_tc++] = (SwTri){ a, c, d, rp, 0U };
        }
    }
}

static void build_sphere(void) {
    const fx16_t rad = FX_FROM_INT(1) + FX_HALF;
    s_sphere_vc = 0; s_sphere_tc = 0;

    for (int iv = 0; iv <= SPHERE_SEG_V; iv++) {
        int32_t lat = -256 + (iv * 512) / SPHERE_SEG_V;
        fx16_t cl = s_r3d->fx_cos(lat), sl = s_r3d->fx_sin(lat);
        for (int iu = 0; iu <= SPHERE_SEG_U; iu++) {
            int32_t lon = (iu * 1024) / SPHERE_SEG_U;
            fx16_t co = s_r3d->fx_cos(lon), so = s_r3d->fx_sin(lon);
            fx16_t nx = s_r3d->fx_mul(cl, co), ny = sl, nz = s_r3d->fx_mul(cl, so);
            int16_t u = (int16_t)((iu * 126 * 256) / SPHERE_SEG_U);
            int16_t v = (int16_t)((iv * 63 * 256) / SPHERE_SEG_V);
            set_v(&s_sphere_v[s_sphere_vc++], s_r3d->fx_mul(nx, rad), s_r3d->fx_mul(ny, rad),
                  s_r3d->fx_mul(nz, rad), nx, ny, nz, u, v, SWREND_RAMP_CYAN);
        }
    }

    int stride = SPHERE_SEG_U + 1;
    for (int iv = 0; iv < SPHERE_SEG_V; iv++) {
        for (int iu = 0; iu < SPHERE_SEG_U; iu++) {
            uint16_t a = (uint16_t)(iv * stride + iu);
            uint16_t b = (uint16_t)(iv * stride + iu + 1);
            uint16_t c = (uint16_t)((iv + 1) * stride + iu + 1);
            uint16_t d = (uint16_t)((iv + 1) * stride + iu);
            uint8_t rp = (uint8_t)(((iu ^ iv) & 1) ? SWREND_RAMP_CYAN : SWREND_RAMP_BLUE);
            s_sphere_t[s_sphere_tc++] = (SwTri){ a, b, c, rp, 0U };
            s_sphere_t[s_sphere_tc++] = (SwTri){ a, c, d, rp, 0U };
        }
    }
}

/* Demo-owned 8x8 checkerboard 3D floor mesh (128 tris, upward +Y normal, reflective under RTX) */
static void build_floor(void) {
    const fx16_t fy   = -FX_FROM_INT(1) - 55000; /* y = -1.84 */
    const fx16_t half = FX_FROM_INT(8);
    const fx16_t step = (half * 2) / FLOOR_SEG;
    s_floor_vc = 0; s_floor_tc = 0;

    for (int iz = 0; iz <= FLOOR_SEG; iz++) {
        fx16_t z = -half + step * iz;
        for (int ix = 0; ix <= FLOOR_SEG; ix++) {
            fx16_t x = -half + step * ix;
            int16_t u = (int16_t)((ix * 63 * 256) / FLOOR_SEG);
            int16_t v = (int16_t)((iz * 63 * 256) / FLOOR_SEG);
            set_v(&s_floor_v[s_floor_vc++], x, fy, z, 0, FX_ONE, 0, u, v, SWREND_RAMP_GRAY);
        }
    }

    int stride = FLOOR_SEG + 1;
    for (int iz = 0; iz < FLOOR_SEG; iz++) {
        for (int ix = 0; ix < FLOOR_SEG; ix++) {
            uint16_t a = (uint16_t)(iz * stride + ix);
            uint16_t b = (uint16_t)(iz * stride + ix + 1);
            uint16_t c = (uint16_t)((iz + 1) * stride + ix + 1);
            uint16_t d = (uint16_t)((iz + 1) * stride + ix);
            uint8_t rp = (uint8_t)(((ix ^ iz) & 1) ? SWREND_RAMP_GRAY : SWREND_RAMP_CYAN);
            s_floor_t[s_floor_tc++] = (SwTri){ a, b, c, rp, 0U };
            s_floor_t[s_floor_tc++] = (SwTri){ a, c, d, rp, 0U };
        }
    }
}

static void draw_floor_mesh(uint8_t mode, const SwMaterial *restore_mat) {
    SwMat4 id;
    s_r3d->mat4_identity(&id);
    s_r3d->set_model(&id);
    SwMaterial fmat = { 6U, 18U, 14U, 16U }; /* specular >= 12 -> 1-bounce RTX mirror */
    s_r3d->set_material(&fmat);
    s_r3d->set_mode((mode == SWREND_MODE_WIRE) ? SWREND_MODE_WIRE : SWREND_MODE_FLAT);
    s_r3d->draw_mesh(s_floor_v, s_floor_vc, s_floor_t, s_floor_tc);
    s_r3d->set_mode(mode);
    s_r3d->set_material(restore_mat);
}

/* High-Poly Royal Golden Chalice (40x26 = 1,092 verts, 2,080 triangles on kheap) */
static bool build_hipoly_chalice(void) {
    /* 27 profile rings (radius, y) in 1/100 units -> scaled to FX_ONE */
    static const int16_t k_prof_r[HIPOLY_SEG_V + 1] = {
        95, 100, 92, 72, 48, 30, 22, 24, 34, 24, 20, 22, 36,
        58, 78, 92, 102, 108, 112, 114, 116, 120, 126, 118, 102, 86, 52
    };
    static const int16_t k_prof_y[HIPOLY_SEG_V + 1] = {
        -160, -152, -142, -132, -120, -104, -84, -64, -46, -28, -8, 10, 24,
         40,  58,  78,  98, 118, 136, 150, 160, 168, 174, 168, 150, 118, 78
    };

    uint32_t max_v = (HIPOLY_SEG_U + 1U) * (HIPOLY_SEG_V + 1U);
    uint32_t max_t = HIPOLY_SEG_U * HIPOLY_SEG_V * 2U;
    s_hipoly_v = (SwVertex *)s_heap->alloc(max_v * (uint32_t)sizeof(SwVertex), APP_OWNER_TID);
    s_hipoly_t = (SwTri *)s_heap->alloc(max_t * (uint32_t)sizeof(SwTri), APP_OWNER_TID);
    if (!s_hipoly_v || !s_hipoly_t) return false;

    s_hipoly_vc = 0; s_hipoly_tc = 0;
    for (int iv = 0; iv <= HIPOLY_SEG_V; iv++) {
        fx16_t rad = (FX_ONE * (int32_t)k_prof_r[iv]) / 100;
        fx16_t py  = (FX_ONE * (int32_t)k_prof_y[iv]) / 100;
        /* Profile tangent -> outward normal (dy, -dr) */
        int p0 = (iv > 0) ? (iv - 1) : iv;
        int p1 = (iv < HIPOLY_SEG_V) ? (iv + 1) : iv;
        fx16_t dr = (FX_ONE * (int32_t)(k_prof_r[p1] - k_prof_r[p0])) / 100;
        fx16_t dy = (FX_ONE * (int32_t)(k_prof_y[p1] - k_prof_y[p0])) / 100;
        for (int iu = 0; iu <= HIPOLY_SEG_U; iu++) {
            int32_t lon = (iu * 1024) / HIPOLY_SEG_U;
            fx16_t co = s_r3d->fx_cos(lon), so = s_r3d->fx_sin(lon);
            fx16_t x  = s_r3d->fx_mul(rad, co);
            fx16_t z  = s_r3d->fx_mul(rad, so);
            fx16_t nx = s_r3d->fx_mul(dy, co);
            fx16_t ny = -dr;
            fx16_t nz = s_r3d->fx_mul(dy, so);
            int16_t u = (int16_t)((iu * 126 * 256) / HIPOLY_SEG_U);
            int16_t v = (int16_t)((iv * 63 * 256) / HIPOLY_SEG_V);
            set_v(&s_hipoly_v[s_hipoly_vc++], x, py, z, nx, ny, nz, u, v, SWREND_RAMP_YELLOW);
        }
    }

    int stride = HIPOLY_SEG_U + 1;
    for (int iv = 0; iv < HIPOLY_SEG_V; iv++) {
        uint8_t rp = (iv >= 23) ? SWREND_RAMP_ORANGE
                   : ((iv == 8 || iv == 16) ? SWREND_RAMP_RED : SWREND_RAMP_YELLOW);
        for (int iu = 0; iu < HIPOLY_SEG_U; iu++) {
            uint16_t a = (uint16_t)(iv * stride + iu);
            uint16_t b = (uint16_t)(iv * stride + iu + 1);
            uint16_t c = (uint16_t)((iv + 1) * stride + iu + 1);
            uint16_t d = (uint16_t)((iv + 1) * stride + iu);
            s_hipoly_t[s_hipoly_tc++] = (SwTri){ a, b, c, rp, 0U };
            s_hipoly_t[s_hipoly_tc++] = (SwTri){ a, c, d, rp, 0U };
        }
    }
    return true;
}

/* --- Multi-Part Scene Helpers (Castle & Textured Sword+Chest) --- */

static void draw_part(const SwMat4 *parent, fx16_t tx, fx16_t ty, fx16_t tz,
                      fx16_t sx, fx16_t sy, fx16_t sz,
                      const SwVertex *v, uint32_t vc, const SwTri *t, uint32_t tc,
                      const SwTexture *tex) {
    SwMat4 tr, sc, loc, mdl;
    s_r3d->mat4_translate(&tr, tx, ty, tz);
    s_r3d->mat4_scale(&sc, sx, sy, sz);
    s_r3d->mat4_mul(&loc, &tr, &sc);
    s_r3d->mat4_mul(&mdl, parent, &loc);
    s_r3d->set_model(&mdl);
    if (tex) s_r3d->set_texture(tex);
    s_r3d->draw_mesh(v, vc, t, tc);
}

static void draw_castle_scene(int32_t rx, int32_t ry) {
    SwMat4 root;
    s_r3d->mat4_rot_xyz(&root, rx, ry, 0);

    /* Ground Courtyard Base */
    draw_part(&root, 0, -FX_FROM_INT(1) - 16000, 0, 145000, 14000, 145000,
              s_cube_v, 24U, s_cube_t, 12U, &s_textures[0]);

    /* Central Keep + Tall Roof */
    draw_part(&root, 0, 0, 0, 52000, 72000, 52000,
              s_cube_v, 24U, s_cube_t, 12U, &s_textures[0]);
    draw_part(&root, 0, 114000, 0, 62000, 44000, 62000,
              s_cone_v, s_cone_vc, s_cone_t, s_cone_tc, &s_textures[1]);

    /* 4 Corner Watchtowers + Conical Roofs */
    static const int8_t k_cx[4] = { -1, 1, -1, 1 };
    static const int8_t k_cz[4] = { -1, -1, 1, 1 };
    for (int i = 0; i < 4; i++) {
        fx16_t tx = (fx16_t)k_cx[i] * 92000;
        fx16_t tz = (fx16_t)k_cz[i] * 92000;
        draw_part(&root, tx, -12000, tz, 24000, 66000, 24000,
                  s_cube_v, 24U, s_cube_t, 12U, &s_textures[0]);
        draw_part(&root, tx, 82000, tz, 30000, 32000, 30000,
                  s_cone_v, s_cone_vc, s_cone_t, s_cone_tc, &s_textures[1]);
    }

    /* 4 Curtain Walls */
    draw_part(&root, 0, -40000, -92000, 72000, 34000, 12000, s_cube_v, 24U, s_cube_t, 12U, &s_textures[0]);
    draw_part(&root, 0, -40000,  92000, 72000, 34000, 12000, s_cube_v, 24U, s_cube_t, 12U, &s_textures[0]);
    draw_part(&root, -92000, -40000, 0, 12000, 34000, 72000, s_cube_v, 24U, s_cube_t, 12U, &s_textures[0]);
    draw_part(&root,  92000, -40000, 0, 12000, 34000, 72000, s_cube_v, 24U, s_cube_t, 12U, &s_textures[0]);

    /* Front Wooden Gatehouse Door */
    draw_part(&root, 0, -46000, -104000, 22000, 28000, 6000,
              s_cube_v, 24U, s_cube_t, 12U, &s_textures[2]);
}

static void draw_items_scene(int32_t rx, int32_t ry) {
    SwMat4 root, srot, scomb;
    s_r3d->mat4_rot_xyz(&root, rx, ry, 0);

    /* Ornate Wooden & Gold Treasure Chest (bottom) */
    draw_part(&root, 0, -68000, 0, 68000, 34000, 46000,
              s_cube_v, 24U, s_cube_t, 12U, &s_textures[2]);
    /* Chest Lid */
    draw_part(&root, 0, -28000, 0, 70000, 12000, 48000,
              s_cube_v, 24U, s_cube_t, 12U, &s_textures[2]);

    /* Floating Medieval Broadsword (angled above chest) */
    s_r3d->mat4_rot_xyz(&srot, 0, ry * 2, 110);
    s_r3d->mat4_mul(&scomb, &root, &srot);
    /* Steel Blade + Tip */
    draw_part(&scomb, 0, 68000, 0, 10000, 68000, 4500,
              s_cube_v, 24U, s_cube_t, 12U, &s_textures[3]);
    draw_part(&scomb, 0, 148000, 0, 10000, 18000, 4500,
              s_cone_v, s_cone_vc, s_cone_t, s_cone_tc, &s_textures[3]);
    /* Golden Crossguard */
    draw_part(&scomb, 0, 0, 0, 38000, 7000, 9000,
              s_cube_v, 24U, s_cube_t, 12U, &s_textures[2]);
    /* Leather Grip + Ruby Pommel */
    draw_part(&scomb, 0, -24000, 0, 6500, 19000, 6500,
              s_cube_v, 24U, s_cube_t, 12U, &s_textures[1]);
    draw_part(&scomb, 0, -48000, 0, 11000, 11000, 11000,
              s_sphere_v, s_sphere_vc, s_sphere_t, s_sphere_tc, &s_textures[1]);
}

/* --- HUD & Pause Menu --- */

#define ANIM_BTN_X0 344
#define ANIM_BTN_Y0 (VGA12_H - 21)
#define ANIM_BTN_X1 428
#define ANIM_BTN_Y1 (VGA12_H - 2)

#define RTX_BTN_X0  434
#define RTX_BTN_Y0  (VGA12_H - 21)
#define RTX_BTN_X1  508
#define RTX_BTN_Y1  (VGA12_H - 2)

#define RES_BTN_X0  514
#define RES_BTN_Y0  (VGA12_H - 21)
#define RES_BTN_X1  (VGA12_W - 4)
#define RES_BTN_Y1  (VGA12_H - 2)

static const char *res_label(uint8_t res_scale) {
    return (res_scale >= 4U) ? "160x120" : ((res_scale >= 2U) ? "320x240" : "640x480");
}

static void draw_hud(uint8_t scene, uint8_t mode, uint8_t tex_idx, uint8_t flags,
                     uint8_t rt_step, uint8_t res_scale, bool auto_spin, const SwStats *st,
                     uint32_t frame, uint32_t fps_x10, uint32_t frame_ms) {
    static const char *const k_scenes[SCENE_COUNT] = {
        "CASTLE", "ITEMS", "HI-POLY", "TORUS", "SPHERE", "ORBIT"
    };
    static const char *const k_modes[4] = { "WIRE", "FLAT", "GOURAUD", "TEXTURE" };
    (void)tex_idx;
    (void)frame;

    /* Top & bottom status bars (640x480 crisp 8x16 text) */
    s_v12->fill_rect(0, 0, VGA12_W, 22, 1U);
    s_v12->hline(0, 22, VGA12_W, 9U);

    char top[64]; int p = 0; top[0] = 0;
    s_ms->sb_append(top, &p, 64, "BF64 3D ");
    s_ms->sb_append(top, &p, 64, k_scenes[scene % SCENE_COUNT]);
    s_ms->sb_append(top, &p, 64, " | ");
    s_ms->sb_append(top, &p, 64, k_modes[mode & 3U]);
    s_ms->sb_append(top, &p, 64, " T:");
    s_ms->sb_u32(top, &p, 64, st->tris_drawn);
    if (flags & SWREND_FLAG_RTX) {
        s_ms->sb_append(top, &p, 64, (rt_step == 1U) ? " [RTX:HD]"
                                   : ((rt_step == 2U) ? " [RTX:2X]" : " [RTX:4X]"));
    }
    if (!auto_spin) {
        s_ms->sb_append(top, &p, 64, " [PAUSED]");
    }
    s_v12->draw_text(8, 4, top, (flags & SWREND_FLAG_RTX) ? 11U : 15U);

    /* Right-aligned live FPS & ms/frame badge (green >= 30, yellow >= 15, red < 15) */
    char fps_str[28]; int fp = 0; fps_str[0] = 0;
    s_ms->sb_append(fps_str, &fp, 28, "FPS:");
    s_ms->sb_u32(fps_str, &fp, 28, fps_x10 / 10U);
    s_ms->sb_char(fps_str, &fp, 28, '.');
    s_ms->sb_u32(fps_str, &fp, 28, fps_x10 % 10U);
    s_ms->sb_append(fps_str, &fp, 28, " (");
    s_ms->sb_u32(fps_str, &fp, 28, frame_ms);
    s_ms->sb_append(fps_str, &fp, 28, "ms)");
    uint8_t fps_col = (fps_x10 >= 300U) ? 10U : ((fps_x10 >= 150U) ? 14U : 12U);
    int fx = VGA12_W - (fp * 8) - 10;
    if (fx < 400) fx = 400;
    s_v12->fill_rect(fx - 6, 0, VGA12_W - (fx - 6), 22, 0U);
    s_v12->draw_text(fx, 4, fps_str, fps_col);

    s_v12->fill_rect(0, VGA12_H - 22, VGA12_W, 22, 0U);
    s_v12->hline(0, VGA12_H - 23, VGA12_W, 8U);

    s_v12->draw_text(8, VGA12_H - 18, "WASD/Arr:Cam Spc/P:Anim X:RTX ESC:Menu", 14U);

    /* Clickable [ANIM:ON/OFF] toggle button on bottom HUD */
    s_v12->box(ANIM_BTN_X0, ANIM_BTN_Y0, ANIM_BTN_X1, ANIM_BTN_Y1, auto_spin ? 3U : 4U, true);
    s_v12->box(ANIM_BTN_X0, ANIM_BTN_Y0, ANIM_BTN_X1, ANIM_BTN_Y1, auto_spin ? 11U : 12U, false);
    s_v12->draw_text(ANIM_BTN_X0 + (auto_spin ? 14 : 10), VGA12_H - 18,
                     auto_spin ? "ANIM:ON" : "ANIM:OFF", 15U);

    /* Clickable [RTX:ON/OFF] button on bottom HUD */
    bool rtx_on = ((flags & SWREND_FLAG_RTX) != 0U);
    s_v12->box(RTX_BTN_X0, RTX_BTN_Y0, RTX_BTN_X1, RTX_BTN_Y1, rtx_on ? 2U : 8U, true);
    s_v12->box(RTX_BTN_X0, RTX_BTN_Y0, RTX_BTN_X1, RTX_BTN_Y1, rtx_on ? 10U : 7U, false);
    s_v12->draw_text(RTX_BTN_X0 + (rtx_on ? 13 : 9), VGA12_H - 18, rtx_on ? "RTX:ON" : "RTX:OFF", rtx_on ? 15U : 7U);

    /* Clickable 3D Output Resolution button on bottom-right HUD */
    uint8_t btn_bg  = (res_scale > 1U) ? 3U : 1U;
    uint8_t btn_bdr = (res_scale > 1U) ? 14U : 11U;
    uint8_t btn_fg  = (res_scale > 1U) ? 14U : 15U;
    s_v12->box(RES_BTN_X0, RES_BTN_Y0, RES_BTN_X1, RES_BTN_Y1, btn_bg, true);
    s_v12->box(RES_BTN_X0, RES_BTN_Y0, RES_BTN_X1, RES_BTN_Y1, btn_bdr, false);
    char rbtn[20]; int rp = 0; rbtn[0] = 0;
    s_ms->sb_append(rbtn, &rp, 20, "RES:");
    s_ms->sb_append(rbtn, &rp, 20, res_label(res_scale));
    s_v12->draw_text(RES_BTN_X0 + 16, VGA12_H - 18, rbtn, btn_fg);
}

static const SwRtxReflParams k_refl_presets[4] = {
    { 11U, 3U, 2U,  0U, FX_FROM_INT(16) }, /* 0: Natural falloff */
    { 12U, 7U, 2U,  0U, FX_FROM_INT(8)  }, /* 1: Steep close-range fade */
    { 15U, 0U, 1U, 10U, FX_FROM_INT(28) }, /* 2: Full mirror (no decay) */
    {  0U, 0U, 0U,  0U, 0               }  /* 3: Reflections off (shadows only) */
};

static const char *refl_label(uint8_t preset) {
    static const char *const k_lbl[4] = { "Natural", "Steep", "Mirror", "Off" };
    return k_lbl[preset & 3U];
}

static bool run_pause_menu(uint8_t *scene, uint8_t *mode, uint8_t *tex_idx,
                           uint8_t *flags, uint8_t *rt_step, uint8_t *res_scale,
                           uint8_t *refl_preset, fx16_t *cam_z) {
    for (;;) {
        /* Centered 460x372 dialog box in 640x480 Mode 12h */
        s_v12->box(90, 54, 550, 426, 1U, true);
        s_v12->box(90, 54, 550, 426, 15U, false);
        s_v12->box(94, 58, 546, 422, 9U, false);
        s_v12->draw_text(152, 68, "BF64 SWREND.PAK v7 RTX MENU (640x480)", 14U);
        s_v12->hline(106, 90, 428, 9U);

        s_v12->draw_text(112, 100, "[1] Textured Castle   [2] Sword + Chest", 15U);
        s_v12->draw_text(112, 120, "[3] Hi-Poly Chalice   [4] Smooth Torus", 15U);
        s_v12->draw_text(112, 140, "[5] UV Sphere         [6] Multi-Orbit", 15U);

        s_v12->draw_text(112, 166, "[X] RTX Ray Tracing : Toggle ON / OFF", 11U);
        s_v12->draw_text(112, 186, "[R] RTX Quality     : 4X / 2X / HD", 11U);
        s_v12->draw_text(112, 206, "[G] Refl Falloff    : Natural / Steep / Mirror / Off", 11U);
        s_v12->draw_text(112, 226, "[V] 3D Render Res   : 640x480 / 320x240 / 160x120", 14U);
        s_v12->draw_text(112, 246, "[M] Shading : Wire/Flat/Gouraud/Tex  [T] Texture", 15U);
        s_v12->draw_text(112, 266, "[P] PerspTex  [B] BlinnSpec  [D] BayerDither", 14U);
        s_v12->draw_text(112, 286, "[F] Fog  [C] Cull  [Z] Z-Buffer  [+/-] Zoom", 15U);
        s_v12->draw_text(112, 306, "Live: WASD/Arr Cam, Spc/P Anim, G Refl, X RTX", 11U);

        s_v12->draw_text(112, 328, "[SPACE / ENTER] Resume 3D Demo", 10U);
        s_v12->draw_text(112, 346, "[ESC / Q]       Exit to Shell", 12U);

        char st1[64]; int p = 0; st1[0] = 0;
        s_ms->sb_append(st1, &p, 64, "Res=");
        s_ms->sb_append(st1, &p, 64, res_label(*res_scale));
        s_ms->sb_append(st1, &p, 64, " RTX=");
        s_ms->sb_append(st1, &p, 64, (*flags & SWREND_FLAG_RTX) ? "ON(" : "OFF(");
        s_ms->sb_append(st1, &p, 64, (*rt_step == 1U) ? "HD)" : ((*rt_step == 2U) ? "2X)" : "4X)"));
        s_ms->sb_append(st1, &p, 64, " Refl=");
        s_ms->sb_append(st1, &p, 64, refl_label(*refl_preset));
        s_v12->draw_text(112, 366, st1, (*flags & SWREND_FLAG_RTX) ? 10U : 11U);

        char st2[64]; p = 0; st2[0] = 0;
        s_ms->sb_append(st2, &p, 64, "Persp=");
        s_ms->sb_append(st2, &p, 64, (*flags & SWREND_FLAG_PERSP) ? "ON" : "OFF");
        s_ms->sb_append(st2, &p, 64, " Spec=");
        s_ms->sb_append(st2, &p, 64, (*flags & SWREND_FLAG_SPECULAR) ? "ON" : "OFF");
        s_ms->sb_append(st2, &p, 64, " Dither=");
        s_ms->sb_append(st2, &p, 64, (*flags & SWREND_FLAG_DITHER) ? "ON" : "OFF");
        s_ms->sb_append(st2, &p, 64, " Z=");
        s_ms->sb_append(st2, &p, 64, (*flags & SWREND_FLAG_ZTEST) ? "ON" : "OFF");
        s_v12->draw_text(112, 388, st2, 11U);
        s_v12->flip();

        uint16_t k = s_kbd->getkey();
        char c = (k < 128U) ? s_ms->toupper((char)k) : 0;
        if (k == KEY_ESC || c == 'Q') return true;
        if (k == KEY_ENTER || c == ' ') return false;
        if (c >= '1' && c <= '6') {
            *scene = (uint8_t)(c - '1');
            if (*scene <= 1U) *mode = SWREND_MODE_TEX;
            else if (*scene == 2U) *mode = SWREND_MODE_GOURAUD;
            return false;
        }
        if (c == 'X') { *flags ^= SWREND_FLAG_RTX; }
        if (c == 'R') { *rt_step = (*rt_step == 4U) ? 2U : ((*rt_step == 2U) ? 1U : 4U); }
        if (c == 'G') { *refl_preset = (uint8_t)((*refl_preset + 1U) & 3U); }
        if (c == 'V') { *res_scale = (*res_scale == 1U) ? 2U : ((*res_scale == 2U) ? 4U : 1U); }
        if (c == 'M') { *mode = (uint8_t)((*mode + 1U) & 3U); return false; }
        if (c == 'T') { *tex_idx = (uint8_t)((*tex_idx + 1U) & 3U); return false; }
        if (c == 'F') { *flags ^= SWREND_FLAG_FOG; }
        if (c == 'C') { *flags ^= SWREND_FLAG_CULL; }
        if (c == 'Z') { *flags ^= (uint8_t)(SWREND_FLAG_ZTEST | SWREND_FLAG_ZWRITE); }
        if (c == 'P') { *flags ^= SWREND_FLAG_PERSP; }
        if (c == 'B') { *flags ^= SWREND_FLAG_SPECULAR; }
        if (c == 'D') { *flags ^= SWREND_FLAG_DITHER; }
        if (c == '+' || c == '=') { if (*cam_z > FX_FROM_INT(2)) *cam_z -= FX_HALF; }
        if (c == '-') { if (*cam_z < FX_FROM_INT(12)) *cam_z += FX_HALF; }
    }
}

static void pause_on_err(const char *msg) {
    if (s_vga && s_vga->shell_puts) {
        s_vga->shell_puts(msg);
        s_vga->shell_puts("Press any key to return...\n");
    }
    if (s_kbd && s_kbd->getkey) (void)s_kbd->getkey();
}

/* --- External App Entry Point --- */

__attribute__((section(".entry")))
int app_main(const BF64PakRegistry *reg, uint8_t dev_id) {
    if (!reg || reg->magic != BF64_PAK_REG_MAGIC) return -1;

    s_v12   = (const Vga12PakApi *)reg->get("vga12.pak");
    s_vga   = (const VgaPakApi *)reg->get("vga.pak");
    s_kbd   = (const KbdPakApi *)reg->get("kbd.pak");
    s_mouse = (const MousePakApi *)reg->get("mouse.pak");
    s_ms    = (const MemStrPakApi *)reg->get("memstr.pak");
    s_fs    = (const FsPakApi *)reg->get("fs.pak");
    s_time  = (const TimingPakApi *)reg->get("timing.pak");
    s_heap  = (const KHeapPakApi *)reg->get("kheap.pak");
    if (!s_v12 || !s_vga || !s_kbd || !s_ms || !s_fs || !s_heap) {
        pause_on_err("error: required kernel pak missing (need vga12/kheap/fs)\n");
        return -2;
    }

    /* Dynamically load swrend.pak (ABI v6) from app disk (LBA 64) or C:\SYSTEM\PAK\ */
    s_r3d = (const SwRendPakApi *)reg->get("swrend.pak");
    if (s_r3d && s_r3d->abi_version != SWREND_ABI_VER) {
        if (reg->unload) (void)reg->unload("swrend.pak");
        s_r3d = NULL;
    }
    if (!s_r3d && s_fs->read_raw_sector(dev_id, 0, s_sec0)) {
        const Bf64AppHeader *hdr = (const Bf64AppHeader *)(const void *)s_sec0;
        if (s_ms->memcmp(hdr->sig, BF64_APP_SIG, 8) == 0 && hdr->extra_pak_lba > 0U) {
            s_r3d = (const SwRendPakApi *)reg->load_disk(dev_id, hdr->extra_pak_lba, hdr->extra_pak_secs);
        }
    }
    if (!s_r3d && reg->load_sys_pak) {
        s_r3d = (const SwRendPakApi *)reg->load_sys_pak("swrend.pak");
    }
    if (!s_r3d || s_r3d->abi_version != SWREND_ABI_VER) {
        pause_on_err("error: failed to load swrend.pak (ABI v7 required)\n");
        return -3;
    }
    if (reg->acquire) (void)reg->acquire("swrend.pak");

    if (!s_v12->enter()) {
        if (reg->release) (void)reg->release("swrend.pak");
        pause_on_err("error: vga12 640x480 Mode 12h init failed\n");
        return -4;
    }
    if (!s_r3d->init(APP_OWNER_TID)) {
        s_v12->leave();
        if (reg->release) (void)reg->release("swrend.pak");
        pause_on_err("error: swrend.pak init failed (out of memory?)\n");
        return -5;
    }
    s_r3d->init_palette();

    /* Configure modern Viewport (between top/bottom HUD bars) & Perspective Projection */
    const int32_t vp_h = VGA12_H - 46;
    s_r3d->set_viewport(0, 23, VGA12_W, vp_h);
    SwMat4 proj;
    fx16_t aspect = s_r3d->fx_div(FX_FROM_INT(VGA12_W), FX_FROM_INT(vp_h));
    s_r3d->mat4_perspective(&proj, 54, aspect, FX_HALF, FX_FROM_INT(80));
    s_r3d->set_proj(&proj);

    build_textures();
    build_cube();
    build_cone();
    build_torus();
    build_sphere();
    build_floor();
    (void)build_hipoly_chalice();

    bool has_mouse = (s_mouse && s_mouse->is_present());
    int32_t ms_x = VGA12_W / 2, ms_y = VGA12_H / 2;
    if (has_mouse) {
        s_mouse->set_bounds(VGA12_W, VGA12_H);
    }

    uint8_t  scene     = 0U; /* Start with Textured Medieval Castle */
    uint8_t  mode      = SWREND_MODE_TEX;
    uint8_t  tex_idx   = 0U;
    uint8_t  flags     = SWREND_FLAGS_DEFAULT;
    uint8_t  rt_step     = 2U; /* 2x2 crisp real-time RTX by default; [R] cycles 4X/2X/HD */
    uint8_t  res_scale   = 1U; /* 1=640x480, 2=320x240, 4=160x120 */
    uint8_t  refl_preset = 0U; /* 0=Natural, 1=Steep, 2=Mirror, 3=Off */
    fx16_t   cam_x       = 0;
    fx16_t   cam_y       = FX_HALF;         /* Slightly elevated to show floor + reflections */
    fx16_t   cam_z       = -FX_FROM_INT(6);
    int32_t  cam_yaw     = 0;               /* 0..1023 (0 = looking along +Z) */
    int32_t  cam_pitch   = -24;             /* -220..+220 (slight downward tilt) */
    bool     auto_spin   = true;
    int32_t  rx = 0, ry = 0, rz = 0;
    uint32_t frame = 0U;

    uint32_t tick_hz   = (s_time && s_time->tick_hz) ? s_time->tick_hz() : 250U;
    if (tick_hz == 0U) tick_hz = 250U;
    uint32_t fps_t0    = (s_time && s_time->get_ticks) ? s_time->get_ticks() : 0U;
    uint32_t fps_cnt   = 0U;
    uint32_t fps_x10   = 0U;
    uint32_t frame_ms  = 0U;

    s_kbd->flush();
    for (;;) {
        /* Compute camera forward & right basis vectors from yaw/pitch */
        fx16_t cy_c  = s_r3d->fx_cos(cam_yaw);
        fx16_t sy_s  = s_r3d->fx_sin(cam_yaw);
        fx16_t cp_c  = s_r3d->fx_cos(cam_pitch);
        fx16_t sp_s  = s_r3d->fx_sin(cam_pitch);
        fx16_t fwd_x = s_r3d->fx_mul(sy_s, cp_c);
        fx16_t fwd_y = sp_s;
        fx16_t fwd_z = s_r3d->fx_mul(cy_c, cp_c);
        fx16_t rgt_x = cy_c;
        fx16_t rgt_z = -sy_s;

        /* Non-blocking keyboard camera & shortcut polling */
        const fx16_t move_spd = 26000; /* ~0.40 units per keypress */
        bool open_menu = false;
        if (s_kbd->try_getkey) {
            uint16_t k = 0U;
            while (s_kbd->try_getkey(&k)) {
                if (k == KEY_ESC) {
                    open_menu = true;
                    break;
                } else if (k == 'w' || k == 'W') {
                    cam_x += s_r3d->fx_mul(fwd_x, move_spd);
                    cam_y += s_r3d->fx_mul(fwd_y, move_spd);
                    cam_z += s_r3d->fx_mul(fwd_z, move_spd);
                } else if (k == 's' || k == 'S') {
                    cam_x -= s_r3d->fx_mul(fwd_x, move_spd);
                    cam_y -= s_r3d->fx_mul(fwd_y, move_spd);
                    cam_z -= s_r3d->fx_mul(fwd_z, move_spd);
                } else if (k == 'd' || k == 'D') {
                    cam_x += s_r3d->fx_mul(rgt_x, move_spd);
                    cam_z += s_r3d->fx_mul(rgt_z, move_spd);
                } else if (k == 'a' || k == 'A') {
                    cam_x -= s_r3d->fx_mul(rgt_x, move_spd);
                    cam_z -= s_r3d->fx_mul(rgt_z, move_spd);
                } else if (k == 'e' || k == 'E' || k == KEY_PGUP) {
                    cam_y += 22000;
                } else if (k == 'q' || k == 'Q' || k == KEY_PGDN) {
                    cam_y -= 22000;
                } else if (k == KEY_LEFT || k == 'j' || k == 'J') {
                    cam_yaw = (cam_yaw - 24) & 1023;
                } else if (k == KEY_RIGHT || k == 'l' || k == 'L') {
                    cam_yaw = (cam_yaw + 24) & 1023;
                } else if (k == KEY_UP || k == 'i' || k == 'I') {
                    cam_pitch += 18;
                    if (cam_pitch > 220) cam_pitch = 220;
                } else if (k == KEY_DOWN || k == 'k' || k == 'K') {
                    cam_pitch -= 18;
                    if (cam_pitch < -220) cam_pitch = -220;
                } else if (k == 'c' || k == 'C' || k == KEY_HOME) {
                    cam_x = 0; cam_y = FX_HALF; cam_z = -FX_FROM_INT(6);
                    cam_yaw = 0; cam_pitch = -24;
                } else if (k == ' ' || k == 'p' || k == 'P') {
                    auto_spin = !auto_spin;
                } else if (k == 'g' || k == 'G') {
                    refl_preset = (uint8_t)((refl_preset + 1U) & 3U);
                } else if (k == 'x' || k == 'X') {
                    flags ^= SWREND_FLAG_RTX;
                    fps_t0  = (s_time && s_time->get_ticks) ? s_time->get_ticks() : 0U;
                    fps_cnt = 0U;
                } else if (k == 'v' || k == 'V') {
                    res_scale = (res_scale == 1U) ? 2U : ((res_scale == 2U) ? 4U : 1U);
                    fps_t0  = (s_time && s_time->get_ticks) ? s_time->get_ticks() : 0U;
                    fps_cnt = 0U;
                } else if (k >= '1' && k <= '6') {
                    scene = (uint8_t)(k - '1');
                    if (scene <= 1U) mode = SWREND_MODE_TEX;
                    else if (scene == 2U) mode = SWREND_MODE_GOURAUD;
                    fps_t0  = (s_time && s_time->get_ticks) ? s_time->get_ticks() : 0U;
                    fps_cnt = 0U;
                }
            }
        } else if (s_kbd->check_esc()) {
            open_menu = true;
        }

        if (open_menu) {
            s_kbd->flush();
            fx16_t cam_dist = -cam_z;
            if (cam_dist < FX_FROM_INT(2)) cam_dist = FX_FROM_INT(2);
            fx16_t orig_dist = cam_dist;
            if (run_pause_menu(&scene, &mode, &tex_idx, &flags, &rt_step, &res_scale, &refl_preset, &cam_dist)) break;
            if (cam_dist != orig_dist) cam_z = -cam_dist;
            s_kbd->flush();
            fps_t0  = (s_time && s_time->get_ticks) ? s_time->get_ticks() : 0U;
            fps_cnt = 0U;
        }

        if (has_mouse) {
            MouseState ms;
            s_mouse->poll(&ms);
            ms_x = ms.x;
            ms_y = ms.y;
            if (ms.pressed & MOUSE_BTN_LEFT) {
                if (ms.x >= ANIM_BTN_X0 && ms.x <= ANIM_BTN_X1 &&
                    ms.y >= ANIM_BTN_Y0 && ms.y <= ANIM_BTN_Y1) {
                    auto_spin = !auto_spin;
                } else if (ms.x >= RTX_BTN_X0 && ms.x <= RTX_BTN_X1 &&
                    ms.y >= RTX_BTN_Y0 && ms.y <= RTX_BTN_Y1) {
                    flags ^= SWREND_FLAG_RTX;
                    fps_t0  = (s_time && s_time->get_ticks) ? s_time->get_ticks() : 0U;
                    fps_cnt = 0U;
                } else if (ms.x >= RES_BTN_X0 && ms.x <= RES_BTN_X1 &&
                           ms.y >= RES_BTN_Y0 && ms.y <= RES_BTN_Y1) {
                    res_scale = (res_scale == 1U) ? 2U : ((res_scale == 2U) ? 4U : 1U);
                    fps_t0  = (s_time && s_time->get_ticks) ? s_time->get_ticks() : 0U;
                    fps_cnt = 0U;
                } else {
                    mode = (uint8_t)((mode + 1U) & 3U);
                }
            }
            if (ms.pressed & MOUSE_BTN_RIGHT) {
                scene = (uint8_t)((scene + 1U) % SCENE_COUNT);
                if (scene <= 1U) mode = SWREND_MODE_TEX;
                else if (scene == 2U) mode = SWREND_MODE_GOURAUD;
                fps_t0  = (s_time && s_time->get_ticks) ? s_time->get_ticks() : 0U;
                fps_cnt = 0U;
            }
            if (ms.dz > 0) {
                cam_x += s_r3d->fx_mul(fwd_x, FX_HALF);
                cam_y += s_r3d->fx_mul(fwd_y, FX_HALF);
                cam_z += s_r3d->fx_mul(fwd_z, FX_HALF);
            }
            if (ms.dz < 0) {
                cam_x -= s_r3d->fx_mul(fwd_x, FX_HALF);
                cam_y -= s_r3d->fx_mul(fwd_y, FX_HALF);
                cam_z -= s_r3d->fx_mul(fwd_z, FX_HALF);
            }
            if (ms.buttons & MOUSE_BTN_MID) {
                cam_yaw = (cam_yaw + ms.dx * 2) & 1023;
                cam_pitch -= ms.dy * 2;
                if (cam_pitch > 220)  cam_pitch = 220;
                if (cam_pitch < -220) cam_pitch = -220;
            }
        }

        /* Keep camera cleanly above the 3D floor plane and within arena bounds */
        if (cam_y < -FX_FROM_INT(1) - 32000) cam_y = -FX_FROM_INT(1) - 32000;
        if (cam_y > FX_FROM_INT(10))         cam_y = FX_FROM_INT(10);
        if (cam_x < -FX_FROM_INT(14))        cam_x = -FX_FROM_INT(14);
        if (cam_x > FX_FROM_INT(14))         cam_x = FX_FROM_INT(14);
        if (cam_z < -FX_FROM_INT(14))        cam_z = -FX_FROM_INT(14);
        if (cam_z > FX_FROM_INT(14))         cam_z = FX_FROM_INT(14);

        uint32_t ft0 = (s_time && s_time->get_ticks) ? s_time->get_ticks() : 0U;

        s_r3d->set_render_scale(res_scale);
        s_r3d->set_mode(mode);
        s_r3d->set_flags(flags);
        s_r3d->set_rtx_params(rt_step, 0);
        s_r3d->set_rtx_refl(&k_refl_presets[refl_preset & 3U]);
        s_r3d->set_texture(&s_textures[tex_idx & 3U]);
        s_r3d->set_light(26000, 38000, -46000, 5U);

        /* Scene-appropriate Blinn-Phong material preset */
        SwMaterial mat = { 5U, 22U, 10U, 16U };
        if (scene == 0U) {
            mat.diffuse = 22U; mat.specular = 4U;  mat.shininess = 8U;  /* Matte stone */
        } else if (scene == 2U) {
            mat.diffuse = 20U; mat.specular = 11U; mat.shininess = 16U; /* Glossy gold */
        }
        s_r3d->set_material(&mat);

        /* Recompute forward vector after any yaw/pitch update this frame */
        cy_c  = s_r3d->fx_cos(cam_yaw);
        sy_s  = s_r3d->fx_sin(cam_yaw);
        cp_c  = s_r3d->fx_cos(cam_pitch);
        sp_s  = s_r3d->fx_sin(cam_pitch);
        fwd_x = s_r3d->fx_mul(sy_s, cp_c);
        fwd_y = sp_s;
        fwd_z = s_r3d->fx_mul(cy_c, cp_c);

        SwVec3 eye    = { cam_x, cam_y, cam_z };
        SwVec3 target = { cam_x + fwd_x, cam_y + fwd_y, cam_z + fwd_z };
        SwVec3 up     = { 0, FX_ONE, 0 };
        SwMat4 view;
        s_r3d->mat4_lookat(&view, &eye, &target, &up);
        s_r3d->set_view(&view);

        s_r3d->begin_frame(0U);

        /* Draw demo-owned reflective 3D floor mesh (shadows & reflections hit real geometry) */
        draw_floor_mesh(mode, &mat);

        if (scene == 0U) {
            draw_castle_scene(rx, ry);
        } else if (scene == 1U) {
            draw_items_scene(rx, ry);
        } else if (scene == 2U && s_hipoly_v && s_hipoly_t) {
            SwMat4 mdl;
            s_r3d->mat4_rot_xyz(&mdl, rx, ry, rz);
            s_r3d->set_model(&mdl);
            s_r3d->draw_mesh(s_hipoly_v, s_hipoly_vc, s_hipoly_t, s_hipoly_tc);
        } else if (scene == 3U) {
            SwMat4 mdl;
            s_r3d->mat4_rot_xyz(&mdl, rx, ry, rz);
            s_r3d->set_model(&mdl);
            s_r3d->draw_mesh(s_torus_v, s_torus_vc, s_torus_t, s_torus_tc);
        } else if (scene == 4U) {
            SwMat4 mdl;
            s_r3d->mat4_rot_xyz(&mdl, rx, ry, rz);
            s_r3d->set_model(&mdl);
            s_r3d->draw_mesh(s_sphere_v, s_sphere_vc, s_sphere_t, s_sphere_tc);
        } else {
            SwMat4 m1, sc, rot, tr, mdl;
            s_r3d->mat4_rot_xyz(&rot, rx, ry, 0);
            s_r3d->mat4_scale(&sc, 45000, 45000, 45000);
            s_r3d->mat4_mul(&m1, &rot, &sc);
            s_r3d->set_model(&m1);
            s_r3d->draw_mesh(s_torus_v, s_torus_vc, s_torus_t, s_torus_tc);

            fx16_t ox = s_r3d->fx_mul(s_r3d->fx_cos(ry * 2), FX_FROM_INT(2));
            fx16_t oz = s_r3d->fx_mul(s_r3d->fx_sin(ry * 2), FX_FROM_INT(2));
            s_r3d->mat4_translate(&tr, ox, FX_HALF, oz);
            s_r3d->mat4_rot_xyz(&rot, ry * 2, rx * 2, rz);
            s_r3d->mat4_scale(&sc, 36000, 36000, 36000);
            s_r3d->mat4_mul(&m1, &rot, &sc);
            s_r3d->mat4_mul(&mdl, &tr, &m1);
            s_r3d->set_model(&mdl);
            s_r3d->draw_mesh(s_cube_v, 24U, s_cube_t, 12U);

            s_r3d->mat4_translate(&tr, -ox, -FX_HALF, -oz);
            s_r3d->mat4_scale(&sc, 28000, 28000, 28000);
            s_r3d->mat4_mul(&mdl, &tr, &sc);
            s_r3d->set_model(&mdl);
            s_r3d->draw_mesh(s_sphere_v, s_sphere_vc, s_sphere_t, s_sphere_tc);
        }

        SwStats st;
        s_r3d->get_stats(&st);
        s_r3d->flush();
        draw_hud(scene, mode, tex_idx, flags, rt_step, res_scale, auto_spin, &st, frame, fps_x10, frame_ms);
        if (has_mouse && s_mouse->draw_cursor_gfx) {
            s_mouse->draw_cursor_gfx(ms_x, ms_y);
        }
        s_v12->flip();

        if (s_time && s_time->get_ticks) {
            uint32_t now = s_time->get_ticks();
            fps_cnt++;
            uint32_t wdt = now - fps_t0;
            if (wdt >= tick_hz / 2U) {
                fps_x10  = (fps_cnt * tick_hz * 10U) / wdt;
                frame_ms = (wdt * 1000U) / (fps_cnt * tick_hz);
                fps_t0   = now;
                fps_cnt  = 0U;
            } else if (fps_x10 == 0U && now > ft0) {
                uint32_t fdt = now - ft0;
                frame_ms = (fdt * 1000U) / tick_hz;
                fps_x10  = (tick_hz * 10U) / fdt;
            }
        }

        if (auto_spin) {
            ry = (ry + 6) & 1023;
            if (scene >= 2U && scene <= 5U) {
                rx = (rx + 4) & 1023;
                rz = (rz + 2) & 1023;
            }
        }
        frame++;
    }

    if (s_hipoly_v) s_heap->free(s_hipoly_v);
    if (s_hipoly_t) s_heap->free(s_hipoly_t);
    s_r3d->shutdown();
    s_v12->leave();
    if (reg->release) (void)reg->release("swrend.pak");
    s_kbd->flush();
    return 0;
}
