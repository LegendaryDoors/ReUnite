// C interface of pcsx2gs.dll (libpcsx2gs.so on Linux): PCSX2's GS (hardware renderer) as the port's GS back end
// (docs/GS_PCSX2.md, phase 2; docs/LINUX.md). urban.exe loads the library at run time (LoadLibrary / dlopen +
// pcsx2gs_get_api), so it starts without it and its own ImGui never meets the copy inside the library. Every call except
// pcsx2gs_get_api must come from one thread (the GS thread).
// Modified by ReUnite (2026-11-05): Pcsx2GsRect, Pcsx2GsDrawRectFn and the generated replacements' exports; the
// composition's base for the drawing and the variant in use.
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PCSX2GS_API_VERSION 4u

typedef struct Pcsx2GsOpenParams
{
    void *hwnd;             // window to render into (a child of the game window): HWND on Windows, X11 Window (XID) on Linux
    uint32_t width;         // its client size
    uint32_t height;
    float scale;            // internal resolution multiplier (1 = native)
    const char *resources;  // folder holding PCSX2's "shaders/" (UTF-8)
    const char *cache;      // shader cache folder (UTF-8)
    uint32_t vsync;         // 0 = present without waiting, 1 = wait for the monitor (FIFO), 2 = mailbox
    uint32_t stretch;       // 1 = fill the window, 0 = keep the 4:3 aspect (black bars)
    // Image options, "key=value" separated by ';' (unknown keys are ignored; missing ones keep PCSX2's defaults):
    //   fxaa=0/1, texture_filtering=0 nearest / 1 forced bilinear / 2 as the PS2 / 3 forced except sprites,
    //   trilinear=-1 auto / 0 off / 1 as the PS2 / 2 forced, anisotropy=0/2/4/8/16,
    //   cas=0 off / 1 sharpen / 2 sharpen and resize, cas_sharpness=0..100,
    //   shadeboost=0/1, brightness/contrast/saturation/gamma=0..100 (50 = unchanged),
    //   tv_shader=0 none / 1 scanlines / 2 diagonal / 3 triangular / 4 wave / 5 Lottes CRT / 6 4xRGSS / 7 NxAGSS,
    //   present_filter=0 off / 1 smooth / 2 sharp, dithering=0 off / 1 scaled / 2 unscaled / 3 force 32 bit,
    //   blending=0..5 (minimum ... maximum),
    //   texture_dir=<folder holding replacements/> (HD textures, PCSX2's names and formats: PNG, DDS),
    //   texture_precache=0/1 (load all of them at start instead of as the game uses them),
    //   serial=<the game's serial, e.g. SLUS-21284>, title=<the game's title> (PCSX2's per-game folders and dumps),
    //   and the game's gsHWFixes of PCSX2's GameIndex.yaml under the names used there, with the same values
    //   (autoFlush=0..2, textureInsideRT=0..2, alignSprite=0/1, halfPixelOffset=0..5, nativeScaling=0..4,
    //   getSkipCount=GSC_<game>, beforeDraw=OI_<game>, moveHandler=MV_<game>, ... as GameDatabase.cpp applies them).
    //   Modified by ReUnite (2026-10-24): serial, title and the hardware fixes (no game is built in).
    const char *options;
} Pcsx2GsOpenParams;

// Privileged registers at a vsync, in the order of the PS2 map (0x12000000 + 0x10 * i): PMODE, SMODE1, SMODE2, SRFSH,
// SYNCH1, SYNCH2, SYNCV, DISPFB1, DISPLAY1, DISPFB2, DISPLAY2, EXTBUF, EXTDATA, EXTWRITE, BGCOLOR; then CSR, IMR,
// BUSDIR, SIGLBLID (0x12001000, 1010, 1040, 1080).
typedef struct Pcsx2GsPrivRegs
{
    uint64_t regset1[15];
    uint64_t csr;
    uint64_t imr;
    uint64_t busdir;
    uint64_t siglblid;
} Pcsx2GsPrivRegs;

