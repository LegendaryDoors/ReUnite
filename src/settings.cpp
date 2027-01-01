// ReUnite's settings files, config.ini and controls.ini (see settings.h).
#include "settings.h"

#include "runtime/ps2_input_options.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace reunite::settings
{
    namespace
    {
        // The file as written the first time. Every "Key=value" line is a setting; "#Key=value" shows an option that is
        // off. Comments explain the values; the launcher shows them too.
        constexpr const char *kDefaultConfig = R"(# ReUnite settings ({title}). Edit while the game is closed; lines starting with # are comments.
# A variable set in the environment overrides the matching setting here.

[Game]
# Your own disc image (NTSC-U {serial}, .iso). Empty = the file given on the command line, REUNITE_ISO, or any .iso
# in the "game" folder next to ReUnite.exe.
Iso=
# Start the game straight away, without the launcher: 1 = yes, 0 = no (default). Set it back to 0 here to get the
# launcher again.
SkipLauncher=0

[Gameplay]
# Frame rate of gameplay: 30 (as the PS2 before its first movie), 60 (default) or any value up to 240 (120, 144,
# 150...). Above 60 the game's loop runs that many times a second; its physics, animation and camera use elapsed time,
# so the speed stays right. Menus, loading screens and movies always keep their original 60 Hz pacing. The game
# renders a frame per loop only while its CPU and VU1 work for the previous frame fits in one; on a fast desktop that
# holds up to about 120 (about 140 in the heaviest places). The F3 counter shows the real number.
FrameRate=60
# When the PC cannot keep up with that frame rate: 1 = lower it automatically to what the PC holds, so the game and its
# sound keep their real speed (default), 0 = keep it, and the whole game (sound included) runs slower.
AdaptiveFrameRate=1
# Widescreen 16:9: 1 = 16:9 (the camera shows more at the sides, the HUD and menus keep their shape and their
# backgrounds fill the width; the logos, the title, the loading screens and the movies are shown at 4:3), 0 = the
# original 4:3.
Widescreen=0
# The mouse in menus: 1 = point and click (the entry under the cursor lights up, a left click picks it, a click
# elsewhere does nothing; the cursor shows only while you use the mouse), 0 = the mouse buttons only stand in for pad
# buttons (controls.ini).
MenuMouse=1
{buttonPrompts}ButtonPrompts=Auto
{gameplay}
[Video]
# Internal resolution: 1 = native PS2 (640x448), 2 = 1280x896, 3 = 1920x1344 (1080p), 4 = 2560x1792, 6 = 4K,
# 8 = 5120x3584, 12 = 7680x5376 (8K). PCSX2's GS caps it at the graphics card's limit (12 on Direct3D 11).
# Each step multiplies the graphics card's work (2 = 4 times, 3 = 9 times, 4 = 16 times).
InternalResolution=3
# Renderer: D3D11 (Direct3D 11, default) or D3D12 (Direct3D 12). Same picture and the same resolution limit; Direct3D 11
# was a few percent faster at high frame rates on the machine this was built on. Try the other one if the game stutters
# or your graphics driver misbehaves with one of them.
Renderer=D3D11
# Window maximized at start: 1 = yes, 0 = no.
StartMaximized=0
# Fullscreen (borderless) at start, like F11: 1 = yes, 0 = no.
StartFullscreen=0
# FXAA anti-aliasing (light, after the upscale): 1 = on, 0 = off.
FXAA=0
# Texture filtering: 0 = nearest (pixels), 1 = forced bilinear, 2 = as the PS2 (default), 3 = forced except sprites.
TextureFiltering=2
# Trilinear filtering: -1 = automatic (default), 0 = off, 1 = as the PS2, 2 = forced.
TrilinearFiltering=-1
# Anisotropic filtering: 0 = off, 2, 4, 8 or 16.
AnisotropicFiltering=16
# Sharpening (AMD CAS): 0 = off, 1 = sharpen only, 2 = sharpen and resize; SharpeningStrength = 0 to 100.
Sharpening=0
SharpeningStrength=50
# Color correction: 1 = applies Brightness/Contrast/Saturation/Gamma (1 to 100; 50 = unchanged).
ColorCorrection=0
Brightness=50
Contrast=50
Saturation=50
Gamma=50
# TV shader: 0 = none, 1 = scanlines, 2 = diagonal, 3 = triangular, 4 = wave, 5 = CRT (Lottes), 6 = 4xRGSS, 7 = NxAGSS.
TVShader=0
# Screen filter (the image scaled to the window): 0 = none (sharp pixels), 1 = smooth (default), 2 = sharp.
ScreenFilter=1
# Dithering: 0 = off, 1 = scaled, 2 = unscaled (default), 3 = force 32 bit.
Dithering=2
# Blending accuracy: 0 = minimum ... 1 = basic (default) ... 5 = maximum (heavier).
BlendingAccuracy=1
{autoFlush}# Mipmapping (the game's distant textures): 1 = on (default), 0 = off. 0 currently breaks this game's textures (they
# show as noise; it builds them through their mipmap levels): leave it on.
Mipmapping=1
# Deinterlacing of the game's interlaced picture: 0 = automatic (default), 1 = off, 2 = weave (top field first),
# 3 = weave (bottom), 4 = bob (top), 5 = bob (bottom), 6 = blend (top), 7 = blend (bottom), 8 = adaptive (top),
# 9 = adaptive (bottom).
Deinterlacing=0
# Texture preloading: 0 = none, 1 = partial, 2 = full (default).
TexturePreloading=2
# Fine depth: 1 = on (default): surfaces that lie almost on one another far away (windows and signs on walls, stripes on
# vehicles) no longer flicker through each other, as the game's coarse depth made them; 0 = off, as on the PS2.
FineDepth=1
# Upscaling fixes (only matter above 1x; try them if a scene shows lines or misaligned effects):
{halfPixelOffset}# Round sprite: 0 = off (default), 1 = half, 2 = full.
RoundSprite=0
# Align sprite: 1 = on, 0 = off (default).
AlignSprite=0
# Bilinear upscale of dirty textures: 0 = automatic (default), 1 = force bilinear, 2 = force nearest.
BilinearUpscale=0
# Native scaling of some effects: 0 = off (default), 1 = normal, 2 = aggressive, 3 = normal (upscaled),
# 4 = aggressive (upscaled).
NativeScaling=0
# Stretch the image to the window: 1 = yes, 0 = keep the aspect ratio with black bars.
Stretch=0
# HD textures (PCSX2 texture packs, PNG/DDS; the launcher's HD TEXTURES page installs one in
# textures\{serial}\replacements in this file's folder): 1 = use them.
HDTextures=1
# Pack folder (the one with the "replacements" subfolder); empty = textures\{serial} in this file's folder, else
# next to ReUnite.exe.
HDTexturesFolder=
# Load every HD texture at start (1; uses a lot of memory) or as the game uses them (0).
PreloadHDTextures=0
# Texture dumping, for making an HD texture pack (PCSX2's "Dump Textures"): 1 = every texture the game uses is written
# once as a PNG under its pack name, into textures\{serial}\dumps in this file's folder (next to the
# "replacements" folder of the pack in use, if any). Off for normal play: it hashes every texture. Dump with Mipmapping=1 (the
# default): this game builds its textures through their mipmap levels, and the names then match the pack lookup.
DumpTextures=0
# With DumpTextures=1: also each texture's mipmap levels (1; only while Mipmapping=1), and textures while a movie
# plays (1; off by default: every movie frame would be a file).
DumpMipmaps=0
DumpMovieTextures=0

[Runtime]
# Settings passed to the runtime as they are (variable names). Remove the # to turn one on.
# FPS counter (F3 toggles it in game). 1 = on at start.
PS2X_SHOW_FPS=0

# VU1 and GS on their own threads (like PCSX2's "MTVU"): on by default (one frame per vblank at 60 and 120, about
# 148 a second at 240 on a fast desktop). Remove the # to keep everything on the game thread (tops out near 134).
#PS2X_MTVU=0

# Cheat files in PCSX2's format (.pnach), for this disc ({serial}): their names separated by ";", in this file's folder or
# with their whole path. Changes to them, or to this line, count while the game runs; F4 reads them again at once.
#PS2X_PNACH=

# EE cycles charged per loop of the game's code (default 16, urban-reign-recomp's value; 32 was the runtime's old
# estimate). Lower = the game's own code takes less real time per frame; the game's clock is the PC's, so its speed
# does not change. Remove the # to try another value.
#PS2X_EE_LOOP_CYCLES=16
)";

        // controls.ini as written the first time: this header, then [Pad1]-[Pad8] with the runtime's default bindings
        // (defaultControls). The binding syntax is what the runtime parses (ps2_host_input.cpp parseElement, keyCode,
        // applyPadSetting), which follows PCSX2's.
        constexpr const char *kControlsHeader = R"(# ReUnite controllers ({title}). Read when ReUnite.exe starts: edit it while the game is closed.
# Lines starting with # are comments. Delete the file to get the defaults back.
# Same format as PCSX2's controller settings: the [InputSources], [Pad] and [Pad1]...[Pad8] sections of PCSX2.ini can
# be pasted here. A variable set in the environment (PS2X_PAD1_CROSS, PS2X_MULTITAP, ...) overrides this file.
#
#
{controls}#
#   <Button> = <Source>/<Element>. Several lines with the same button = any of them presses it; "a & b" = both held.
#   Buttons: Up, Right, Down, Left (the D-pad), Triangle, Circle, Cross, Square, Select, Start, L1, L2, R1, R2, L3, R3.
#   Stick directions: LUp, LRight, LDown, LLeft (left stick), RUp, RRight, RDown, RLeft (right stick).
#   Keyboard/<Key>: A-Z, 0-9, F10, F12, Up, Down, Left, Right, Space, Return, Tab, Backspace, Escape, Shift, Control,
#                   Alt, LeftShift, RightShift, LeftControl, RightControl, LeftAlt, RightAlt, Insert, Delete, Home, End,
#                   PageUp, PageDown, Comma, Period, Minus, Equal, Slash, Backslash, Semicolon, Apostrophe,
#                   BracketLeft, BracketRight, QuoteLeft, CapsLock, Keypad+0 ... Keypad+9, Keypad+Enter.
#                   F1-F9 and F11 work too, but they are also ReUnite's own keys (F3 FPS counter, F5/F9 quick
#                   save/load state, F11 fullscreen, ...).
#   Pointer-0/LeftButton, RightButton, MiddleButton, Button4, Button5 (the side buttons), ... Button8: mouse buttons.
#   Pointer-0/WheelY+ (wheel up), WheelY- (down), WheelX+ (tilt right), WheelX-: each wheel step is one press.
#
#   [Pad1:Menus] and [Pad1:Title] (ReUnite's addition; PCSX2 ignores them): bindings for when a menu, dialog or
#   movie is on screen (Menus, also the pause menu) and for the logo screens, the attract demo and "Press the START
#   button" (Title, over Menus). A key or button named in such a section does only what the section says while it
#   applies (the later section wins); everything else keeps its [Pad1] binding. Delete both sections to have the
#   [Pad1] bindings everywhere.
#   SDL-<n>/<Element>: controller n. Like PCSX2, an Xbox controller keeps its XInput number and the others take the
#                   lowest free one; ReUnite prints "[input] SDL-<n>: <name>" in its console when a controller connects.
#     Buttons: FaceSouth (Cross / A), FaceEast (Circle / B), FaceWest (Square / X), FaceNorth (Triangle / Y), DPadUp,
#              DPadDown, DPadLeft, DPadRight, Back, Start, Guide, LeftShoulder, RightShoulder, LeftStick, RightStick,
#              Misc1, Paddle1-4, Touchpad
#     Axes: +LeftTrigger, +RightTrigger, -LeftX, +LeftX, -LeftY (up), +LeftY (down), -RightX, +RightX, -RightY, +RightY
#   LargeMotor / SmallMotor = SDL-<n>/LargeMotor / SmallMotor: the controller that vibrates (remove the line = no
#   vibration); LargeMotorScale / SmallMotorScale: strength (1 = normal, 0 = off).
#   Deadzone (0-0.95) and AxisScale (1.33 = PCSX2's default) for the sticks; ButtonDeadzone (0-0.95): how far a
#   trigger or stick bound to a button must move to press it; InvertL / InvertR: 1 = X, 2 = Y, 3 = both.
#   Type = None: no controller in that port or slot (DualShock2 = a controller).
#   Defaults: Pad1 = the keyboard and mouse above and controller SDL-0; Pad<n> = SDL-<n-1>.

[InputSources]
# Controllers through SDL (vibration; PlayStation controllers without Steam or DS4Windows): true. false = GLFW's
# gamepads instead (no vibration; SDL-<n> is then GLFW's gamepad n).
SDL = true

[Pad]
# Multitap (four controllers on one port), as in PCSX2: true plugs one into that port. Without one, Pad1 and Pad2 are
# the two controller ports. A multitap's slots B-D are Pad3-Pad5; with both ports on, port 2's slots are Pad3-Pad5 and
# port 1's Pad6-Pad8 (PCSX2 numbers port 1's first).
MultitapPort1 = false
MultitapPort2 = false
)";

        // The runtime reads up to 8 players (ps2_host_input.h kMaxPlayers: two ports, each with a multitap).
        constexpr uint32_t kPadSections = 8u;

        // The half-pixel offset of a game that gives none: PCSX2's default.
        constexpr const char *kDefaultHalfPixelOffset =
            "# Half-pixel offset: 0 = off (default), 1 = normal (vertex), 2 = special (texture), 3 = special (texture,\n"
            "# aggressive), 4 = align to native, 5 = align to native with texture offset.\n"
            "HalfPixelOffset=0\n";

        // The auto flush lines for the game's PCSX2 GameIndex value (GameTexts::autoFlush).
        std::string autoFlushSetting(int value)
        {
            if (value == 2)
                return "# Auto flush (PCSX2's fix for this game's glow effects): 2 = full (default, PCSX2's setting), 1 = sprites only (about\n"
                       "# 7% more frames at high frame rates, glows may render wrong), 0 = off.\n"
                       "AutoFlush=2\n";
            if (value == 1)
                return "# Auto flush (PCSX2's fix for this game's effects): 1 = sprites only (default, PCSX2's setting), 2 = full (slower),\n"
                       "# 0 = off.\n"
                       "AutoFlush=1\n";
            return "# Auto flush: 0 = off (default: PCSX2 sets none for this game), 1 = sprites only, 2 = full (slower).\n"
                   "AutoFlush=0\n";
        }

        // config.ini's ButtonPrompts comment: the GameCube's symbols are a choice only in a game that has them.
        std::string buttonPromptsComment(bool gameCube)
        {
            return std::string("# Button symbols in the game's hints and menus: Auto = the keys and mouse buttons you bound (controls.ini) while you\n"
                               "# play with the keyboard and mouse, your controller's own symbols while you use one (the last one you pressed a button\n"
                               "# on; moving the mouse does not count): ") +
                   (gameCube ? "Xbox, Nintendo Switch and GameCube pads get theirs, PlayStation and other pads\n"
                               "# the PS2 symbols; Keyboard = always the keys; Controller = always the controller's; PlayStation, Xbox, Nintendo or\n"
                               "# GameCube = always those.\n"
                             : "Xbox and Nintendo Switch pads get theirs, PlayStation and other pads (GameCube\n"
                               "# pads too: the game has no GameCube symbols) the PS2 symbols; Keyboard = always the keys; Controller = always the\n"
                               "# controller's; PlayStation, Xbox or Nintendo = always those.\n");
        }

        // The game the files are for (setGame): its name, serial, controls, own [Gameplay] settings, auto flush,
        // half-pixel offset and button symbols in the templates' {title}, {serial}, {controls}, {gameplay},
        // {autoFlush}, {halfPixelOffset} and {buttonPrompts}.
        std::string g_title = "the game";
        std::string g_serial = "the game's serial";
        std::string g_controls;
        std::string g_gameplay;
        std::string g_autoFlush = autoFlushSetting(2);
        std::string g_halfPixelOffset = kDefaultHalfPixelOffset;
        std::string g_buttonPrompts = buttonPromptsComment(true);
        bool g_gameCubeButtons = true;

        std::string fill(std::string text)
        {
            const std::pair<const char *, const std::string *> fields[] = {
                {"{title}", &g_title},       {"{serial}", &g_serial},       {"{controls}", &g_controls},
                {"{gameplay}", &g_gameplay}, {"{autoFlush}", &g_autoFlush}, {"{halfPixelOffset}", &g_halfPixelOffset},
                {"{buttonPrompts}", &g_buttonPrompts}};
            for (const auto &[token, value] : fields)
                for (size_t at = text.find(token); at != std::string::npos; at = text.find(token, at + value->size()))
                    text.replace(at, std::char_traits<char>::length(token), *value);
            return text;
        }

        const std::string &configTemplate()
        {
            static std::string text;
            text = fill(kDefaultConfig);
            return text;
        }

        struct Setting
        {
            const char *section;  // lower case
            const char *key;      // lower case
            const char *variable; // the environment variable the runtime or the game layer reads
        };
        constexpr Setting kSettings[] = {
            {"game", "iso", "REUNITE_ISO"},
            {"game", "skiplauncher", "REUNITE_SKIP_LAUNCHER"},
            {"gameplay", "framerate", "REUNITE_FRAME_RATE"},
            {"gameplay", "adaptiveframerate", "PS2X_VBLANK_ADAPTIVE"},
            {"gameplay", "widescreen", "REUNITE_WIDESCREEN"},
            {"gameplay", "menumouse", "REUNITE_MENU_POINTER"},
            {"gameplay", "buttonprompts", "REUNITE_BUTTON_PROMPTS"},
            {"gameplay", "levelselect", "REUNITE_LEVEL_SELECT"}, // a game's own (GameTexts::gameplaySettings)
            {"gameplay", "extras", "REUNITE_EXTRAS"},            // the same
            {"video", "internalresolution", "PS2X_GS_SCALE"},
            {"video", "renderer", "PS2X_PCSX2_RENDERER"},
            {"video", "startmaximized", "REUNITE_START_MAXIMIZED"},
            {"video", "startfullscreen", "REUNITE_START_FULLSCREEN"},
            {"video", "fxaa", "PS2X_PCSX2_FXAA"},
            {"video", "texturefiltering", "PS2X_PCSX2_TEXTURE_FILTERING"},
            {"video", "trilinearfiltering", "PS2X_PCSX2_TRILINEAR"},
            {"video", "anisotropicfiltering", "PS2X_PCSX2_ANISOTROPY"},
            {"video", "sharpening", "PS2X_PCSX2_CAS"},
            {"video", "sharpeningstrength", "PS2X_PCSX2_CAS_SHARPNESS"},
            {"video", "colorcorrection", "PS2X_PCSX2_SHADEBOOST"},
            {"video", "brightness", "PS2X_PCSX2_BRIGHTNESS"},
            {"video", "contrast", "PS2X_PCSX2_CONTRAST"},
            {"video", "saturation", "PS2X_PCSX2_SATURATION"},
            {"video", "gamma", "PS2X_PCSX2_GAMMA"},
            {"video", "tvshader", "PS2X_PCSX2_TV_SHADER"},
            {"video", "screenfilter", "PS2X_PCSX2_PRESENT_FILTER"},
            {"video", "dithering", "PS2X_PCSX2_DITHERING"},
            {"video", "blendingaccuracy", "PS2X_PCSX2_BLENDING"},
            {"video", "autoflush", "PS2X_PCSX2_AUTOFLUSH"},
            {"video", "mipmapping", "PS2X_PCSX2_MIPMAP"},
            {"video", "deinterlacing", "PS2X_PCSX2_DEINTERLACE"},
            {"video", "texturepreloading", "PS2X_PCSX2_TEXTURE_PRELOADING"},
            {"video", "halfpixeloffset", "PS2X_PCSX2_HALF_PIXEL_OFFSET"},
            {"video", "roundsprite", "PS2X_PCSX2_ROUND_SPRITE"},
            {"video", "alignsprite", "PS2X_PCSX2_ALIGN_SPRITE"},
            {"video", "bilinearupscale", "PS2X_PCSX2_BILINEAR_UPSCALE"},
            {"video", "nativescaling", "PS2X_PCSX2_NATIVE_SCALING"},
            {"video", "finedepth", "PS2X_PCSX2_FINE_DEPTH"},
            {"video", "stretch", "PS2X_PCSX2_STRETCH"},
            {"video", "hdtextures", "PS2X_PCSX2_TEXTURES"},
            {"video", "hdtexturesfolder", "PS2X_PCSX2_TEXTURE_DIR"},
            {"video", "preloadhdtextures", "PS2X_PCSX2_TEXTURE_PRECACHE"},
            {"video", "dumptextures", "PS2X_PCSX2_DUMP_TEXTURES"},
            {"video", "dumpmipmaps", "PS2X_PCSX2_DUMP_MIPMAPS"},
            {"video", "dumpmovietextures", "PS2X_PCSX2_DUMP_FMV"},
        };

        std::string trim(const std::string &text)
        {
            const size_t begin = text.find_first_not_of(" \t\r");
            const size_t end = text.find_last_not_of(" \t\r");
            return begin == std::string::npos ? std::string() : text.substr(begin, end - begin + 1);
        }

        std::string lower(std::string text)
        {
            for (char &c : text)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return text;
        }

        std::string upper(std::string text)
        {
            for (char &c : text)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            return text;
        }

        // Which file set each variable this program exported (load, loadControls, reapply*), so a re-export after the
        // launcher's edits changes or removes exactly those and never a variable the environment had before.
        enum class Origin
        {
            Config,
            Controls
        };
        std::map<std::string, Origin> g_exported;

        void setVariable(const std::string &variable, const std::string &value)
        {
#if defined(_WIN32)
            _putenv_s(variable.c_str(), value.c_str());
#else
            setenv(variable.c_str(), value.c_str(), 1);
#endif
        }

        void unsetVariable(const std::string &variable)
        {
#if defined(_WIN32)
            _putenv_s(variable.c_str(), ""); // an empty value removes it from the environment
#else
            unsetenv(variable.c_str());
#endif
        }

        bool setIfUnset(const std::string &variable, const std::string &value, Origin origin)
        {
            if (variable.empty() || value.empty())
                return false;
            if (const char *current = std::getenv(variable.c_str()); current && *current)
                return false;
            setVariable(variable, value);
            g_exported[variable] = origin;
            return true;
        }

        // A file's whole text (binary: the lines keep a "\r" that trim removes), without a UTF-8 byte order mark.
        bool readText(const std::filesystem::path &path, std::string &text)
        {
            std::ifstream file(path, std::ios::binary);
            if (!file)
                return false;
            std::ostringstream content;
            content << file.rdbuf();
            text = content.str();
            if (text.rfind("\xEF\xBB\xBF", 0) == 0)
                text.erase(0, 3);
            return true;
        }

        // "Key=value" of a line, or false for comments, blanks and section headers. `section` tracks the headers.
        bool parseLine(const std::string &raw, std::string &section, std::string &key, std::string &value)
        {
            const std::string line = trim(raw);
            if (line.empty() || line[0] == '#' || line[0] == ';')
                return false;
            if (line.front() == '[' && line.back() == ']')
            {
                section = lower(trim(line.substr(1, line.size() - 2)));
                return false;
            }
            const size_t equals = line.find('=');
            if (equals == std::string::npos)
                return false;
            key = trim(line.substr(0, equals));
            value = trim(line.substr(equals + 1));
            return !key.empty();
        }

        std::string variableForLower(const std::string &section, const std::string &keyLower)
        {
            for (const Setting &setting : kSettings)
                if (section == setting.section && keyLower == setting.key)
                    return setting.variable;
            // [Runtime] (or anywhere): a runtime variable by its own name.
            if (keyLower.rfind("ps2x_", 0) == 0 || keyLower.rfind("reunite_", 0) == 0)
                return upper(keyLower);
            return std::string();
        }

        // The file a missing controls.ini is written with.
        std::string defaultControlsText()
        {
            std::string text = fill(kControlsHeader);
            for (uint32_t pad = 0; pad < kPadSections; ++pad)
            {
                text += "\n[Pad" + std::to_string(pad + 1u) + "]\n";
                for (const auto &[key, value] : ps2_host_input::defaultPadSettings(pad))
                    text += key + " = " + value + "\n";
                for (const auto &layer : ps2_host_input::defaultPadLayers(pad))
                {
                    text += "\n[Pad" + std::to_string(pad + 1u) + ":" + layer.name + "]\n";
                    for (const auto &[key, value] : layer.settings)
                        text += key + " = " + value + "\n";
                }
            }
            return text;
        }

        // "pad1".."pad8" (a lower-case section name) -> 1..8, and "pad1:<layer>" -> 1 and the layer name (letters and
        // digits); pad 0 for any other section.
        struct PadSection
        {
            uint32_t pad = 0u;
            std::string layer;
        };
        PadSection padSection(const std::string &section)
        {
            const std::string base = section.substr(0, section.find(':'));
            if (base.size() != 4u || base.rfind("pad", 0) != 0 || base[3] < '1' || base[3] >= static_cast<char>('1' + kPadSections))
                return {};
            PadSection result{static_cast<uint32_t>(base[3] - '0'), {}};
            if (section.size() > base.size())
            {
                result.layer = trim(section.substr(base.size() + 1u));
                if (result.layer.empty() || !std::all_of(result.layer.begin(), result.layer.end(), [](unsigned char ch)
                                                         { return std::isalnum(ch) != 0; }))
                    return {};
            }
            return result;
        }

        // config.ini's settings as load reads them: every "Key=value" line in file order, then the template's defaults
        // of the settings the text lacks ("#Key=value" counts as present: an option shown but off). `missing` gets the
        // text load appends to the file for those.
        std::vector<std::pair<std::string, std::string>> scanConfig(const std::string &content, std::string *missing)
        {
            std::vector<std::pair<std::string, std::string>> exports;
            std::set<std::string> present; // "section/key" seen in the text (also the commented-out ones)
            std::istringstream file(content);
            std::string section, line, key, value;
            while (std::getline(file, line))
            {
                const std::string text = trim(line);
                if (text.size() > 1u && text[0] == '#' && text.find('=') != std::string::npos && text.find(' ') > text.find('='))
                {
                    // "#Key=value": an option shown but off. Remembered so a newer template does not append it again.
                    std::string ignored;
                    std::string offKey, offValue;
                    if (parseLine(text.substr(1), ignored, offKey, offValue))
                        present.insert(section + "/" + lower(offKey));
                    continue;
                }
                if (!parseLine(line, section, key, value))
                    continue;
                present.insert(section + "/" + lower(key));
                if (const std::string variable = variableForLower(section, lower(key)); !variable.empty())
                    exports.emplace_back(variable, value);
            }

            // Settings a newer version added: their comments and defaults, which also apply to this run.
            std::string comments, templateSection, lastWritten;
            std::istringstream defaults(configTemplate());
            while (std::getline(defaults, line))
            {
                const std::string text = trim(line);
                if (text.empty())
                {
                    comments.clear();
                    continue;
                }
                if (text[0] == '#' && !(text.size() > 1u && text.find('=') != std::string::npos && text.find(' ') > text.find('=')))
                {
                    comments += line + "\n";
                    continue;
                }
                std::string entryKey, entryValue;
                const bool off = text[0] == '#';
                if (!parseLine(off ? text.substr(1) : text, templateSection, entryKey, entryValue))
                {
                    comments.clear(); // a section header
                    continue;
                }
                if (!present.count(templateSection + "/" + lower(entryKey)))
                {
                    if (missing)
                    {
                        if (templateSection != lastWritten)
                        {
                            std::string title = templateSection;
                            if (!title.empty())
                                title[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(title[0])));
                            *missing += "\n[" + title + "]\n";
                            lastWritten = templateSection;
                        }
                        *missing += comments + text + "\n";
                    }
                    if (!off)
                        if (const std::string variable = variableForLower(templateSection, lower(entryKey)); !variable.empty())
                            exports.emplace_back(variable, entryValue);
                }
                comments.clear();
            }
            return exports;
        }

        // controls.ini's variables as loadControls exports them (a [PadN] key's bindings joined with ';').
        std::map<std::string, std::string> scanControls(const std::string &content)
        {
            std::map<std::string, std::string> variables;
            bool multitapListed = false;
            std::string multitapPorts; // "1", "2", "12" (the order of the file's lines)
            std::istringstream file(content);
            std::string section, line, key, value;
            while (std::getline(file, line))
            {
                const std::string text = trim(line);
                if (text.size() > 1u && text.front() == '[' && text.back() == ']')
                {
                    // A [PadN] section, even an empty one, replaces that player's defaults (PCSX2: only what is listed);
                    // a [PadN:<Layer>] section adds a layer (PS2X_PAD<n>_LAYERS, in file order), and once the file has
                    // any, the default layers are not used.
                    section = lower(trim(text.substr(1, text.size() - 2)));
                    const PadSection pad = padSection(section);
                    if (pad.pad != 0u && pad.layer.empty())
                        variables["PS2X_PAD" + std::to_string(pad.pad)] = "1";
                    else if (pad.pad != 0u)
                    {
                        std::string &layers = variables["PS2X_PAD" + std::to_string(pad.pad) + "_LAYERS"];
                        if (("," + layers + ",").find("," + pad.layer + ",") == std::string::npos)
                            layers += (layers.empty() ? "" : ",") + pad.layer;
                    }
                    continue;
                }
                if (!parseLine(text, section, key, value))
                    continue;
                const std::string keyLower = lower(key);
                if (section == "inputsources" && keyLower == "sdl")
                    variables["PS2X_SDL_INPUT"] = lower(value) == "false" || value == "0" ? "0" : "1";
                else if (section == "pad" && (keyLower == "multitapport1" || keyLower == "multitapport2"))
                {
                    multitapListed = true;
                    const char port = keyLower.back();
                    const std::string on = lower(value);
                    if ((on == "true" || on == "1") && multitapPorts.find(port) == std::string::npos)
                        multitapPorts += port;
                }
                else if (const PadSection pad = padSection(section); pad.pad != 0u && !value.empty())
                {
                    // The runtime reads PS2X_PAD<n>_<PCSX2 key in upper case> and PS2X_PAD<n>_LAYER_<LAYER>_<KEY>
                    // (ps2_host_input.cpp loadPadConfig).
                    const std::string prefix = "PS2X_PAD" + std::to_string(pad.pad) + "_" +
                                               (pad.layer.empty() ? "" : "LAYER_" + upper(pad.layer) + "_");
                    std::string &joined = variables[prefix + upper(key)];
                    joined += (joined.empty() ? "" : ";") + value;
                }
            }
            if (multitapListed)
                variables["PS2X_MULTITAP"] = multitapPorts.empty() ? "0" : multitapPorts;
            return variables;
        }

        // The launcher's re-export (settings.h reapplyConfig): `wanted` holds a variable's first non-empty value.
        size_t reexport(const std::map<std::string, std::string> &wanted, Origin origin)
        {
            size_t changes = 0u;
            for (const auto &[variable, value] : wanted)
            {
                const char *current = std::getenv(variable.c_str());
                const auto exported = g_exported.find(variable);
                if (exported != g_exported.end() && exported->second != origin)
                    continue; // the other file's, set first (as load and loadControls order them)
                if (exported == g_exported.end() && current && *current)
                    continue; // in the environment before: that value wins
                if (current && value == current)
                    continue;
                setVariable(variable, value);
                g_exported[variable] = origin;
                ++changes;
            }
            // What the file no longer gives (a binding removed, a setting emptied): back to the runtime's own default.
            for (auto it = g_exported.begin(); it != g_exported.end();)
            {
                if (it->second == origin && !wanted.count(it->first))
                {
                    unsetVariable(it->first);
                    it = g_exported.erase(it);
                    ++changes;
                }
                else
                    ++it;
            }
            return changes;
        }
    }

    std::string variableFor(const std::string &section, const std::string &key)
    {
        return variableForLower(lower(trim(section)), lower(trim(key)));
    }

    void setGame(const GameTexts &game)
    {
        g_title = game.title ? game.title : "";
        g_serial = game.serial ? game.serial : "";
        g_controls = game.controlsHelp ? game.controlsHelp : "";
        g_gameplay = game.gameplaySettings ? game.gameplaySettings : "";
        g_halfPixelOffset = game.halfPixelOffsetSetting ? game.halfPixelOffsetSetting : kDefaultHalfPixelOffset;
        g_autoFlush = autoFlushSetting(game.autoFlush);
        g_buttonPrompts = buttonPromptsComment(game.gameCubeButtons);
        g_gameCubeButtons = game.gameCubeButtons;
    }

    bool gameCubeButtons()
    {
        return g_gameCubeButtons;
    }

    std::string defaultConfig()
    {
        return configTemplate();
    }

    std::string defaultControls()
    {
        return defaultControlsText();
    }

    std::vector<std::pair<std::string, std::string>> configVariables(const std::string &text)
    {
        return scanConfig(text.rfind("\xEF\xBB\xBF", 0) == 0 ? text.substr(3) : text, nullptr);
    }

    std::map<std::string, std::string> controlsVariables(const std::string &text)
    {
        return scanControls(text.rfind("\xEF\xBB\xBF", 0) == 0 ? text.substr(3) : text);
    }

    size_t load(const std::filesystem::path &path)
    {
        std::error_code error;
        if (!std::filesystem::exists(path, error))
        {
            std::ofstream out(path, std::ios::binary);
            out << configTemplate();
            std::fprintf(stderr, "[settings] wrote %s with the defaults\n", path.string().c_str());
        }
        std::string text;
        if (!readText(path, text))
        {
            std::fprintf(stderr, "[settings] cannot read %s\n", path.string().c_str());
            return 0u;
        }
        std::string missing;
        size_t applied = 0u;
        for (const auto &[variable, value] : scanConfig(text, &missing))
            if (setIfUnset(variable, value, Origin::Config))
                ++applied;
        if (!missing.empty())
        {
            std::ofstream out(path, std::ios::app | std::ios::binary);
            out << "\n# New settings (added by ReUnite with their default value)\n" << missing;
            std::fprintf(stderr, "[settings] %s: new settings appended with their defaults\n", path.string().c_str());
        }
        std::fprintf(stderr, "[settings] %s: %zu setting(s) applied\n", path.string().c_str(), applied);
        return applied;
    }

    size_t loadControls(const std::filesystem::path &path)
    {
        std::error_code error;
        if (!std::filesystem::exists(path, error))
        {
            std::ofstream out(path, std::ios::binary);
            out << defaultControlsText();
            std::fprintf(stderr, "[settings] wrote %s with the default controls\n", path.string().c_str());
        }
        std::string text;
        if (!readText(path, text))
        {
            std::fprintf(stderr, "[settings] cannot read %s\n", path.string().c_str());
            return 0u;
        }
        size_t applied = 0u;
        for (const auto &[variable, value] : scanControls(text))
            if (setIfUnset(variable, value, Origin::Controls))
                ++applied;
        std::fprintf(stderr, "[settings] %s: %zu controller setting(s) applied\n", path.string().c_str(), applied);
        return applied;
    }

    size_t reapplyConfig(const std::string &text)
    {
        std::map<std::string, std::string> wanted;
        for (const auto &[variable, value] : configVariables(text))
            if (!value.empty())
                wanted.emplace(variable, value); // the first non-empty value wins, as setIfUnset made it in load
        const size_t changes = reexport(wanted, Origin::Config);
        std::fprintf(stderr, "[settings] config.ini applied again: %zu variable(s) changed\n", changes);
        return changes;
    }

    size_t reapplyControls(const std::string &text)
    {
        std::map<std::string, std::string> wanted;
        for (const auto &[variable, value] : controlsVariables(text))
            if (!value.empty())
                wanted.emplace(variable, value);
        const size_t changes = reexport(wanted, Origin::Controls);
        std::fprintf(stderr, "[settings] controls.ini applied again: %zu variable(s) changed\n", changes);
        return changes;
    }

    bool overriddenByEnvironment(const std::string &variable)
    {
        const char *current = variable.empty() ? nullptr : std::getenv(variable.c_str());
        return current && *current && !g_exported.count(variable);
    }
}
