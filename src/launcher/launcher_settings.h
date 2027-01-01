// ReUnite, GPL-3.0. What the launcher's pages change: config.ini and controls.ini next to
// ReUnite.exe (src/settings.h), edited line by line, and exported again to the environment before the game starts.
//
// Use: after settings::load / loadControls (main.cpp), open both files (Config::load, Controls::load), let the pages
// read rows() and change them, then at PLAY call apply() on both (re-exports their text over what load/loadControls
// exported; nothing of the runtime has read them yet) and save() (atomic: a temporary file, then a rename; a file that
// cannot be written still applies to this run). No raylib types here; the raylib key and mouse codes are plain ints.
//
// Controls (the table of the Controls page, player 1 = controls.ini [Pad1]; the actions are the game's, an ActionSpec
// table from its launcher description). The semantics:
//   - An action has one slot per PS2 input it drives: in Nicktoons Unite! JUMP the Circle button, MOVE the four
//     left-stick directions (up, left, down, right: W A S D), LOOK the right stick's, SWITCH HERO the four D-pad
//     directions (up = Timmy, right = SpongeBob, down = Jimmy, left = Danny: 1 2 3 4), SWITCH WEAPON L2 (previous) and
//     R2 (next). A multi-slot action is rebound one slot at a time (the page asks for each in turn).
//   - A captured key replaces every keyboard key of the slot and keeps its mouse bindings; a mouse button or wheel
//     direction replaces the slot's mouse bindings and keeps its keys. Directions take keys only (no mouse).
//   - A key or mouse binding another [Pad1] input already has is moved: it leaves that input (also inputs outside the
//     table, e.g. Backspace = Triangle), which may be left without a key (the page shows it empty).
//   - A controller button, stick direction or trigger is swapped: the input that had it gets this slot's previous
//     controller binding, so every PS2 button stays on the controller. Bindings are stored on player 1's controller
//     (padDevice(), SDL-0 by default) whichever controller the press came from: rebinding changes which button, never
//     which controller is player 1.
//   - Not accepted: Escape (it cancels a capture and is the launcher's back key; Restore puts it back on PAUSE), F1-F9
//     and F11 (ReUnite's own keys), a controller's Guide button, keys the runtime cannot name (rejectReason says why).
//   - The binding layers [Pad1:Menus], [Pad1:Title], [Pad1:Upgrade] are never rewritten: a key they name does what they
//     say in the menus whatever gameplay action it gets (Return and Space stay OK, Escape back, Delete delete). One
//     addition keeps the menus usable from the keyboard: when an arrow key leaves the D-pad (SWITCH HERO), the Menus
//     layer gets "<Arrow> = Keyboard/<Arrow>" so the arrows still move the menus' selection (Goddard's pages read only
//     the D-pad). A file without a Menus layer (the player removed it) gets nothing.
//   - Restore puts an action's default keys, mouse bindings and controller binding back (the runtime's defaults,
//     ps2_host_input::defaultPadSettings), moving / swapping them away from other inputs by the same rules.
//   - The launcher's own keys (arrows, Enter, Escape, Backspace) are fixed and never read from controls.ini, so no
//     binding can lock the player out of the launcher.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace reunite::launcher
{
    // ---- Line-preserving .ini editing -------------------------------------------------------------------------------

    // An .ini file kept as its lines: every comment, blank line, unknown line, line ending and the order stay as they
    // were; a changed setting rewrites only its value. Reads it with the rules of src/settings.cpp (trimmed lines, '#'
    // and ';' comments, "[Section]" headers in any case, "Key=value" split at the first '=', keys in any case; a section
    // may appear several times, as load's appended "New settings" do).
    class IniFile
    {
    public:
        bool load(const std::filesystem::path &path); // false when it cannot be read (then empty)
        void setText(std::string text);
        [[nodiscard]] std::string text() const;
        // Writes the text to a temporary file next to `path`, then replaces `path` with it. Unchanged text: nothing is
        // written. False when it cannot be written.
        bool save(const std::filesystem::path &path);
        [[nodiscard]] bool changed() const; // since load / setText / save

        [[nodiscard]] bool hasSection(std::string_view section) const;
        [[nodiscard]] std::vector<std::string> sections() const; // lower case, file order, each once
        // The first "Key=value" of the key in the section (any occurrence of the section).
        [[nodiscard]] std::optional<std::string> get(std::string_view section, std::string_view key) const;
        // Every value of the key in the section, in file order (controls.ini repeats a key once per binding).
        [[nodiscard]] std::vector<std::string> values(std::string_view section, std::string_view key) const;
        // Changes the first line of the key (later ones of it are left alone; they never win in config.ini). A missing
        // key: a "#Key=value" line of the section is turned on in place, else a line is added after the section's last
        // setting (the first occurrence of the section), else the section is added at the end of the file.
        void set(std::string_view section, std::string_view key, std::string_view value);
        // Makes the key's lines hold exactly `values` (one line each): existing lines are rewritten in place, extra ones
        // removed, new ones added after the key's last line (or as set() adds a line). Nothing at all: no line left.
        void setValues(std::string_view section, std::string_view key, const std::vector<std::string> &values);
        // Appends "[name]" and its "key = value" lines at the end of the file.
        void appendSection(std::string_view name, const std::vector<std::pair<std::string, std::string>> &entries);

    private:
        struct Line
        {
            std::string text; // without its line ending
            std::string eol;  // "\n", "\r\n" or "" (the last line)
        };
        // Each line as read (kind, its section, key, value), rebuilt after an edit: the pages query every frame.
        struct Parsed
        {
            int kind = 0;
            std::string section; // a header's name, else the section the line is in (lower case)
            std::string key;     // lower case
            std::string value;
        };
        std::vector<Line> m_lines;
        std::string m_bom;
        std::string m_saved; // the text as loaded or last saved
        mutable std::vector<Parsed> m_parsed;
        mutable bool m_dirty = true;
        const std::vector<Parsed> &parsed() const;
        size_t insertionPoint(std::string_view section, bool &found) const;
        void insertLine(size_t at, std::string text);
        std::string separator() const;
        std::string newline() const;
    };

    // ---- config.ini: the PLAY, PICTURE and Controls pages' settings -------------------------------------------------

    enum class Page
    {
        Play,
        Picture,
        Controls
    };

    enum class SettingId
    {
        Resolution,    // [Video] InternalResolution (PS2X_GS_SCALE)
        FrameRate,     // [Gameplay] FrameRate (REUNITE_FRAME_RATE)
        Widescreen,    // [Gameplay] Widescreen (REUNITE_WIDESCREEN)
        Fullscreen,    // [Video] StartFullscreen (REUNITE_START_FULLSCREEN)
        HdTextures,    // [Video] HDTextures (PS2X_PCSX2_TEXTURES)
        Renderer,      // [Video] Renderer (PS2X_PCSX2_RENDERER)
        TextureFilter, // [Video] AnisotropicFiltering (PS2X_PCSX2_ANISOTROPY)
        Sharpening,    // [Video] Sharpening + SharpeningStrength (PS2X_PCSX2_CAS, _CAS_SHARPNESS)
        TvLook,        // [Video] TVShader (PS2X_PCSX2_TV_SHADER)
        Brightness,    // [Video] Brightness + ColorCorrection (PS2X_PCSX2_BRIGHTNESS, _SHADEBOOST)
        FpsCounter,    // [Runtime] PS2X_SHOW_FPS
        ButtonPrompts, // [Gameplay] ButtonPrompts (REUNITE_BUTTON_PROMPTS)
        LevelSelect,   // [Gameplay] LevelSelect (REUNITE_LEVEL_SELECT): a game's own, for a game that has a level select
        Extras,        // the same key for a game with more to show: 0 off, 1 its level select, 2 all its developers left
        ExtrasOnOff,   // [Gameplay] Extras (REUNITE_EXTRAS), for a game whose own Extras menu gets what was left in it
    };

    // The PICTURE page's settings (the renderer's: every game's).
    inline constexpr SettingId kPictureSettings[] = {SettingId::Renderer,   SettingId::TextureFilter, SettingId::Sharpening,
                                                     SettingId::TvLook,     SettingId::Brightness,    SettingId::FpsCounter};

    struct Choice
    {
        std::string value; // as written to config.ini ("3", "D3D11"; Sharpening's: "0", "1:0", "1:50", "1:100")
        std::string label; // as the page shows it, capitals ("1080P", "DIRECTX 11", "ON")
    };

    struct SettingRow
    {
        SettingId id{};
        Page page{};
        std::string label;           // "RESOLUTION"
        std::string section, key;    // in config.ini ("Video", "InternalResolution")
        std::vector<Choice> choices; // in the order < > step through them
        int defaultChoice = 0;
        int current = 0;          // the choice in effect; -1: the file has a value the list lacks (currentLabel shows it)
        std::string currentLabel; // the current value as the page shows it
        bool wraps = false;       // > past the last choice goes back to the first (toggles and unordered lists)
        std::string help;         // the blue hint box's line
        std::string overriddenBy; // the environment variable that wins over the file for this run ("" = none)
    };

    // An HD texture pack where the runtime looks for one (gs_pcsx2_backend.cpp: [Video] HDTexturesFolder, else
    // textures\<the game's serial> in PS2X_DATA_DIR or next to the program or up to three folders above it): the folder
    // holding "replacements".
    struct TexturePack
    {
        bool installed = false;
        std::filesystem::path folder;
    };

    class Config
    {
    public:
        // config.ini in the game's data folder (settings::load has already written or completed it); `serial` the
        // game's ("SLUS-21284"), whose name the runtime's HD texture pack folder has.
        bool load(const std::filesystem::path &path, std::string_view serial);
        bool save();                         // atomic; false when it cannot be written
        size_t apply() const;                // settings::reapplyConfig of the current text
        [[nodiscard]] bool changed() const;
        [[nodiscard]] const IniFile &ini() const { return m_ini; }
        [[nodiscard]] const std::filesystem::path &path() const { return m_path; }

        [[nodiscard]] std::vector<SettingRow> rows(std::span<const SettingId> ids) const; // those rows, in that order
        [[nodiscard]] SettingRow row(SettingId id) const;
        void select(SettingId id, int choice);    // writes that choice
        void step(SettingId id, int direction);   // -1 = <, +1 = > (from a value the list lacks: the nearest choice)
        void restoreDefault(SettingId id);

        // [Game] Iso, written as UTF-8 (the first-run page's disc image); "" = none.
        [[nodiscard]] std::filesystem::path iso() const;
        void setIso(const std::filesystem::path &image);
        // [Game] SkipLauncher (REUNITE_SKIP_LAUNCHER): 1 = boot straight into the game.
        [[nodiscard]] bool skipLauncher() const;
        void setSkipLauncher(bool skip);

        [[nodiscard]] TexturePack texturePack() const;
        // After the launcher installed a pack in the data folder: HD textures on, and no HDTexturesFolder pointing the
        // runtime elsewhere.
        void usePackInDataFolder();

    private:
        IniFile m_ini;
        IniFile m_defaults; // settings::defaultConfig(): a setting the file lacks has the template's value
        std::filesystem::path m_path;
        std::string m_serial;
        [[nodiscard]] std::string raw(std::string_view section, std::string_view key) const;
        void write(std::string_view section, std::string_view key, std::string_view value);
    };

    // ---- controls.ini: the Controls page's table --------------------------------------------------------------------

    // One action of a game's Controls table: the PS2 inputs it drives (its slots: [Pad1] keys, in the order the page
    // asks for them), their names for the hint, and whether it takes mouse buttons (not the stick and D-pad directions).
    struct ActionSpec
    {
        const char *label;                 // "TEAM COMBO"
        const char *name;                  // "Team combo", for the hint ("... you want for Team combo.")
        size_t slots;                      // 1 to 4
        std::array<const char *, 4> keys;  // [Pad1] keys: "Circle", "LUp", "Up", "L2"
        std::array<const char *, 4> names; // the slots' names for the hint: "up", "Timmy", "previous"; "" for one slot
        bool mouse;
    };

    // An action: its place in the game's ActionSpec table.
    using ActionId = size_t;

    enum class BindingKind
    {
        Keyboard,
        Mouse,      // a mouse button or a wheel direction
        Controller, // SDL-<n>/...
        Unknown,    // a line the runtime cannot read, or a chord ("a & b"): shown, kept, never changed by a rebind
    };

    struct Binding
    {
        std::string text;  // PCSX2's syntax, as in the file ("Keyboard/W", "SDL-0/FaceEast")
        std::string label; // a keycap's label ("W", "Space", "LMB", "Wheel Up") or a controller input's ("Cross", "L Stick Up")
        BindingKind kind = BindingKind::Unknown;
    };

    // What the PAD column draws for a controller binding: the game font's own symbol when it has one, else a dark pill
    // with a short label (the mockup's "L Stick", "L1", "Start").
    struct PadSymbol
    {
        char16_t glyph = 0; // U+0163 Cross, U+0164 Square, U+0165 Triangle, U+0166 Circle, U+0171 D-pad, U+0172 R2,
                            // U+0177 L2, U+0178 R1 (Rekord_16 has all eight; CCThatsAllFolks_18 the face buttons and
                            // the D-pad:); 0 = draw `pill`
        std::string pill;   // "L Stick", "R Stick", "L1", "Start", "Select", "L3", "R3", "D-Pad Up", ...
        char16_t optional = 0; // a symbol only some games' fonts have (U+017C Select): drawn where the font has it, else
                               // `pill`
    };

    struct ActionSlot
    {
        std::string padKey;           // the [Pad1] key: "Circle", "LUp", "Up", "L2"
        std::string name;             // for the hint: "up", "Timmy", "previous"; "" for a one-slot action
        std::vector<Binding> keys;    // keyboard and mouse bindings, file order
        std::vector<Binding> pad;     // controller bindings, file order
    };

    struct ActionRow
    {
        ActionId id = 0;
        std::string label;              // "TEAM COMBO"
        std::string name;               // "Team combo", for the hint ("... you want for Team combo.")
        std::vector<ActionSlot> slots;  // 1, 2 or 4
        bool mouseAllowed = true;       // false for the direction actions
        std::vector<std::string> keyCaps;      // the KEYS column as the mockup draws it: a one-slot action's keys then
                                               // its mouse bindings; a multi-slot action's last key of each slot (W A S
                                               // D; 1 2 3 4 rather than the arrows) and first full set of mouse
                                               // bindings (a wheel up/down pair is one "Wheel")
        std::vector<PadSymbol> padSymbols;     // the PAD column: one stick or the D-pad as one symbol, else each slot's
        bool isDefault = true;                 // every slot as the runtime's defaults
    };

    struct RebindResult
    {
        bool ok = false;
        std::string reason;                // when not ok: one line for the hint box
        std::vector<std::string> tookFrom; // [Pad1] keys that lost the binding (moved) or swapped with this slot
        std::vector<ActionId> affected;    // the table's actions among them
    };

    class Controls
    {
    public:
        // controls.ini in the game's data folder (settings::loadControls has already written it when it was missing);
        // `actions` the game's table (kept: a static table).
        bool load(const std::filesystem::path &path, std::span<const ActionSpec> actions);
        bool save();          // atomic; false when it cannot be written
        size_t apply() const; // settings::reapplyControls of the current text
        [[nodiscard]] bool changed() const;
        [[nodiscard]] const IniFile &ini() const { return m_ini; }

        [[nodiscard]] std::vector<ActionRow> rows() const; // the table's order (the page's left column, then right)
        [[nodiscard]] ActionRow row(ActionId id) const;
        // `binding` from keyBinding / mouseButtonBinding / wheelBinding / PadInput's capture. See the header comment.
        RebindResult rebind(ActionId id, size_t slot, std::string_view binding);
        void restoreDefault(ActionId id);
        void restoreAllDefaults(); // every action of the table (other [Pad1] lines and the layers stay)
        [[nodiscard]] int padDevice() const; // player 1's controller: the SDL-<n> most of [Pad1]'s bindings name (0)

    private:
        IniFile m_ini;
        std::filesystem::path m_path;
        std::span<const ActionSpec> m_actions;
        [[nodiscard]] const ActionSpec *spec(ActionId id) const;
    };

    // ---- Keyboard, mouse and controller bindings --------------------------------------------------------------------

    // "Keyboard/W" for a raylib key code (KEY_W), "" for a key the runtime's bindings cannot name.
    [[nodiscard]] std::string keyBinding(int raylibKey);
    // "Pointer-0/LeftButton" for a raylib mouse button (MOUSE_BUTTON_LEFT ...; SIDE / EXTRA are Button4 / Button5).
    [[nodiscard]] std::string mouseButtonBinding(int raylibButton);
    // The wheel moved by (dx, dy) (raylib GetMouseWheelMoveV, +y = up): "Pointer-0/WheelY+" ...; "" for no movement.
    [[nodiscard]] std::string wheelBinding(float dx, float dy);
    // A binding's keycap / pill label ("W", "Esc", "LMB", "Wheel Down", "Cross", "L Stick Up", "Shift+J" for a chord);
    // an unreadable binding's own text.
    [[nodiscard]] std::string bindingLabel(std::string_view binding);
    [[nodiscard]] BindingKind bindingKind(std::string_view binding);
    // The PAD column's symbol of a controller binding.
    [[nodiscard]] PadSymbol padSymbol(std::string_view binding);
    // Why the Controls page does not take this binding ("" = it does): Escape, F1-F9, F11, Guide, chords, unreadable.
    [[nodiscard]] std::string rejectReason(std::string_view binding);
}