// In-game menu (version 4): a small immediate-mode UI on top of the image, drawn with the DLL's own ImGui. The draw
// callback set with set_menu runs on the GS thread at every present and builds the menu with these calls (UTF-8
// strings; the bool results say "clicked" / "changed" / "open"). Mods will draw their panels with the same table.
typedef struct Pcsx2GsUi
{
    uint32_t version;
    int (*begin_window)(const char *title, int *open, float width, float height); // centered the first time
    void (*end_window)(void);
    int (*begin_tab_bar)(const char *id);
    void (*end_tab_bar)(void);
    int (*begin_tab)(const char *label);
    void (*end_tab)(void);
    void (*text)(const char *text);
    void (*text_wrapped)(const char *text);
    void (*text_disabled)(const char *text);
    void (*text_colored)(uint32_t rgba, const char *text); // R in the low byte
    void (*heading)(const char *text);                     // larger text for titles
    int (*checkbox)(const char *label, int *value);
    int (*button)(const char *label);
    void (*same_line)(void);
    void (*separator)(void);
    void (*spacing)(void);
    int (*begin_child)(const char *id, float width, float height); // scrolling area (0 = fill)
    void (*end_child)(void);
    void (*push_id)(int id);
    void (*pop_id)(void);
    // version 2
    int (*combo)(const char *label, int *current, const char *const *items, int count); // "##id" hides the label
    int (*radio)(const char *label, int active);
    int (*small_button)(const char *label);
    void (*separator_text)(const char *text);
    void (*indent)(void);
    void (*unindent)(void);
    void (*set_next_width)(float width); // width of the next item (0 = default)
    void (*begin_disabled)(int disabled);
    void (*end_disabled)(void);
} Pcsx2GsUi;

typedef void (*Pcsx2GsMenuFn)(const Pcsx2GsUi *ui, void *user);

// Input for the menu, sent by the game window while it is open (any thread; the latest one is used at the next
// frame). Mouse in client pixels; keys and buttons are "held" bits.
typedef struct Pcsx2GsMenuInput
{
    float mouse_x;
    float mouse_y;
    uint32_t mouse_buttons; // bit 0 left, 1 right, 2 middle
    float wheel;            // notches since the last input (positive = up)
    uint32_t keys;          // PCSX2GS_KEY_* bits held
    uint32_t pad;           // PCSX2GS_PAD_* bits held (any controller)
} Pcsx2GsMenuInput;

enum
{
    PCSX2GS_KEY_UP = 1u << 0, PCSX2GS_KEY_DOWN = 1u << 1, PCSX2GS_KEY_LEFT = 1u << 2, PCSX2GS_KEY_RIGHT = 1u << 3,
    PCSX2GS_KEY_ENTER = 1u << 4, PCSX2GS_KEY_SPACE = 1u << 5, PCSX2GS_KEY_ESCAPE = 1u << 6, PCSX2GS_KEY_TAB = 1u << 7,
    PCSX2GS_KEY_SHIFT = 1u << 8, PCSX2GS_KEY_CTRL = 1u << 9,
    PCSX2GS_PAD_UP = 1u << 0, PCSX2GS_PAD_DOWN = 1u << 1, PCSX2GS_PAD_LEFT = 1u << 2, PCSX2GS_PAD_RIGHT = 1u << 3,
    PCSX2GS_PAD_ACCEPT = 1u << 4, PCSX2GS_PAD_BACK = 1u << 5, PCSX2GS_PAD_L1 = 1u << 6, PCSX2GS_PAD_R1 = 1u << 7,
};

typedef struct Pcsx2GsApi
{
    uint32_t version;
    // Creates the device and the renderer (DX11 on Windows, Vulkan on Linux). Returns 0 on failure.
    int (*open)(const Pcsx2GsOpenParams *params);
    void (*close)(void);
    // GIF data in stream order (all paths merged), whole qwords; a tag may continue in the next call.
    void (*gif)(const uint8_t *data, uint32_t qwc);
    // End of a field: copies the registers into the GS's register block, composes the output and presents.
    void (*vsync)(const Pcsx2GsPrivRegs *regs);
    // GS reset (CSR.RESET).
    void (*reset)(void);
    // Local -> host transfer started by TRXDIR = 1 (already sent through gif): reads the next qwc qwords.
    void (*read_fifo)(uint8_t *dst, uint32_t qwc);
    // The window's client size changed.
    void (*resize)(uint32_t width, uint32_t height);
    // Internal resolution multiplier.
    void (*set_scale)(float scale);
    // Replaces the GS local memory (4 MB, the GS's own layout) and drops what the renderer derived from it (a save
    // state was loaded). The GS registers are reset too; games send them again with their next draws.
    void (*load_vram)(const uint8_t *data, uint32_t size);
    // Copies the GS local memory (4 MB) into dst, after writing back what only the GPU has (render targets): for a
    // save state. Returns the bytes copied.
    uint32_t (*save_vram)(uint8_t *dst, uint32_t size);
    // Reads a local -> host transfer's area as it is now (draws flushed, render targets written back), without the
    // GS's own transfer state: for reads the port serves from a cache. Returns the bytes written to dst.
    uint32_t (*read_local)(uint8_t *dst, uint32_t size, uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg);
    // On-screen text drawn over the image at each present (UTF-8; NULL or "" = none): top = a message box at the top
    // left (top_rgba = its background color, R in the low byte; top_alpha fades it), bottom = a line at the bottom left
    // (the FPS counter). Unlike the other calls, any thread may call it.
    void (*set_osd)(const char *top, uint32_t top_rgba, float top_alpha, const char *bottom);
    // Debug: writes the image the GS shows now (internal resolution, before window scaling) as a 24-bit .bmp.
    int (*snapshot)(const char *path);
    // In-game menu: draw = NULL hides it. Any thread.
    void (*set_menu)(Pcsx2GsMenuFn draw, void *user);
    void (*menu_input)(const Pcsx2GsMenuInput *input);
} Pcsx2GsApi;

