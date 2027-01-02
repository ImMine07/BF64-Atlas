#ifndef BF64_SWREND_ABI_H
#define BF64_SWREND_ABI_H

#include <stdint.h>
#include <stdbool.h>

/* =========================================================================
 * swrend.pak - Modern Fixed-Point 2D/3D Software Renderer & Ray Tracer ABI
 *   - 100% integer 16.16 fixed-point pipeline (no x87 FPU, no __divdi3)
 *   - Industry-standard Model-View-Projection (MVP) + Viewport pipeline:
 *       mat4_perspective(), mat4_lookat(), set_proj(), set_viewport()
 *   - Perspective-correct 16-px subdivided texture mapping (zero affine warp)
 *   - Blinn-Phong specular lighting + SwMaterial + directional light + fog
 *   - Targets VGA Mode 12h (640x480 w/ 4x4 Bayer dither) & Mode 13h (320x200)
 *   - 16-bit Z-buffer (test/write mask), near-plane clipping, backface culling
 * ========================================================================= */

#define SWREND_ABI_VER       7U

typedef int32_t fx16_t;

#define FX_SHIFT             16
#define FX_ONE               ((fx16_t)(1 << FX_SHIFT))
#define FX_HALF              ((fx16_t)(1 << (FX_SHIFT - 1)))
#define FX_FROM_INT(x)       ((fx16_t)((uint32_t)(int32_t)(x) << FX_SHIFT))
#define FX_TO_INT(x)         ((int32_t)((x) >> FX_SHIFT))

/* Shading modes */
#define SWREND_MODE_WIRE     0U
#define SWREND_MODE_FLAT     1U
#define SWREND_MODE_GOURAUD  2U
#define SWREND_MODE_TEX      3U

/* Pipeline state flags (OpenGL/D3D-style bitmask) */
#define SWREND_FLAG_CULL     0x01U /* Backface culling (CCW front) */
#define SWREND_FLAG_ZTEST    0x02U /* Depth test (LEQUAL/LESS) */
#define SWREND_FLAG_FOG      0x04U /* Linear distance fog */
#define SWREND_FLAG_ZWRITE   0x08U /* Depth buffer write enable (default ON) */
#define SWREND_FLAG_PERSP    0x10U /* Perspective-correct texturing (default ON) */
#define SWREND_FLAG_SPECULAR 0x20U /* Blinn-Phong specular highlight (default ON) */
#define SWREND_FLAG_DITHER   0x40U /* 4x4 Bayer ordered dither on VGA12 (default ON) */
#define SWREND_FLAG_RTX      0x80U /* Hybrid RTX: BVH mesh shadows, 1-bounce reflections, floor */

#define SWREND_FLAGS_DEFAULT (SWREND_FLAG_CULL | SWREND_FLAG_ZTEST | SWREND_FLAG_ZWRITE | \
                              SWREND_FLAG_PERSP | SWREND_FLAG_SPECULAR | SWREND_FLAG_DITHER)

/* Standard 8 color ramps x 32 shade levels */
#define SWREND_RAMP_GRAY     0U
#define SWREND_RAMP_RED      1U
#define SWREND_RAMP_GREEN    2U
#define SWREND_RAMP_BLUE     3U
#define SWREND_RAMP_YELLOW   4U
#define SWREND_RAMP_CYAN     5U
#define SWREND_RAMP_MAGENTA  6U
#define SWREND_RAMP_ORANGE   7U

typedef struct {
    fx16_t x;
    fx16_t y;
    fx16_t z;
} SwVec3;

typedef struct {
    fx16_t m[16]; /* Row-major 4x4 matrix */
} SwMat4;

typedef struct {
    fx16_t  x, y, z;     /* Object-space position (16.16) */
    fx16_t  nx, ny, nz;  /* Unit normal (16.16) */
    int16_t u, v;        /* Texture coordinates in 8.8 fixed-point (0..63*256) */
    uint8_t ramp;        /* Palette ramp index 0..7 */
    uint8_t pad[3];
} SwVertex;

typedef struct {
    uint16_t i0, i1, i2;
    uint8_t  ramp;       /* Face ramp index 0..7 */
    uint8_t  flags;
} SwTri;

typedef struct {
    uint16_t       w;       /* Power-of-two width (e.g. 64) */
    uint16_t       h;       /* Power-of-two height (e.g. 64) */
    const uint8_t *pixels;  /* w*h palette indices ((ramp << 5) | luma) */
} SwTexture;

typedef struct {
    uint8_t ambient;     /* Material ambient weight 0..31 (default 6) */
    uint8_t diffuse;     /* Material diffuse weight 0..31 (default 24) */
    uint8_t specular;    /* Blinn-Phong specular strength 0..16 (default 10) */
    uint8_t shininess;   /* Specular power exponent: 1, 2, 4, 8, 16, 32 (default 16) */
} SwMaterial;

typedef struct {
    int32_t  width;      /* Target framebuffer width (640 or 320) */
    int32_t  height;     /* Target framebuffer height (480 or 200) */
    int32_t  vp_x;       /* Active viewport X */
    int32_t  vp_y;       /* Active viewport Y */
    int32_t  vp_w;       /* Active viewport width */
    int32_t  vp_h;       /* Active viewport height */
    uint8_t  bpp;        /* 4 (VGA12) or 8 (VGA13) */
    uint8_t  is_vga12;   /* 1 if targeting 640x480 Mode 12h, 0 if Mode 13h */
    uint8_t  pad[2];
} SwTargetInfo;

