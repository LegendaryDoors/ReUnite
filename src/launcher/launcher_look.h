// ReUnite, GPL-3.0. A game's look for the launcher's pages (launcher.h): what it draws from the game's disc and how
// each page is laid out and drawn. The launcher (launcher.cpp) keeps everything else, the same for every game: the
// pages' rows, the selection, the input, the settings and rebinding, which hint and which prompts show. Each frame it
// hands the look a PageView of the page and gets back where the mouse can point (Hot). A game's look lives in its own
// folder (games/<game>/src/launcher_look.cpp) and draws with launcher_draw.h's Painter.
#pragma once

#include "launcher/disc_art.h"
#include "launcher/launcher_draw.h"
#include "launcher/launcher_settings.h"

#include "raylib.h"

#include <memory>
#include <span>
#include <string>
#include <vector>

namespace reunite::launcher
{
    enum class PageId
    {
        FirstRun, // no usable disc image yet: choose one (no game art)
        Play,     // PLAY, the game's settings, CONTROLS, PICTURE, QUIT
        Controls, // the action table, then the game's settings under it
        Picture,  // kPictureSettings
        Pack      // HD TEXTURES: installing a texture pack (games with packs only)
    };

    // Where the mouse can point on a page (design px).
    enum class HotKind
    {
        Row,   // select it; a click activates
        Prev,  // a setting's "<" side
        Next,  // its ">" side
        Prompt // a key hint
    };

    enum class PromptAct
    {
        Play,
        Change,
        Quit,
        Rebind,
        Default,
        Back,
        Cancel,
        Choose,
        Pack,   // PLAY's HD TEXTURES row: the HD TEXTURES page
        Select, // the HD TEXTURES page's selected row
        Ok
    };

    struct Hot
    {
        Rectangle area{}; // design px
        HotKind kind = HotKind::Row;
        int index = 0; // the row, or the PromptAct
        int key = -1;  // a prompt's key (CHANGE: 0 = <, 1 = >)
    };

    // A key hint under a window: what it does and its keys ("CHANGE", "<" ">").
    struct Prompt
    {
        std::string label;
        std::vector<std::string> keys;
        PromptAct act = PromptAct::Back;
    };

    // A row of the PLAY, PICTURE or HD TEXTURES page, or a setting under the Controls table.
    struct PageRow
    {
        std::string label;                   // an action's ("PLAY", "CONTROLS"); a setting's is setting->label
        const SettingRow *setting = nullptr; // a setting: its label, value and choices
        bool none = false;                   // HD TEXTURES without a pack: "NONE", nothing to change (Enter installs one)
    };

    // A line of the HD TEXTURES page.
    struct PackLine
    {
        enum class Tone
        {
            Plain, // what the page says
            Good,  // a pack's name, "HD TEXTURES is on."
            Soft   // sizes, a note
        };
        std::string text;
        Tone tone = Tone::Plain;
        bool fit = false; // a file name: shortened in the middle when the window is too narrow
    };

    // What a page shows. Row indices: PLAY's rows 0 (PLAY) .. rows.size() - 1 (QUIT); CONTROLS' actions 0 ..
    // actions.size() - 1 in two columns (the first (n + 1) / 2 on the left), then `rows` (its settings) from
    // actions.size(); PICTURE's and HD TEXTURES' rows from 0.
    struct PageView
    {
        PageId page = PageId::FirstRun;
        int selected = 0;
        std::vector<PageRow> rows;
        std::span<const ActionRow> actions; // CONTROLS
        bool capturing = false;             // CONTROLS: a rebind waits for its key or button
        std::string hint;                   // the hint box's line; "" = none (PLAY shows one only for a note)
        std::vector<Prompt> prompts;        // the key hints, left to right
        std::string game;                   // the game and its serial: "Nicktoons Unite! (USA, SLUS-21284)"
        std::string version;                // "ReUnite 0.1.0"
        std::string error;                  // FIRST RUN: why the last image could not be used
        // HD TEXTURES: the window's lines, the install's progress bar and its caption.
        std::vector<PackLine> lines;
        bool bar = false;
        double fraction = 0.0;
        std::string caption;
    };

    class Look
    {
    public:
        virtual ~Look() = default;

        // Once the window is open (shaders, Windows' fonts).
        virtual void init() = 0;
        // What it draws from the game's disc: DiscArt::load reads it (also the check that the disc is the game's).
        [[nodiscard]] virtual const ArtList &art() const = 0;
        // The textures of that art (replacing a disc's art chosen before); false when a piece is missing.
        virtual bool useArt(const DiscArt &art) = 0;
        [[nodiscard]] virtual bool hasArt() const = 0;
        // Every texture, font and shader (before the runtime takes the window over).
        virtual void unload() = 0;
        // The page into a width x height target at time t (s; the snapshots are t = 3), the target bound and cleared,
        // premultiplied blending on. Where the mouse can point goes into `hots` (empty on entry), in design px: where
        // they overlap, the last added wins.
        virtual void draw(const PageView &page, int width, int height, double t, std::vector<Hot> &hots) = 0;
        // The design picture's place in the target of the last draw (the mouse in design px).
        [[nodiscard]] virtual const ui::View &view() const = 0;
    };

    namespace ui
    {
        // The pieces every look shares.

        // The first-run page (no game art yet: ReUnite's purple, Segoe UI, the game's accent), the mockups'
        // first_run(): the page's text names page.game; its prompts are page.prompts.
        struct FirstRunStyle
        {
            Color accent; // "DISC IMAGE.", the first step's disc
            Color button; // CHOOSE .ISO
            Color ink;    // the text on them
        };
        void firstRunPage(Painter &paint, const PageView &page, const FirstRunStyle &style, std::vector<Hot> &hots);

        // The prompts' places (Painter::prompts() or a look's own) as hots: each item, and each key of CHANGE.
        void promptHots(const std::vector<PromptPlace> &places, const std::vector<Prompt> &prompts, std::vector<Hot> &hots);
    }
}