typedef const Pcsx2GsApi *(*Pcsx2GsGetApiFn)(uint32_t version);

// Generated replacements (ReUnite, 2026-11-05), exported on their own so that the table above
// stays the same: pcsx2gs_add_generated_replacement(name, rects, count, draw, user) names a texture by its PCSX2
// replacement name (as the dumps are named: "<hash>-<palette hash>-<bits>", the extension optional) and rectangles of it,
// in texels of the PS2 texture, that the port draws. The first time the game uses the texture, the library composes it
// once on a worker thread: the texture pack's image of it when a pack has one, else the texture as the game uploaded it
// scaled to the internal resolution (at most 4x, sampled as the game samples it), with each rectangle replaced by what
// draw puts there; with more than one variant, one composition per variant (a texture that has to change as a whole,
// e.g. a symbol that follows the device in use). Call it on the GS thread before open (calls for a name already added
// are ignored). Returns 0 for a name that does not parse. pcsx2gs_generated_replacement_live(name): 1 once the GS draws
// with the composition (any thread).
typedef struct Pcsx2GsRect
{
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
} Pcsx2GsRect;
// Draws rectangle `index` of composition `variant` into rgba: width x height pixels (the rectangle at the composition's
// scale), 8-bit RGBA with straight alpha (255 = opaque), cleared to transparent. Returns nonzero when it drew the
// rectangle; zero keeps the texture's own texels there (a variant may leave a rectangle as the game has it). Called on
// the library's worker thread, once per rectangle and variant. flags: PCSX2GS_GENERATED_PACK_BASE when the composition
// is over a texture pack's image (else over the game's own texture scaled up), PCSX2GS_GENERATED_LINEAR when the game
// samples the texture with bilinear filtering (the scaled-up original was scaled with it). base (ReUnite): the
// image the composition is made over, read-only, as it is before any rectangle is drawn (so the port can build its art
// from the texture's own pixels, at the composition's scale): 8-bit RGBA with the GS's alpha (0x80 = opaque), its
// pixels per texel of the PS2 texture, and where rgba lies in it.
enum
{
    PCSX2GS_GENERATED_PACK_BASE = 1u << 0,
    PCSX2GS_GENERATED_LINEAR = 1u << 1,
};
typedef struct Pcsx2GsComposeBase
{
    const uint8_t *rgba;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;  // bytes per row
    double scale_x;  // pixels per texel
    double scale_y;
    uint32_t cell_x; // the rectangle being drawn, in its pixels
    uint32_t cell_y;
} Pcsx2GsComposeBase;
typedef int (*Pcsx2GsDrawRectFn)(void *user, uint32_t index, uint32_t variant, uint8_t *rgba, uint32_t width, uint32_t height,
                                 uint32_t pitch, uint32_t flags, const Pcsx2GsComposeBase *base);
// variants: how many compositions of the texture (1 or more); the GS draws with the selected one,
// pcsx2gs_set_generated_variant(name, variant) (any thread; variant 0 until then) switches it at the next vsync.
typedef int (*Pcsx2GsAddGeneratedReplacementFn)(const char *name, const Pcsx2GsRect *rects, uint32_t count, uint32_t variants,
                                                Pcsx2GsDrawRectFn draw, void *user);
typedef int (*Pcsx2GsGeneratedReplacementLiveFn)(const char *name);
typedef void (*Pcsx2GsSetGeneratedVariantFn)(const char *name, uint32_t variant);
// ReUnite: the variant the GS draws the named texture with (the one it creates at the texture's next use when the
// texture is not in its cache), -1 before it is composed. A port that changes what points into the texture together
// with the variant waits for this. Any thread.
typedef int (*Pcsx2GsGeneratedVariantInUseFn)(const char *name);

#ifdef __cplusplus
}
#endif