typedef struct {
    fx16_t  cx, cy, cz;  /* Sphere center in world space (16.16) */
    fx16_t  radius;      /* Sphere radius (16.16) */
    uint8_t ramp;        /* Base palette ramp 0..7 */
    uint8_t reflect;     /* 0=matte, 1=glossy, 2=mirror */
    uint8_t spec_str;    /* Specular highlight strength 0..16 */
    uint8_t pad;
} SwRtSphere;

typedef struct {
    SwVec3  cam_pos;     /* Camera position */
    SwVec3  light_pos;   /* Point light position (hard shadows + specular) */
    fx16_t  floor_y;     /* Infinite checkerboard floor Y */
    uint8_t ambient;     /* Ambient shade 0..31 */
    uint8_t step;        /* 1 = full res, 2 = fast 2x2 blocks, 4 = 4x4 blocks */
    uint8_t pad[2];
} SwRtScene;

typedef struct {
    uint8_t strength;    /* Base reflection intensity 0..16 (0=off, 11=polished, 16=mirror) */
    uint8_t falloff;     /* Distance attenuation rate 0..16 (0=no fade, 2=soft, 6=steep) */
    uint8_t fresnel;     /* Grazing-angle Fresnel boost 0..8 (0=flat, 2=natural) */
    uint8_t min_weight;  /* Minimum reflection clamp 0..16 (0=fades completely at max_dist) */
    fx16_t  max_dist;    /* Max reflection ray distance in 16.16 world units */
} SwRtxReflParams;

typedef struct {
    uint32_t tris_submitted;
    uint32_t tris_culled;
    uint32_t tris_drawn;
    uint32_t pixels_drawn;
} SwStats;

typedef struct {
    uint32_t abi_version;

    /* Lifecycle & target binding (auto-detects vga12.pak 640x480 or vga256.pak 320x200) */
    bool (*init)(uint16_t owner_tid);
    void (*shutdown)(void);
    void (*init_palette)(void);

    /* Frame control */
    void (*begin_frame)(uint8_t clear_col);
    void (*end_frame)(void);
    void (*get_stats)(SwStats *out);

    /* Render state */
    void (*set_mode)(uint8_t mode);
    void (*set_flags)(uint8_t flags);
    void (*set_light)(fx16_t lx, fx16_t ly, fx16_t lz, uint8_t ambient_0_31);
    void (*set_texture)(const SwTexture *tex);
    void (*set_model)(const SwMat4 *model);
    void (*set_view)(const SwMat4 *view);
    void (*set_fov)(fx16_t focal_px); /* Convenience: updates projection focal length */

    /* Fixed-point math helpers (angles: 0..1023 = 0..360 deg) */
    fx16_t (*fx_sin)(int32_t angle1024);
    fx16_t (*fx_cos)(int32_t angle1024);
    fx16_t (*fx_mul)(fx16_t a, fx16_t b);
    fx16_t (*fx_div)(fx16_t a, fx16_t b);
    void   (*mat4_identity)(SwMat4 *out);
    void   (*mat4_mul)(SwMat4 *out, const SwMat4 *a, const SwMat4 *b);
    void   (*mat4_translate)(SwMat4 *out, fx16_t tx, fx16_t ty, fx16_t tz);
    void   (*mat4_scale)(SwMat4 *out, fx16_t sx, fx16_t sy, fx16_t sz);
    void   (*mat4_rot_xyz)(SwMat4 *out, int32_t rx, int32_t ry, int32_t rz);

    /* 3D mesh, Ray Tracing & 2D sprite drawing */
    void (*draw_mesh)(const SwVertex *verts, uint32_t vcount,
                      const SwTri *tris, uint32_t tcount);
    void (*blit_sprite)(int x, int y, const SwTexture *tex, uint8_t key_col);
    void (*raytrace_frame)(const SwRtScene *scene,
                           const SwRtSphere *spheres, uint32_t scount);
    void (*flush)(void); /* Blit internal 640x480 buffer to vga12 planes without flipping */

    /* Modern Standard Pipeline Extensions (ABI v4/v5/v6/v7) */
    void (*get_info)(SwTargetInfo *out);
    void (*set_viewport)(int32_t x, int32_t y, int32_t w, int32_t h);
    void (*set_proj)(const SwMat4 *proj);
    void (*set_material)(const SwMaterial *mat);
    void (*mat4_perspective)(SwMat4 *out, int32_t fov_deg, fx16_t aspect, fx16_t znear, fx16_t zfar);
    void (*mat4_lookat)(SwMat4 *out, const SwVec3 *eye, const SwVec3 *target, const SwVec3 *up);
    void (*clear_depth)(void);
    void (*draw_line3d)(const SwVec3 *a, const SwVec3 *b, uint8_t col);
    void (*set_rtx_params)(uint8_t step, fx16_t floor_y);
    void (*set_render_scale)(uint8_t scale); /* 1=Full (640x480), 2=Half (320x240), 4=Quarter (160x120) */
    void (*set_rtx_refl)(const SwRtxReflParams *params); /* NULL resets defaults */
} SwRendPakApi;

#endif
