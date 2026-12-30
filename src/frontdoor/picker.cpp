// ReUnite, GPL-3.0. See picker.h. The picker's layout is tools/launcher/mockup.py
// picker_page("A") (with placeholder() and unite_logo()), in its 1920x1080 px, drawn with the launcher's painter
// (launcher_draw.h: it scales them); the window, the input and the tests follow src/launcher/launcher.cpp.
#include "frontdoor/picker.h"

#include "frontdoor/game_process.h"
#include "frontdoor/unite_logo.h"
#include "launcher/file_dialog.h"
#include "launcher/launcher_draw.h"
#include "launcher/pad_input.h"
#include "version.h"

#include "raylib.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace reunite::frontdoor
{
    namespace
    {
        using launcher::ui::Anchor;
        using launcher::ui::GameFont;
        using launcher::ui::kDesignH;
        using launcher::ui::kDesignW;
        using launcher::ui::kS;
        using launcher::ui::kTabW;
        using launcher::ui::pyRound;
        using launcher::ui::UiFont;

        // mockup.py picker_page("A").
        constexpr double kTileW = 380.0, kGap = 46.0;   // a game's slot and the space between two
        constexpr double kTop = 330.0, kBottom = 640.0; // the slots' top and bottom
        constexpr double kTabTop = 70.0;                // the title tab's top corners
        constexpr double kHintTop = 790.0;              // the hint box's frame top (shown for a message only)
        constexpr double kKeysTop = 880.0;              // the prompts, without it
        constexpr int kLogoHeight = 400;                // unite_logo(400)
        constexpr Color kTitleColour{110, 235, 150, 255};
        constexpr Color kVersionColour{200, 180, 220, 255};
        // placeholder(): its colours, then the whole tile at 0.8 (tinted(ph, (255, 255, 255), 0.8): alpha 204).
        constexpr Color kPlaceholderTitle{200, 190, 215, 204};
        constexpr Color kPlaceholderSoon{170, 150, 190, 204};
        // The disc pages and the plain picker: the launcher's first-run page (launcher_look.cpp), ReUnite's green.
        constexpr Color kUiWhite{255, 255, 255, 255};
        constexpr Color kUiSoft{225, 215, 235, 255};
        constexpr Color kUiDim{170, 150, 190, 255};
        constexpr Color kUiGreen{120, 235, 70, 255};
        constexpr Color kUiError{255, 160, 175, 255};
        // Whole colours: a see-through fill would show its outline's colour.
        constexpr Color kUiTile{46, 12, 66, 255};
        constexpr Color kUiTileLit{92, 36, 120, 255};
        constexpr Color kUiTileRim{98, 62, 118, 255};
        constexpr double kLeft = 184.0;                          // the disc pages' left edge
        constexpr double kButtonTop = 690.0, kButtonBottom = 780.0;
        // Each game's own colours on its disc page, so that the next page does not look like the one before.
        struct PageColours
        {
            Color accent, ink;  // the game's name and the chosen button; the text on that button
            Color top, bottom;  // the background's gradient
            Color button;       // the other button
        };
        constexpr PageColours kPages[kGames.size()] = {
            {{120, 235, 70, 255}, {24, 52, 10, 255}, {70, 14, 96, 255}, {30, 6, 46, 255}, {66, 24, 88, 255}},
            {{255, 160, 50, 255}, {70, 30, 0, 255}, {120, 34, 26, 255}, {48, 10, 14, 255}, {112, 44, 38, 255}},
            {{110, 205, 255, 255}, {8, 40, 66, 255}, {28, 58, 112, 255}, {10, 20, 48, 255}, {36, 66, 116, 255}},
            {{255, 222, 70, 255}, {70, 52, 0, 255}, {16, 92, 96, 255}, {4, 34, 42, 255}, {22, 92, 98, 255}}};
        // What moves (seconds): a disc taken is shown for a moment, then the next page slides in; the picker fades in.
        constexpr double kReadySeconds = 1.7, kReadyPop = 0.35, kSlideSeconds = 0.5, kFadeSeconds = 0.35;

        Color mix(Color a, Color b, double t)
        {
            const auto channel = [t](unsigned char x, unsigned char y) { return static_cast<unsigned char>(std::lround(x + (y - x) * t)); };
            return {channel(a.r, b.r), channel(a.g, b.g), channel(a.b, b.b), channel(a.a, b.a)};
        }

        double easeInOut(double t)
        {
            return t < 0.5 ? 4.0 * t * t * t : 1.0 - std::pow(-2.0 * t + 2.0, 3.0) / 2.0;
        }

        // Past its end a little, then back (a pop).
        double easeOutBack(double t)
        {
            const double u = t - 1.0;
            return 1.0 + 2.70158 * u * u * u + 1.70158 * u * u;
        }

        // The title in one line.
        std::string lineTitle(size_t slot)
        {
            std::string title = kGames[slot].title;
            std::replace(title.begin(), title.end(), '|', ' ');
            return title;
        }

        const char *env(const char *name)
        {
            const char *value = std::getenv(name);
            return value && *value ? value : nullptr;
        }

        std::filesystem::path pathFromUtf8(std::string_view text)
        {
            return std::filesystem::path(std::u8string(text.begin(), text.end()));
        }

        std::string pathText(const std::filesystem::path &path)
        {
            const std::u8string text = path.u8string();
            return std::string(text.begin(), text.end());
        }

        std::string trim(std::string_view text)
        {
            const size_t begin = text.find_first_not_of(" \t");
            const size_t end = text.find_last_not_of(" \t");
            return begin == std::string_view::npos ? std::string() : std::string(text.substr(begin, end - begin + 1u));
        }

        std::vector<std::string> split(std::string_view text, char separator)
        {
            std::vector<std::string> parts;
            std::stringstream stream{std::string(text)};
            for (std::string part; std::getline(stream, part, separator);)
                parts.push_back(part);
            return parts;
        }

        std::vector<std::pair<int, int>> sizesFromEnvironment()
        {
            std::vector<std::pair<int, int>> sizes;
            if (const char *list = env("REUNITE_FRONTDOOR_SIZES"))
                for (const std::string &item : split(list, ','))
                {
                    int w = 0, h = 0;
                    if (std::sscanf(item.c_str(), "%dx%d", &w, &h) == 2 && w >= 64 && h >= 64 && w <= 8192 && h <= 8192)
                        sizes.emplace_back(w, h);
                }
            if (sizes.empty())
                sizes.emplace_back(1920, 1080);
            return sizes;
        }

        struct ScriptEvent
        {
            double at = 0.0;
            std::string command;
            std::string argument;
        };

        std::vector<ScriptEvent> parseScript(const char *text)
        {
            std::vector<ScriptEvent> events;
            for (const std::string &raw : split(text ? text : "", '|'))
            {
                const std::string item = trim(raw);
                if (item.empty())
                    continue;
                ScriptEvent event;
                const size_t first = item.find(' ');
                event.at = std::atof(item.substr(0u, first).c_str());
                const std::string rest = first == std::string::npos ? std::string() : trim(item.substr(first + 1u));
                const size_t second = rest.find(' ');
                event.command = rest.substr(0u, second);
                event.argument = second == std::string::npos ? std::string() : trim(rest.substr(second + 1u));
                events.push_back(std::move(event));
            }
            std::stable_sort(events.begin(), events.end(), [](const ScriptEvent &a, const ScriptEvent &b) { return a.at < b.at; });
            return events;
        }

        struct Input
        {
            bool left = false, right = false, confirm = false, back = false;
            bool mouseMoved = false, click = false;
            std::string shot;
            std::vector<std::filesystem::path> drops; // files dropped on the window
            bool close = false;
        };

        // The logo at one size on screen (lit or not, at one scale of the view).
        struct LogoTexture
        {
            int width = 0;
            int height = 0;
            Texture2D texture{};
        };

        // A slot's logo: unite_logo(400), or another game's logo at the same height: premultiplied.
        struct SlotLogo
        {
            std::vector<float> rgba;
            int width = 0;
            std::vector<LogoTexture> textures;
        };

        class Picker
        {
        public:
            Picker(const launcher::DiscArt &art, const Slots &games, const PickerOptions &options, const Actions &actions)
                : m_art(art), m_games(games), m_options(options), m_actions(actions)
            {
            }

            PickerResult run();

        private:
            const launcher::DiscArt &m_art;
            const Slots &m_games;
            PickerOptions m_options;
            const Actions &m_actions;
            launcher::ui::Painter m_paint;
            launcher::PadInput m_pad;

            std::array<SlotLogo, kGames.size()> m_logos;

            // For the log.
            std::string hintOf(size_t slot) const
            {
                return std::string(kGames[slot].name) + (m_games[slot].playable    ? ": your disc is ready."
                                                         : m_games[slot].installed ? ": select it to choose your disc."
                                                                                   : ": its program is not in this folder.");
            }

            // The disc page shown: a game's, asked for in turn (m_ask) or from the picker.
            enum class Button
            {
                Choose,
                Skip // BACK when the page was opened from the picker
            };
            bool m_onDisc = false;
            bool m_fromPicker = false;
            size_t m_disc = 0u;        // the game whose disc is asked for
            std::vector<size_t> m_ask; // the games still to ask for, the one shown first
            std::array<bool, kGames.size()> m_skipped{};
            Button m_button = Button::Choose;
            Rectangle m_buttons[2]{}; // design px, for the mouse
            std::string m_message;    // why the last image cannot be used

            // Between two pages (input waits; a key or a click goes on at once).
            enum class Phase
            {
                Still,
                Ready, // the games whose disc was just taken (m_ready)
                Slide, // to the disc page of m_disc, from the one of m_slideFrom or from the Ready page
                Fade   // the page now shown (the picker, or a disc page opened from it) comes up
            };
            Phase m_phase = Phase::Still;
            double m_phaseStart = 0.0;
            std::vector<size_t> m_ready;
            size_t m_slideFrom = 0u;
            bool m_slideFromReady = false;
            std::vector<std::filesystem::path> m_drops; // dropped meanwhile

            int m_selected = 0;
            std::array<Rectangle, kGames.size()> m_slots{}; // design px, for the mouse
            Vector2 m_mouse{-1.0f, -1.0f};                   // design px
            Vector2 m_lastDeviceMouse{-1.0f, -1.0f};
            bool m_pointerHand = false;

            bool m_test = false;
            bool m_snapshot = false;
            std::filesystem::path m_shotDir;
            std::vector<std::pair<int, int>> m_sizes;
            std::vector<ScriptEvent> m_script;
            size_t m_nextEvent = 0u;
            double m_start0 = 0.0;
            double m_lastEventAt = 0.0;

            RenderTexture2D m_target{};
            bool m_done = false;
            PickerResult m_result = PickerResult::Closed;

            bool openWindow();
            bool prepare();
            void showWindow();
            void finish();

            void gather(Input &in);
            void scripted(Input &in);
            void update(const Input &in);
            int slotAt(Vector2 design) const;
            void select(int game);
            void play();
            void updateDisc(const Input &in);
            void askNext();
            void askFor(size_t slot);
            void chooseDisc();
            void takeDiscs(const std::vector<std::filesystem::path> &files);
            int takeDisc(const std::filesystem::path &file);
            int nextToAsk() const;
            void begin(Phase phase);
            void nextPage(bool fromReady);
            void advance(const Input &in);
            bool prepareSlot(size_t slot);

            void render(int width, int height, double t);
            void draw();
            void drawPlaceholder(const Game &game, const char *below, double cx);
            void drawDisc();
            void drawPageBackground(const PageColours &colours);
            void drawSteps(int current);
            void drawDiscPage(size_t slot, double dx, bool live);
            void drawReady(double dx, double pop);
            void drawPlain();
            void drawKeys(const std::vector<launcher::ui::PromptItem> &items, double x, double y);
            void drawLogo(size_t slot, double cx, double cy, bool lit, double size = 1.0, double zoom = 1.0);
            // What choosing a game does, under it.
            const char *actionOf(size_t slot) const
            {
                return m_games[slot].playable ? "PLAY" : m_games[slot].installed ? "SELECT DISC" : "NOT INSTALLED";
            }
            void present();
            bool writeTarget(const std::filesystem::path &file);
            void runSnapshots();
        };

        // ---- The window -----------------------------------------------------------------------------------------------

        // Hidden until everything it draws is ready, so a disc whose art cannot be drawn shows nothing; in a test it
        // stays hidden and never takes the focus.
        // raylib's warnings and errors on stderr. A callback also keeps raylib's TraceLog from exiting the program on a
        // fatal error (a window or OpenGL context that cannot be made): InitWindow then returns and the front door
        // starts the game's program itself.
        void traceToStderr(int level, const char *text, va_list args)
        {
            if (level < LOG_WARNING)
                return;
            std::fputs("[raylib] ", stderr);
            std::vfprintf(stderr, text, args);
            std::fputc('\n', stderr);
        }

        bool Picker::openWindow()
        {
            SetTraceLogLevel(LOG_WARNING);
            SetTraceLogCallback(traceToStderr);
            unsigned flags = FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIDDEN;
            flags |= m_test ? FLAG_WINDOW_UNFOCUSED : FLAG_VSYNC_HINT;
            SetConfigFlags(flags);
            InitWindow(640, 480, "ReUnite");
            return IsWindowReady();
        }

        // The launcher's window at start (Launcher::sizeWindow, ps2_host_display::openWindow): a 16:9 window two thirds of
        // the monitor's height, centred; then maximized and / or borderless fullscreen as Nicktoons Unite!'s window
        // starts. Raylib's borderless switch makes the window topmost; that is taken off again as the runtime does.
        void Picker::showWindow()
        {
            const int monitor = GetCurrentMonitor();
            const int mw = GetMonitorWidth(monitor), mh = GetMonitorHeight(monitor);
            if (mw > 0 && mh > 0)
            {
                int h = mh * 2 / 3, w = h * 16 / 9;
                if (w > mw * 9 / 10)
                {
                    w = mw * 9 / 10;
                    h = w * 9 / 16;
                }
                const Vector2 at = GetMonitorPosition(monitor);
                SetWindowSize(w, h);
                SetWindowPosition(static_cast<int>(at.x) + (mw - w) / 2, static_cast<int>(at.y) + (mh - h) / 2);
            }
            ClearWindowState(FLAG_WINDOW_HIDDEN);
            if (m_options.startMaximized)
                MaximizeWindow();
            if (m_options.startFullscreen)
            {
                ToggleBorderlessWindowed();
                if (IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE) && IsWindowState(FLAG_WINDOW_TOPMOST))
                    ClearWindowState(FLAG_WINDOW_TOPMOST);
            }
        }

        // The painter, and what the discs known so far give.
        bool Picker::prepare()
        {
            m_paint.init();
            for (size_t slot = 0; slot < kGames.size(); ++slot)
                if (m_games[slot].playable)
                    prepareSlot(slot);
            return true;
        }

        // The logo of a game whose disc is known; with Nicktoons Unite!'s (slot 0) the picker's own art. False when its disc
        // lacks something: the slot then shows its title (and the picker stays plain).
        bool Picker::prepareSlot(size_t slot)
        {
            LogoImage unite;
            if (slot == 0u)
            {
                const launcher::Image *splash = m_art.picture("bkg_Splash_NTU_NTSC_ENG");
                if (!m_paint.loadArt(m_art) || !m_paint.hasPieces() || !splash)
                {
                    std::fprintf(stderr, "[frontdoor] the disc's menu art could not be loaded: the plain picker\n");
                    return false;
                }
                unite = cutUniteLogo(*splash);
            }
            const LogoImage &cut = slot == 0u ? unite : m_games[slot].logo;
            if (cut.width <= 0 || cut.height <= 0)
            {
                std::fprintf(stderr, "[frontdoor] %s: no logo\n", kGames[slot].name);
                return false;
            }
            // unite_logo(400): k = height / sp.height; sp.resize((round(sp.width * k), height), Image.LANCZOS). A
            // logo shown narrower than its texels is made that narrow in the same resize.
            const double k = static_cast<double>(kLogoHeight) / cut.height;
            m_logos[slot].width = static_cast<int>(pyRound(cut.width * cut.widthScale * k));
            m_logos[slot].rgba =
                launcher::ui::resize(cut.rgba, cut.width, cut.height, m_logos[slot].width, kLogoHeight, launcher::ui::Resample::Lanczos);
            return true;
        }

        void Picker::finish()
        {
            m_pad.close();
            for (SlotLogo &slot : m_logos)
            {
                for (LogoTexture &logo : slot.textures)
                    if (logo.texture.id != 0u)
                        UnloadTexture(logo.texture);
                slot.textures.clear();
            }
            if (m_target.id != 0u)
                UnloadRenderTexture(m_target);
            m_target = RenderTexture2D{};
            m_paint.unload();
            CloseWindow();
        }

        PickerResult Picker::run()
        {
            m_test = pickerTestMode();
            m_snapshot = env("REUNITE_FRONTDOOR_SNAPSHOT") != nullptr && env("REUNITE_FRONTDOOR_SCRIPT") == nullptr;
            if (const char *dir = env("REUNITE_FRONTDOOR_SNAPSHOT"))
                m_shotDir = pathFromUtf8(dir);
            m_sizes = sizesFromEnvironment();
            m_script = parseScript(env("REUNITE_FRONTDOOR_SCRIPT"));

            if (!openWindow())
            {
                std::fprintf(stderr, "[frontdoor] no window\n");
                return PickerResult::Unavailable;
            }
            if (!prepare())
            {
                finish();
                return PickerResult::Unavailable;
            }
            std::fprintf(stderr, "[frontdoor] picker shown%s\n", m_test ? " (test mode)" : "");
            if (m_snapshot)
            {
                runSnapshots();
                finish();
                return PickerResult::Closed;
            }
            SetExitKey(KEY_NULL); // Escape quits through update(), the close button through WindowShouldClose()
            SetTargetFPS(60);
            if (!m_test)
            {
                showWindow();
                if (!m_pad.open())
                    std::fprintf(stderr, "[frontdoor] no controller input (SDL3 unavailable)\n");
            }
            m_start0 = GetTime();
            m_ask = m_options.ask;
            if (m_options.chosen < kGames.size() && m_games[m_options.chosen].playable)
                m_selected = static_cast<int>(m_options.chosen);
            askNext();
            while (!m_done)
            {
                Input in;
                gather(in);
                if (WindowShouldClose() || in.close)
                {
                    std::fprintf(stderr, "[frontdoor] closed\n");
                    m_result = PickerResult::Closed;
                    break;
                }
                update(in);
                if (m_done)
                    break;
                const int w = m_test ? m_sizes.front().first : GetRenderWidth();
                const int h = m_test ? m_sizes.front().second : GetRenderHeight();
                if (w > 0 && h > 0)
                    render(w, h, 3.0 + (GetTime() - m_start0));
                if (!in.shot.empty() && m_target.id != 0u)
                    writeTarget(m_shotDir / (in.shot + ".png"));
                present();
            }
            finish();
            return m_result;
        }

        // ---- Input ----------------------------------------------------------------------------------------------------

        void Picker::gather(Input &in)
        {
            // The mouse in design px (render px over window px for a high-DPI window).
            if (!m_test && GetScreenWidth() > 0 && GetScreenHeight() > 0 && !IsWindowState(FLAG_WINDOW_MINIMIZED))
            {
                Vector2 device = GetMousePosition();
                device.x *= static_cast<float>(GetRenderWidth()) / static_cast<float>(GetScreenWidth());
                device.y *= static_cast<float>(GetRenderHeight()) / static_cast<float>(GetScreenHeight());
                if (device.x != m_lastDeviceMouse.x || device.y != m_lastDeviceMouse.y)
                {
                    in.mouseMoved = m_lastDeviceMouse.x >= 0.0f; // not the first sample
                    m_lastDeviceMouse = device;
                    m_mouse = m_paint.view().toDesign(device);
                }
            }
            if (!m_test)
            {
                const auto pressed = [](int key) { return IsKeyPressed(key) || IsKeyPressedRepeat(key); };
                in.left = pressed(KEY_LEFT) || pressed(KEY_A);
                in.right = pressed(KEY_RIGHT) || pressed(KEY_D);
                in.confirm = IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || IsKeyPressed(KEY_SPACE);
                in.back = IsKeyPressed(KEY_ESCAPE);
                in.click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
                if (IsFileDropped())
                {
                    const FilePathList files = LoadDroppedFiles();
                    for (unsigned i = 0; i < files.count; ++i)
                        in.drops.push_back(pathFromUtf8(files.paths[i]));
                    UnloadDroppedFiles(files);
                }
            }
            if (m_pad.isOpen())
            {
                const launcher::PadFrame pad = m_pad.poll();
                in.left |= pad.left;
                in.right |= pad.right;
                in.confirm |= pad.confirm;
            }
            scripted(in);
        }

        // REUNITE_FRONTDOOR_SCRIPT: one event per frame, in time order.
        void Picker::scripted(Input &in)
        {
            const double now = GetTime() - m_start0;
            if (m_nextEvent >= m_script.size())
            {
                if (!m_script.empty() && now - m_lastEventAt > 30.0)
                {
                    std::fprintf(stderr, "[frontdoor] script: 30 s after its last event, quitting\n");
                    in.close = true;
                }
                return;
            }
            const ScriptEvent &event = m_script[m_nextEvent];
            if (now < event.at)
                return;
            ++m_nextEvent;
            m_lastEventAt = now;
            std::fprintf(stderr, "[frontdoor] script %.2f s: %s %s\n", now, event.command.c_str(), event.argument.c_str());
            const std::string &c = event.command;
            float x = -1.0f, y = -1.0f;
            const bool point = std::sscanf(event.argument.c_str(), "%f %f", &x, &y) == 2;
            if (point && (c == "mouse" || c == "click"))
            {
                m_mouse = {x, y};
                in.mouseMoved = true;
            }
            if (c == "left")
                in.left = true;
            else if (c == "right")
                in.right = true;
            else if (c == "enter")
                in.confirm = true;
            else if (c == "esc")
                in.back = true;
            else if (c == "click")
                in.click = true;
            else if (c == "drop")
                in.drops.push_back(pathFromUtf8(event.argument));
            else if (c == "shot")
                in.shot = event.argument.empty() ? "shot" : event.argument;
            else if (c == "close")
                in.close = true;
            else if (c != "mouse")
                std::fprintf(stderr, "[frontdoor] script: unknown command %s\n", c.c_str());
        }

        int Picker::slotAt(Vector2 design) const
        {
            if (design.x < 0.0f)
                return -1;
            for (size_t i = 0; i < m_slots.size(); ++i)
                if (CheckCollisionPointRec(design, m_slots[i]))
                    return static_cast<int>(i);
            return -1;
        }

        void Picker::select(int game)
        {
            if (game == m_selected)
                return;
            m_selected = game;
            m_message.clear();
            std::fprintf(stderr, "[frontdoor] chosen: %s\n", hintOf(static_cast<size_t>(game)).c_str());
        }

        // ---- The discs --------------------------------------------------------------------------------------------------

        // The next game to ask for, or the picker when there is none left.
        void Picker::askNext()
        {
            while (!m_ask.empty() && m_games[m_ask.front()].playable)
                m_ask.erase(m_ask.begin());
            if (!m_ask.empty())
            {
                m_fromPicker = false;
                m_message.clear();
                askFor(m_ask.front());
                return;
            }
            // The picker starts on the game asked for (an image given to ReUnite.exe), else the first with its disc.
            if (m_onDisc)
            {
                m_message.clear();
                m_selected = m_options.chosen < kGames.size() ? static_cast<int>(m_options.chosen) : 0;
                for (size_t slot = kGames.size(); slot-- > 0u && !m_games[static_cast<size_t>(m_options.chosen)].playable;)
                    if (m_games[slot].playable)
                        m_selected = static_cast<int>(slot);
            }
            m_onDisc = false;
        }

        void Picker::askFor(size_t slot)
        {
            m_onDisc = true;
            m_disc = slot;
            m_button = Button::Choose;
            std::fprintf(stderr, "[frontdoor] asking for the disc of %s\n", kGames[slot].name);
        }

        void Picker::chooseDisc()
        {
            if (m_test)
            {
                std::fprintf(stderr, "[frontdoor] CHOOSE .ISO: no file dialog in a test (drop a file instead)\n");
                return;
            }
            const std::filesystem::path chosen = launcher::chooseDiscImage(GetWindowHandle(), kGames[m_disc].disc);
            if (!chosen.empty())
                takeDiscs({chosen});
        }

        // The images chosen or dropped; the games they gave are shown for a moment.
        void Picker::takeDiscs(const std::vector<std::filesystem::path> &files)
        {
            m_ready.clear();
            for (const std::filesystem::path &file : files)
                if (const int slot = takeDisc(file); slot >= 0 && std::find(m_ready.begin(), m_ready.end(), static_cast<size_t>(slot)) == m_ready.end())
                    m_ready.push_back(static_cast<size_t>(slot));
            if (m_ready.empty())
                return;
            m_message.clear();
            if (!m_onDisc || m_fromPicker)
                m_selected = static_cast<int>(m_ready.back());
            begin(Phase::Ready);
        }

        // An image goes to the game whose page is shown, else to the game it is of: its slot, or -1 (m_message says why).
        int Picker::takeDisc(const std::filesystem::path &file)
        {
            std::string reason;
            std::vector<size_t> order;
            if (m_onDisc)
                order.push_back(m_disc);
            for (size_t slot = 0; slot < kGames.size(); ++slot)
                if (m_games[slot].installed && (!m_onDisc || slot != m_disc))
                    order.push_back(slot);
            for (const size_t slot : order)
            {
                std::string error;
                if (m_actions.useDisc(slot, file, error))
                {
                    prepareSlot(slot);
                    m_skipped[slot] = false;
                    return static_cast<int>(slot);
                }
                if (reason.empty())
                    reason = error;
            }
            m_message = m_onDisc ? pathText(file.filename()) + " can't be used: " + reason + "."
                                 : pathText(file.filename()) + " is not the disc of one of these games.";
            std::fprintf(stderr, "[frontdoor] %s\n", m_message.c_str());
            return -1;
        }

        // The next game that will be asked for, or -1.
        int Picker::nextToAsk() const
        {
            if (!m_fromPicker)
                for (const size_t slot : m_ask)
                    if (!m_games[slot].playable)
                        return static_cast<int>(slot);
            return -1;
        }

        void Picker::begin(Phase phase)
        {
            m_phase = phase;
            m_phaseStart = GetTime();
            if (m_pointerHand)
                SetMouseCursor(MOUSE_CURSOR_DEFAULT);
            m_pointerHand = false;
        }

        // On from a disc page: the next game's slides in, or the picker comes up.
        void Picker::nextPage(bool fromReady)
        {
            m_slideFrom = m_disc;
            m_slideFromReady = fromReady;
            if (!m_onDisc)
                begin(Phase::Fade); // a disc dropped on the picker
            else if (m_fromPicker)
            {
                m_onDisc = !m_games[m_disc].playable; // another game's disc was given on this page: it stays
                begin(m_onDisc ? Phase::Slide : Phase::Fade);
            }
            else
            {
                askNext();
                begin(m_onDisc ? Phase::Slide : Phase::Fade);
            }
        }

        void Picker::advance(const Input &in)
        {
            const double at = GetTime() - m_phaseStart;
            switch (m_phase)
            {
            case Phase::Ready:
                if (at >= kReadySeconds || (at > kReadyPop && (in.confirm || in.click || in.right)))
                    nextPage(true);
                break;
            case Phase::Slide:
                if (at >= kSlideSeconds)
                    m_phase = Phase::Still;
                break;
            case Phase::Fade:
                if (at >= kFadeSeconds)
                    m_phase = Phase::Still;
                break;
            case Phase::Still:
                break;
            }
        }

        void Picker::updateDisc(const Input &in)
        {
            int hover = -1;
            for (int i = 0; i < 2; ++i)
                if (m_mouse.x >= 0.0f && CheckCollisionPointRec(m_mouse, m_buttons[i]))
                    hover = i;
            const bool hand = !m_test && hover >= 0;
            if (hand != m_pointerHand)
            {
                SetMouseCursor(hand ? MOUSE_CURSOR_POINTING_HAND : MOUSE_CURSOR_DEFAULT);
                m_pointerHand = hand;
            }
            if (hover >= 0 && (in.mouseMoved || in.click))
                m_button = static_cast<Button>(hover);
            if (in.left)
                m_button = Button::Choose;
            if (in.right)
                m_button = Button::Skip;
            if (in.click ? hover >= 0 : in.confirm)
            {
                if (m_button == Button::Choose)
                {
                    chooseDisc();
                    return;
                }
                m_message.clear();
                if (m_fromPicker)
                {
                    m_onDisc = false;
                    begin(Phase::Fade);
                    return;
                }
                std::fprintf(stderr, "[frontdoor] SKIP: %s\n", kGames[m_disc].name);
                m_skipped[m_disc] = true;
                m_actions.skipDisc(m_disc);
                if (!m_ask.empty())
                    m_ask.erase(m_ask.begin());
                nextPage(false);
            }
            else if (in.back)
            {
                m_message.clear();
                if (m_fromPicker)
                {
                    m_onDisc = false;
                    begin(Phase::Fade);
                    return;
                }
                std::fprintf(stderr, "[frontdoor] QUIT\n");
                m_result = PickerResult::Closed;
                m_done = true;
            }
        }

        void Picker::play()
        {
            const SlotGame &game = m_games[static_cast<size_t>(m_selected)];
            if (!game.playable)
            {
                if (!game.installed)
                {
                    std::fprintf(stderr, "[frontdoor] PLAY: its program is not here\n");
                    return;
                }
                m_message.clear();
                m_fromPicker = true;
                askFor(static_cast<size_t>(m_selected));
                begin(Phase::Fade);
                return;
            }
            std::string error;
            if (m_actions.start(static_cast<size_t>(m_selected), error))
            {
                m_result = PickerResult::Started;
                m_done = true;
                return;
            }
            if (m_test)
                std::fprintf(stderr, "[frontdoor] %s.\n", error.c_str());
            else
                showError(error + ".", GetWindowHandle());
        }

        void Picker::update(const Input &in)
        {
            m_drops.insert(m_drops.end(), in.drops.begin(), in.drops.end());
            if (m_phase != Phase::Still)
            {
                advance(in);
                return;
            }
            if (!m_drops.empty())
            {
                const std::vector<std::filesystem::path> files = std::move(m_drops);
                m_drops.clear();
                takeDiscs(files);
                return;
            }
            if (m_onDisc)
            {
                updateDisc(in);
                return;
            }
            const int hover = slotAt(m_mouse);
            // The hand over a game that can be played or given its disc: a click there does it.
            const bool hand = !m_test && hover >= 0 && m_games[static_cast<size_t>(hover)].installed;
            if (hand != m_pointerHand)
            {
                SetMouseCursor(hand ? MOUSE_CURSOR_POINTING_HAND : MOUSE_CURSOR_DEFAULT);
                m_pointerHand = hand;
            }
            if (hover >= 0 && (in.mouseMoved || in.click))
                select(hover);
            if (in.click && hover >= 0)
            {
                play();
                return; // a click elsewhere does nothing
            }
            const int count = static_cast<int>(kGames.size());
            if (in.left)
                select((m_selected + count - 1) % count);
            if (in.right)
                select((m_selected + 1) % count);
            if (in.confirm)
                play();
            else if (in.back)
            {
                std::fprintf(stderr, "[frontdoor] QUIT\n");
                m_result = PickerResult::Closed;
                m_done = true;
            }
        }

        // ---- Drawing --------------------------------------------------------------------------------------------------

        void Picker::render(int width, int height, double t)
        {
            if (m_target.id == 0u || m_target.texture.width != width || m_target.texture.height != height)
            {
                if (m_target.id != 0u)
                    UnloadRenderTexture(m_target);
                m_target = LoadRenderTexture(width, height);
                SetTextureFilter(m_target.texture, TEXTURE_FILTER_BILINEAR);
            }
            BeginTextureMode(m_target);
            ClearBackground(BLACK);
            BeginBlendMode(BLEND_ALPHA_PREMULTIPLY);
            m_paint.beginFrame(width, height, t);
            draw();
            if (m_phase == Phase::Fade)
            {
                // The page comes up out of the dark (premultiplied black: its alpha alone).
                const double left = 1.0 - std::clamp((GetTime() - m_phaseStart) / kFadeSeconds, 0.0, 1.0);
                DrawRectangle(0, 0, width, height, Color{0, 0, 0, static_cast<unsigned char>(std::lround(255.0 * left))});
            }
            EndBlendMode();
            EndTextureMode();
        }

        // The keys of a page and what they do, from the left (launcher_look.cpp firstRunPage()'s prompts).
        void Picker::drawKeys(const std::vector<launcher::ui::PromptItem> &items, double x, double y)
        {
            for (const launcher::ui::PromptItem &item : items)
            {
                for (const std::string &key : item.keys)
                    x += m_paint.keycap(x, y, key) + 12.0;
                x += std::trunc(m_paint.uiText(UiFont::Semibold, 38.0, item.label, x, y + 27.0, kUiWhite, Anchor::Left, true)) + 50.0;
            }
        }

        void Picker::drawPageBackground(const PageColours &colours)
        {
            DrawRectangleGradientV(0, 0, m_paint.view().width, m_paint.view().height, colours.top, colours.bottom);
        }

        // The games in turn, at the top right: the one asked for lit, the ones with their disc ticked off, the skipped ones faint.
        void Picker::drawSteps(int current)
        {
            double x = 1020.0;
            for (size_t slot = 0; slot < kGames.size(); ++slot, x += 250.0)
            {
                const bool on = static_cast<int>(slot) == current, ready = m_games[slot].playable;
                const Color rim = on || ready ? kUiWhite : Color{205, 195, 220, 255};
                m_paint.disc(x, 130.0, 36.0, on ? kPages[slot].accent : ready ? Color{60, 130, 60, 255} : Color{0, 0, 0, 0}, rim, 4.0);
                m_paint.uiText(UiFont::Black, 38.0, std::to_string(slot + 1u), x, 130.0, on ? kPages[slot].ink : rim, Anchor::Centre, true);
                m_paint.uiText(UiFont::Semibold, 24.0, kGames[slot].step, x, 192.0, rim, Anchor::Centre, true);
                const char *state = !m_games[slot].installed ? "not installed" : ready ? "ready" : m_skipped[slot] ? "skipped" : "";
                m_paint.uiText(UiFont::Regular, 22.0, state, x, 224.0, ready ? kUiGreen : rim, Anchor::Centre, true);
            }
        }

        // What a game's disc page asks, `dx` design px to the right of its place; `live`: its buttons take the mouse.
        void Picker::drawDiscPage(size_t slot, double dx, bool live)
        {
            const PageColours &colours = kPages[slot];
            const double left = kLeft + dx, room = kDesignW - 2.0 * kLeft;
            const auto fitted = [&](UiFont font, double em, const std::string &text)
            { return std::min(em, std::floor(em * room / std::max(1.0, m_paint.uiTextWidth(font, em, text)))); };
            m_paint.uiText(UiFont::Black, 60.0, "SELECT YOUR DISC FOR", left - 2.0, 345.0, kUiWhite);
            const std::string title = lineTitle(slot);
            m_paint.uiText(UiFont::Black, fitted(UiFont::Black, 104.0, title), title, left - 4.0, 415.0, colours.accent);
            m_paint.uiText(UiFont::Semibold, fitted(UiFont::Semibold, 40.0, kGames[slot].disc), kGames[slot].disc, left, 560.0, kUiWhite);
            m_paint.uiText(UiFont::Semibold, 30.0, "Choose your own copy as an .iso file, or drop it on this window.", left, 622.0, kUiSoft);
            const auto button = [&](int index, double from, double to, const char *label)
            {
                const bool on = static_cast<int>(m_button) == index;
                m_paint.roundedRect(from + dx, kButtonTop, to + dx, kButtonBottom, 45.0, on ? colours.accent : colours.button, on ? kUiWhite : kUiSoft, 4.0);
                m_paint.uiText(UiFont::Black, 40.0, label, (from + to) / 2.0 + dx, (kButtonTop + kButtonBottom) / 2.0, on ? colours.ink : kUiWhite,
                               Anchor::Centre, true);
                if (live)
                    m_buttons[index] = launcher::ui::area(from, kButtonTop, to - from, kButtonBottom - kButtonTop);
            };
            button(0, kLeft, 664.0, "CHOOSE .ISO");
            button(1, 700.0, 1000.0, m_fromPicker ? "BACK" : "SKIP");
            if (!m_message.empty())
                m_paint.uiText(UiFont::Semibold, fitted(UiFont::Semibold, 28.0, m_message), m_message, left, 812.0, kUiError);
            else if (!m_fromPicker)
                m_paint.uiText(UiFont::Regular, 28.0, "Don't have this game? Skip it: you can add it later from the list of games.", left, 812.0, kUiSoft);
            drawKeys({{"SELECT", {"Enter"}}, {"CHOOSE", {"<", ">"}}, {m_fromPicker ? "BACK" : "QUIT", {"Esc"}}}, left, 895.0);
        }

        // The games whose disc was just taken: a tick, their logos, and what comes next. `pop`: 0 to 1 as they appear.
        void Picker::drawReady(double dx, double pop)
        {
            const double cx = kDesignW / 2.0 + dx, grow = std::max(0.02, easeOutBack(std::clamp(pop, 0.0, 1.0)));
            const launcher::ui::View &v = m_paint.view();
            m_paint.disc(cx, 330.0, 62.0 * grow, Color{70, 190, 70, 255}, kUiWhite, 5.0);
            const auto at = [&](double x, double y) { return Vector2{static_cast<float>(v.X(cx + x * grow)), static_cast<float>(v.Y(330.0 + y * grow))}; };
            const float thick = static_cast<float>(13.0 * grow * v.k);
            const Vector2 tick[3] = {at(-28.0, 2.0), at(-8.0, 23.0), at(30.0, -20.0)};
            DrawLineEx(tick[0], tick[1], thick, kUiWhite);
            DrawLineEx(tick[1], tick[2], thick, kUiWhite);
            for (const Vector2 &point : tick)
                DrawCircleV(point, thick / 2.0f, kUiWhite);
            const double step = kTileW + kGap, count = static_cast<double>(m_ready.size());
            for (size_t i = 0; i < m_ready.size(); ++i)
            {
                const double x = cx + (static_cast<double>(i) - (count - 1.0) / 2.0) * step;
                if (m_logos[m_ready[i]].width > 0)
                    drawLogo(m_ready[i], x, 560.0, true, m_ready.size() == 1u ? 1.25 : 1.0, grow);
                else
                    m_paint.uiText(UiFont::Black, 44.0, kGames[m_ready[i]].step, x, 560.0, kUiWhite, Anchor::Centre, true);
            }
            m_paint.uiText(UiFont::Black, 60.0, m_ready.size() == 1u ? "YOUR DISC IS READY" : "YOUR DISCS ARE READY", cx, 800.0, kUiWhite, Anchor::Centre, true);
            if (const int next = nextToAsk(); next >= 0)
                m_paint.uiText(UiFont::Semibold, 40.0, "NEXT: " + lineTitle(static_cast<size_t>(next)), cx, 885.0, kPages[next].accent, Anchor::Centre, true);
            else if (m_onDisc && !m_fromPicker)
                m_paint.uiText(UiFont::Semibold, 40.0, "ALL SET: NOW CHOOSE A GAME", cx, 885.0, kUiGreen, Anchor::Centre, true);
        }

        // The disc pages and what moves between them.
        void Picker::drawDisc()
        {
            if (m_phase == Phase::Ready)
            {
                drawPageBackground(kPages[m_ready.front()]);
                drawSteps(-1);
                drawReady(0.0, (GetTime() - m_phaseStart) / kReadyPop);
            }
            else if (m_phase == Phase::Slide)
            {
                const double e = easeInOut(std::clamp((GetTime() - m_phaseStart) / kSlideSeconds, 0.0, 1.0));
                const PageColours &from = kPages[m_slideFromReady ? m_ready.front() : m_slideFrom], &to = kPages[m_disc];
                PageColours between = to;
                between.top = mix(from.top, to.top, e);
                between.bottom = mix(from.bottom, to.bottom, e);
                drawPageBackground(between);
                drawSteps(static_cast<int>(m_disc));
                const double span = m_paint.view().width / m_paint.view().k;
                if (m_slideFromReady)
                    drawReady(-span * e, 1.0);
                else
                    drawDiscPage(m_slideFrom, -span * e, false);
                drawDiscPage(m_disc, span * (1.0 - e), false);
            }
            else
            {
                drawPageBackground(kPages[m_disc]);
                drawSteps(static_cast<int>(m_disc));
                drawDiscPage(m_disc, 0.0, true);
            }
            m_paint.uiText(UiFont::Regular, 24.0, "ReUnite is not affiliated with Nickelodeon, THQ or Blue Tongue.", kLeft, 990.0, Color{190, 180, 205, 255});
        }

        // The picker without Nicktoons Unite!'s art: the same places, in the disc pages' style.
        void Picker::drawPlain()
        {
            m_paint.firstRunBackground();
            const double tc = kDesignW / 2.0, cy = (kTop + kBottom) / 2.0;
            m_paint.uiText(UiFont::Black, 96.0, "ReUnite", tc, 150.0, kUiGreen, Anchor::Centre, true);
            const double xStart = (kDesignW - (kGames.size() * kTileW + (kGames.size() - 1u) * kGap)) / 2.0;
            for (size_t i = 0; i < kGames.size(); ++i)
            {
                const double cx = xStart + static_cast<double>(i) * (kTileW + kGap) + kTileW / 2.0;
                const bool lit = static_cast<int>(i) == m_selected;
                m_paint.roundedRect(cx - kTileW / 2.0, kTop - 30.0, cx + kTileW / 2.0, kBottom + 100.0, 28.0,
                                    lit ? kUiTileLit : kUiTile, lit ? kUiGreen : kUiTileRim, lit ? 4.0 : 2.0);
                if (m_logos[i].width > 0)
                    drawLogo(i, cx, cy, false);
                else
                {
                    const std::vector<std::string> lines = split(kGames[i].title, '|');
                    double y = cy - 26.0 * static_cast<double>(lines.size() - 1u);
                    for (const std::string &line : lines)
                    {
                        const double w = m_paint.uiTextWidth(UiFont::Black, 46.0, line);
                        m_paint.uiText(UiFont::Black, std::min(46.0, 46.0 * (kTileW - 50.0) / std::max(1.0, w)), line, cx, y, lit ? kUiWhite : kUiSoft,
                                       Anchor::Centre, true);
                        y += 52.0;
                    }
                }
                m_paint.uiText(UiFont::Black, 30.0, actionOf(i), cx, kBottom + 58.0, !m_games[i].installed ? kUiDim : lit ? kUiGreen : kUiSoft,
                               Anchor::Centre, true);
                m_slots[i] = launcher::ui::area(cx - kTileW / 2.0, kTop - 30.0, kTileW, kBottom + 130.0 - kTop);
            }
            if (!m_message.empty())
                m_paint.uiText(UiFont::Semibold, 34.0, m_message, tc, 810.0, kUiError, Anchor::Centre, true);
            drawKeys({{"PLAY", {"Enter"}}, {"CHOOSE", {"<", ">"}}, {"QUIT", {"Esc"}}}, 560.0, 865.0);
            const launcher::ui::View &v = m_paint.view();
            m_paint.uiText(UiFont::Regular, 24.0, std::string("ReUnite ") + kVersion, v.right() - 24.0, v.bottom() - 44.0, kVersionColour, Anchor::Right);
        }

        // mockup.py picker_page("A").
        void Picker::draw()
        {
            if (m_onDisc || m_phase == Phase::Ready)
            {
                drawDisc();
                return;
            }
            if (!m_paint.hasPieces())
            {
                drawPlain();
                return;
            }
            m_paint.clouds();
            const double tc = kDesignW / 2.0;
            m_paint.frame(tc - kTabW * kS / 2.0, kTabTop, tc + kTabW * kS / 2.0, kTabTop + 48.0 * kS);
            m_paint.text(GameFont::Folks28, "ReUnite", tc, kTabTop + 10.0 * kS, kTitleColour, 0.0, Anchor::Centre, 0.78);
            const double xStart = (kDesignW - (kGames.size() * kTileW + (kGames.size() - 1u) * kGap)) / 2.0;
            const double cy = (kTop + kBottom) / 2.0;
            for (size_t i = 0; i < kGames.size(); ++i)
            {
                const Game &game = kGames[i];
                const double cx = xStart + static_cast<double>(i) * (kTileW + kGap) + kTileW / 2.0;
                const bool lit = static_cast<int>(i) == m_selected;
                if (lit)
                {
                    // GLOW.resize((tile_w + 120, int((bottom - top) * 0.9))), at (int(cx - w / 2), int(cy - h / 2)), 0.8.
                    const double gw = kTileW + 120.0, gh = std::trunc((kBottom - kTop) * 0.9);
                    m_paint.glow(std::trunc(cx - gw / 2.0), std::trunc(cy - gh / 2.0), gw, gh, 0.8);
                }
                if (m_logos[i].width > 0)
                    drawLogo(i, cx, cy, lit);
                else
                    drawPlaceholder(game, m_games[i].installed ? "SELECT DISC" : "NOT INSTALLED", cx);
                // The zap and PLAY (or SELECT DISC) under the chosen game.
                if (lit && m_games[i].installed)
                    m_paint.selectedAction(cx, kBottom + 14.0 * kS, actionOf(i));
                // The slot and its PLAY label, for the mouse.
                m_slots[i] = launcher::ui::area(cx - kTileW / 2.0, kTop, kTileW, kBottom + 36.0 * kS - kTop);
            }
            const double keys = m_message.empty() ? kKeysTop : m_paint.hintBox(tc, kHintTop, m_message) + 10.0 * kS;
            m_paint.prompts({{"PLAY", {"Enter"}}, {"CHOOSE", {"<", ">"}}, {"QUIT", {"Esc"}}}, keys, tc);
            // The version at the target's bottom-right corner (mockup.py: W - 24, H - 40).
            const launcher::ui::View &v = m_paint.view();
            m_paint.text(GameFont::Rekord16, std::string("ReUnite ") + kVersion, v.right() - 24.0, v.bottom() - 40.0,
                         kVersionColour, 1.4, Anchor::Right);
        }

        // mockup.py placeholder(tile_w, bottom - top, name), tinted at 0.8, composited at (round(cx - w / 2), top): the
        // title in the menu font, stacked, fitted to the tile, and what it lacks (the mockup's COMING SOON), placed inside the
        // tile's own picture.
        void Picker::drawPlaceholder(const Game &game, const char *below, double cx)
        {
            const double w = kTileW, h = kBottom - kTop;
            const double left = pyRound(cx - w / 2.0);
            const std::vector<std::string> lines = split(game.title, '|');
            double scale = kS * 0.8;
            for (const std::string &line : lines)
                scale = std::min(scale, (w - 50.0) / std::max(1.0, m_paint.textWidth(GameFont::Folks28, line, 1.0)));
            const double lh = 30.0 * scale;
            double y = h / 2.0 - lh * static_cast<double>(lines.size()) / 2.0 - 8.0 * kS;
            for (const std::string &line : lines)
            {
                m_paint.textInPicture(left, kTop, GameFont::Folks28, line, w / 2.0, y, kPlaceholderTitle, scale, Anchor::Centre);
                y += lh;
            }
            m_paint.textInPicture(left, kTop, GameFont::Rekord16, below, w / 2.0, y + 8.0 * kS, kPlaceholderSoon, 1.5,
                                  Anchor::Centre);
        }

        // mockup.py picker_page(): unite_logo(400) resized to (tile_w - 20) wide, or to the slot's height when that is
        // less (a logo taller than wide), 0.92 of it when not chosen, with LANCZOS, centred on the slot. Resized from the
        // 400 px logo straight to its size on screen (the mockup's at 1920x1080), once per size.
        // `size`: another size than the slot's; `zoom`: that picture drawn smaller or larger for a moment.
        void Picker::drawLogo(size_t slot, double cx, double cy, bool lit, double size, double zoom)
        {
            SlotLogo &logo = m_logos[slot];
            const launcher::ui::View &v = m_paint.view();
            const double fit = std::min((kTileW - 20.0) / logo.width, (kBottom - kTop) / kLogoHeight);
            const double k = fit * (lit ? 1.0 : 0.92) * size;
            const double designW = pyRound(logo.width * k), designH = pyRound(kLogoHeight * k);
            const int w = std::max(1, static_cast<int>(pyRound(designW * v.k)));
            const int h = std::max(1, static_cast<int>(pyRound(designH * v.k)));
            auto found = std::find_if(logo.textures.begin(), logo.textures.end(),
                                      [&](const LogoTexture &t) { return t.width == w && t.height == h; });
            if (found == logo.textures.end())
            {
                if (logo.textures.size() >= 8u) // a window being resized: keep a few
                {
                    UnloadTexture(logo.textures.front().texture);
                    logo.textures.erase(logo.textures.begin());
                }
                const std::vector<float> pixels =
                    launcher::ui::resize(logo.rgba, logo.width, kLogoHeight, w, h, launcher::ui::Resample::Lanczos);
                logo.textures.push_back({w, h, launcher::ui::premultipliedTexture(pixels, w, h)});
                found = logo.textures.end() - 1;
            }
            const Rectangle source{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h)};
            const double tw = zoom == 1.0 ? w : w * zoom, th = zoom == 1.0 ? h : h * zoom;
            const Rectangle target{static_cast<float>(pyRound(v.X(cx) - tw / 2.0)), static_cast<float>(pyRound(v.Y(cy) - th / 2.0)),
                                   static_cast<float>(tw), static_cast<float>(th)};
            DrawTexturePro(found->texture, source, target, {0.0f, 0.0f}, 0.0f, WHITE);
        }

        void Picker::present()
        {
            BeginDrawing();
            ClearBackground(BLACK);
            const int w = GetRenderWidth(), h = GetRenderHeight();
            if (!m_test && m_target.id != 0u && w > 0 && h > 0)
            {
                const float tw = static_cast<float>(m_target.texture.width), th = static_cast<float>(m_target.texture.height);
                DrawTexturePro(m_target.texture, {0.0f, 0.0f, tw, -th}, {0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h)},
                               {0.0f, 0.0f}, 0.0f, WHITE);
            }
            EndDrawing();
        }

        bool Picker::writeTarget(const std::filesystem::path &file)
        {
            ::Image image = LoadImageFromTexture(m_target.texture);
            ImageFlipVertical(&image);
            std::error_code error;
            std::filesystem::create_directories(file.parent_path(), error);
            const bool ok = ExportImage(image, pathText(file).c_str());
            UnloadImage(image);
            std::fprintf(stderr, "[frontdoor] %s %s\n", ok ? "wrote" : "could not write", pathText(file).c_str());
            return ok;
        }

        void Picker::runSnapshots()
        {
            struct State
            {
                size_t game;
                bool disc;
                bool ready;
            };
            std::vector<State> states;
            for (const std::string &state : split(env("REUNITE_FRONTDOOR_STATES") ? env("REUNITE_FRONTDOOR_STATES") : "0,1,2,3", ','))
            {
                std::string text = trim(state);
                const bool disc = text.rfind("disc:", 0) == 0, ready = text.rfind("ready:", 0) == 0;
                if (disc || ready)
                    text.erase(0, text.find(':') + 1u);
                char *end = nullptr;
                const long game = std::strtol(text.c_str(), &end, 10);
                if (text.empty() || *end != '\0' || game < 0 || game >= static_cast<long>(kGames.size()))
                {
                    std::fprintf(stderr, "[frontdoor] snapshot %s: not a game (0..%zu)\n", text.c_str(), kGames.size() - 1u);
                    continue;
                }
                states.push_back({static_cast<size_t>(game), disc, ready});
            }
            for (const auto &[w, h] : m_sizes)
                for (const State &state : states)
                {
                    m_onDisc = state.disc;
                    m_disc = state.game;
                    m_ready = {state.game};
                    m_phase = state.ready ? Phase::Ready : Phase::Still;
                    m_phaseStart = GetTime() - kReadySeconds;
                    m_selected = static_cast<int>(state.game);
                    render(w, h, 3.0);
                    // A second frame: the first one made the keycaps' textures (measured before drawn).
                    render(w, h, 3.0);
                    writeTarget(m_shotDir / ((state.disc ? "disc_" : state.ready ? "ready_" : "picker_") + std::to_string(state.game) + "_" + std::to_string(w) + "x" +
                                             std::to_string(h) + ".png"));
                    present();
                }
        }
    }

    bool pickerTestMode()
    {
        return env("REUNITE_FRONTDOOR_SNAPSHOT") != nullptr || env("REUNITE_FRONTDOOR_SCRIPT") != nullptr;
    }

    PickerResult runPicker(const launcher::DiscArt &art, const Slots &slots, const PickerOptions &options, const Actions &actions)
    {
        Picker picker(art, slots, options, actions);
        return picker.run();
    }
}
