// ReUnite, GPL-3.0. See launcher.h. The pages' flow, the same for every game; each game's look (launcher_look.h) lays
// them out and draws them.
#include "launcher/launcher.h"

#include "launcher/disc_art.h"
#include "launcher/file_dialog.h"
#include "launcher/launcher_look.h"
#include "launcher/launcher_settings.h"
#include "launcher/pad_input.h"
#include "launcher/texture_pack.h"
#include "runtime/ps2_display_options.h"
#include "version.h"

#include "raylib.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace reunite::launcher
{
    namespace
    {
        const char *env(const char *name)
        {
            const char *value = std::getenv(name);
            return value && *value ? value : nullptr;
        }

        bool envOne(const char *name)
        {
            const char *value = env(name);
            return value && *value == '1';
        }

        std::string pathText(const std::filesystem::path &path)
        {
            const std::u8string text = path.u8string();
            return std::string(text.begin(), text.end());
        }

        std::filesystem::path pathFromUtf8(std::string_view text)
        {
            return std::filesystem::path(std::u8string(text.begin(), text.end()));
        }

        std::string trim(std::string_view text)
        {
            const size_t begin = text.find_first_not_of(" \t");
            const size_t end = text.find_last_not_of(" \t");
            return begin == std::string_view::npos ? std::string() : std::string(text.substr(begin, end - begin + 1u));
        }

        std::vector<std::pair<int, int>> sizesFromEnvironment()
        {
            std::vector<std::pair<int, int>> sizes;
            if (const char *list = env("REUNITE_LAUNCHER_SIZES"))
            {
                std::stringstream stream(list);
                std::string item;
                while (std::getline(stream, item, ','))
                {
                    int w = 0, h = 0;
                    if (std::sscanf(item.c_str(), "%dx%d", &w, &h) == 2 && w >= 64 && h >= 64 && w <= 8192 && h <= 8192)
                        sizes.emplace_back(w, h);
                }
            }
            if (sizes.empty())
                sizes.emplace_back(1920, 1080);
            return sizes;
        }

        // A setting whose variable is set outside config.ini: the file still changes, this run does not.
        std::string overriddenLine(const SettingRow &row)
        {
            return row.overriddenBy + " is set outside config.ini: this run uses it, not this setting.";
        }

        constexpr size_t kPages = 5u;

        // The PLAY page's rows: PLAY, the game's settings, then three actions (playRows()).
        constexpr int kPlay = 0;
        constexpr int kPlayFirstSetting = 1;

        // The HD TEXTURES page's steps and its rows' actions.
        enum class PackStep
        {
            Menu,          // choose a .zip or a folder (remove the installed pack)
            Checking,      // a chosen or dropped pack being looked through
            Confirm,       // what it holds: INSTALL or CANCEL
            Copying,       // the install, with its progress
            ConfirmRemove, // REMOVE or CANCEL
            Removing,
            Done,
            Problem // what went wrong, in m_packLines / m_packHint
        };
        enum class PackAct
        {
            ChooseZip,
            ChooseFolder,
            Remove,
            Back,
            Install,
            Cancel,
            RemoveNow,
            Ok,
            ChooseAgain
        };
        struct PackRow
        {
            const char *label;
            PackAct act;
        };
        using Tone = PackLine::Tone;

        struct Input
        {
            bool up = false, down = false, left = false, right = false;
            bool confirm = false, back = false, padBack = false, restore = false, fullscreen = false;
            bool cancel = false;       // Esc while capturing
            std::string binding;       // captured while capturing
            bool unnamedKey = false;   // a key pressed while capturing that the runtime cannot name
            bool mouseMoved = false, click = false, rightClick = false;
            std::optional<std::filesystem::path> dropped;
            std::string shot;
            bool close = false;
        };

        struct ScriptEvent
        {
            double at = 0.0;
            std::string command;
            std::string argument;
        };

        std::vector<ScriptEvent> parseScript(const char *text)
        {
            std::vector<ScriptEvent> events;
            std::stringstream stream(text ? text : "");
            std::string item;
            while (std::getline(stream, item, '|'))
            {
                item = trim(item);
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

        class Launcher
        {
        public:
            Launcher(const std::filesystem::path &dataDir, const std::filesystem::path &iso, const Game &game)
                : m_dataDir(dataDir), m_iso(iso), m_game(game), m_look(game.makeLook())
            {
            }

            Outcome run();

        private:
            std::filesystem::path m_dataDir; // the game's data folder (src/data_dir.h): config.ini, controls.ini
            std::filesystem::path m_iso;
            const Game &m_game;
            std::unique_ptr<Look> m_look;
            Config m_config;
            Controls m_controls;
            PadInput m_pad;
            DiscArt m_art;

            PageId m_page = PageId::FirstRun;
            std::array<int, kPages> m_selected{};
            int m_controlsColumn = 0;
            std::string m_message; // the hint box's line until the selection moves (a rebind's outcome, an error)
            std::string m_firstRunError;

            bool m_capturing = false;
            ActionId m_captureAction = 0;
            size_t m_captureSlot = 0u;
            size_t m_captureSlots = 0u;
            bool m_captureChanged = false;
            std::vector<std::string> m_captureNotes;

            std::vector<SettingRow> m_playRows, m_pictureRows, m_controlsRows;
            std::vector<ActionRow> m_actions;

            // The HD TEXTURES page.
            PackStep m_packStep = PackStep::Menu;
            std::filesystem::path m_packTarget; // pack::installFolder(): where the launcher installs a pack
            TexturePack m_packInUse;            // the pack the game would use
            pack::Contents m_packContents;      // what that pack holds
            bool m_packManaged = false;         // it is m_packTarget's: the launcher may replace or remove it
            std::unique_ptr<pack::Job> m_job;
            pack::Source m_packSource;          // the checked pack, waiting for INSTALL
            std::vector<PackLine> m_packLines;  // the Done and Problem steps' lines
            std::string m_packHint;             // and their hint
            int m_packChooser = 0;              // what CHOOSE AGAIN opens: 1 the .zip dialog, 2 the folder one, 0 the menu
            size_t m_packTexturesDone = 0u;     // the install's progress, read from the job each frame
            double m_packFraction = 0.0;

            std::vector<Hot> m_hots;
            Vector2 m_mouse{-1.0f, -1.0f}; // design px
            Vector2 m_lastDeviceMouse{-1.0f, -1.0f};
            bool m_pointerHand = false;

            bool m_test = false;
            bool m_snapshot = false;
            std::filesystem::path m_shotDir;
            std::vector<std::pair<int, int>> m_sizes;
            std::vector<ScriptEvent> m_script;
            size_t m_nextEvent = 0u;
            double m_start = 0.0;
            double m_lastEventAt = 0.0;

            RenderTexture2D m_target{};
            bool m_done = false;
            Outcome m_outcome;

            // ---- The game ----
            [[nodiscard]] std::string discLabel() const; // "Nicktoons Unite! (USA, SLUS-21284)"
            // PLAY's rows: PLAY, the settings, CONTROLS, PICTURE, QUIT.
            [[nodiscard]] int playRows() const { return kPlayFirstSetting + static_cast<int>(m_playRows.size()) + 3; }
            [[nodiscard]] int openControlsRow() const { return playRows() - 3; }
            [[nodiscard]] int openPictureRow() const { return playRows() - 2; }
            [[nodiscard]] int quitRow() const { return playRows() - 1; }
            // CONTROLS: the actions in two columns of columnRows() (the right one may have one fewer), then the settings.
            [[nodiscard]] int actionCount() const { return static_cast<int>(m_actions.size()); }
            [[nodiscard]] int columnRows() const { return (actionCount() + 1) / 2; }
            [[nodiscard]] std::optional<SettingId> controlsSetting(int row) const;

            // ---- Flow ----
            void refresh();
            bool loadDisc(const std::filesystem::path &path, std::string &error);
            void useDisc(const std::filesystem::path &path);
            void play();
            void quit();
            void finish();
            void sizeWindow();

            // ---- Input ----
            void gather(Input &in);
            void scripted(Input &in);
            void update(const Input &in);
            void updatePlay(const Input &in, const Hot *hover);
            void updateControls(const Input &in, const Hot *hover);
            void updatePicture(const Input &in, const Hot *hover);
            void updateFirstRun(const Input &in, const Hot *hover);
            void updateCapture(const Input &in);
            const Hot *hotAt(Vector2 design) const;
            bool onCancel(Vector2 design) const;
            void select(int row);
            void changeSetting(SettingId id, int direction); // -1, +1, 0 = cycle (Enter, a click on the label)
            void restoreSetting(SettingId id);
            void applyFullscreen();
            void toggleFullscreen();
            void beginCapture(int row);
            void chooseDisc();

            // ---- HD TEXTURES ----
            void refreshPack();
            void openPack();
            void choosePack(int chooser);
            void checkPack(const std::filesystem::path &path);
            void dropPack(const std::filesystem::path &path);
            void pollPack();
            void packProblem(const pack::Inspection &inspection);
            void updatePack(const Input &in, const Hot *hover);
            void activatePack(int row);
            void leavePack(); // Esc / BACK: one step back
            [[nodiscard]] std::vector<PackRow> packRows() const;
            [[nodiscard]] bool packBusy() const;
            [[nodiscard]] std::string playPackHint() const;

            // ---- Drawing ----
            void render(int width, int height, double t);
            [[nodiscard]] PageRow settingRow(const SettingRow &row) const;
            [[nodiscard]] PageView playView() const;
            [[nodiscard]] PageView controlsView() const;
            [[nodiscard]] PageView pictureView() const;
            [[nodiscard]] PageView firstRunView() const;
            [[nodiscard]] PageView packView() const;
            void present();
            bool writeTarget(const std::filesystem::path &file);
            void runSnapshots();
            bool setState(const std::string &state);

            std::string actionHint(const ActionRow &row) const;
            std::string captureHint() const;
            std::string tookFrom(const RebindResult &result, std::string_view binding) const;
        };

        // ---- The game ------------------------------------------------------------------------------------------------

        // The name with the serial inside its last brackets: "Nicktoons Unite! (USA)" -> "Nicktoons Unite! (USA, SLUS-21284)".
        std::string Launcher::discLabel() const
        {
            const std::string_view name = m_game.name;
            const size_t close = name.rfind(')');
            if (close == std::string_view::npos)
                return std::string(name) + " (" + m_game.disc.serial + ")";
            return std::string(name.substr(0u, close)) + ", " + m_game.disc.serial + std::string(name.substr(close));
        }

        std::optional<SettingId> Launcher::controlsSetting(int row) const
        {
            const int i = row - actionCount();
            if (i < 0 || static_cast<size_t>(i) >= m_controlsRows.size())
                return std::nullopt;
            return m_controlsRows[static_cast<size_t>(i)].id;
        }

        // ---- Flow ----------------------------------------------------------------------------------------------------

        void Launcher::refresh()
        {
            m_playRows = m_config.rows(m_game.playSettings);
            m_pictureRows = m_config.rows(kPictureSettings);
            m_controlsRows = m_config.rows(m_game.controlsSettings);
            m_actions = m_controls.rows();
        }

        // The disc's art: reading it is the check that the image is the game's and readable. Then PLAY.
        bool Launcher::loadDisc(const std::filesystem::path &path, std::string &error)
        {
            DiscArt art;
            if (!art.load(path, m_game.disc.bootElfName, discLabel(), m_look->art(), error))
            {
                std::fprintf(stderr, "[launcher] %s: %s\n", pathText(path).c_str(), error.c_str());
                return false;
            }
            if (!m_look->useArt(art))
            {
                error = "its menu art could not be loaded";
                return false;
            }
            m_art = std::move(art);
            m_iso = path;
            m_firstRunError.clear();
            m_message.clear();
            m_page = PageId::Play;
            m_selected[static_cast<size_t>(PageId::Play)] = kPlay;
            refresh();
            return true;
        }

        // The first-run page's choice or a file dropped on the window: remembered in config.ini ([Game] Iso).
        void Launcher::useDisc(const std::filesystem::path &path)
        {
            std::string error;
            if (!loadDisc(path, error))
            {
                m_firstRunError = "That file can't be used: " + error + ".";
                if (m_page != PageId::FirstRun)
                    m_message = m_firstRunError;
                return;
            }
            m_config.setIso(path);
            const bool saved = m_config.save();
            std::fprintf(stderr, "[launcher] disc image: %s (config.ini %s)\n", pathText(path).c_str(), saved ? "saved" : "NOT writable");
        }

        void Launcher::play()
        {
            // The disc the game starts with is remembered when config.ini names none yet (one given on the command line
            // or found in the game folder), so the game finds it again when started without it, and so does ReUnite.exe.
            // A disc the file already names is left as it is.
            if (!m_iso.empty() && m_config.iso().empty())
            {
                m_config.setIso(m_iso);
                std::fprintf(stderr, "[launcher] disc image remembered in config.ini: %s\n", pathText(m_iso).c_str());
            }
            const bool configChanged = m_config.changed(), controlsChanged = m_controls.changed();
            const size_t configVariables = m_config.apply();
            const bool configSaved = m_config.save();
            const size_t controlsVariables = m_controls.apply();
            const bool controlsSaved = m_controls.save();
            std::fprintf(stderr, "[launcher] PLAY: config.ini %s (%zu variables), controls.ini %s (%zu variables)\n",
                         !configChanged ? "unchanged" : configSaved ? "saved" : "NOT writable", configVariables,
                         !controlsChanged ? "unchanged" : controlsSaved ? "saved" : "NOT writable", controlsVariables);
            m_outcome.play = true;
            m_outcome.iso = m_iso;
            m_done = true;
        }

        // QUIT and the window's close button keep what was changed (the files are saved; nothing is exported: no game).
        void Launcher::quit()
        {
            const bool configChanged = m_config.changed(), controlsChanged = m_controls.changed();
            const bool configSaved = !configChanged || m_config.save();
            const bool controlsSaved = !controlsChanged || m_controls.save();
            std::fprintf(stderr, "[launcher] QUIT: config.ini %s, controls.ini %s\n",
                         !configChanged ? "unchanged" : configSaved ? "saved" : "NOT writable",
                         !controlsChanged ? "unchanged" : controlsSaved ? "saved" : "NOT writable");
            m_outcome.play = false;
            m_done = true;
        }

        // Leaves raylib as the runtime expects it: no launcher resource, the default cursor and blending (every frame
        // ends its blend mode), no frame cap (the runtime sets its own), the controllers closed so SDL tells the runtime
        // about them again.
        void Launcher::finish()
        {
            m_pad.close();
            if (m_target.id != 0u)
                UnloadRenderTexture(m_target);
            m_target = RenderTexture2D{};
            m_look->unload();
            SetMouseCursor(MOUSE_CURSOR_DEFAULT);
            ShowCursor();
            SetTargetFPS(0);
            if (m_outcome.play)
            {
                // A black window until the game's first picture, not the launcher's last frame.
                BeginDrawing();
                ClearBackground(BLACK);
                EndDrawing();
            }
            else
                CloseWindow();
        }

        // The runtime's window opens at 640x480, too small for the launcher's pages: a windowed start gets a 16:9 window
        // two thirds of the monitor's height, centred (the game then keeps it). Maximized, fullscreen and minimized
        // starts are left as they are.
        void Launcher::sizeWindow()
        {
            if (m_test || IsWindowState(FLAG_WINDOW_MINIMIZED) || IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE) ||
                IsWindowState(FLAG_WINDOW_MAXIMIZED) || IsWindowFullscreen())
                return;
            const int monitor = GetCurrentMonitor();
            const int mw = GetMonitorWidth(monitor), mh = GetMonitorHeight(monitor);
            if (mw <= 0 || mh <= 0)
                return;
            int h = mh * 2 / 3, w = h * 16 / 9;
            if (w > mw * 9 / 10)
            {
                w = mw * 9 / 10;
                h = w * 9 / 16;
            }
            if (w <= GetScreenWidth() && h <= GetScreenHeight())
                return;
            const Vector2 at = GetMonitorPosition(monitor);
            SetWindowSize(w, h);
            SetWindowPosition(static_cast<int>(at.x) + (mw - w) / 2, static_cast<int>(at.y) + (mh - h) / 2);
        }

        Outcome Launcher::run()
        {
            m_test = testMode();
            m_snapshot = env("REUNITE_LAUNCHER_SNAPSHOT") != nullptr && env("REUNITE_LAUNCHER_SCRIPT") == nullptr;
            if (const char *dir = env("REUNITE_LAUNCHER_SNAPSHOT"))
                m_shotDir = pathFromUtf8(dir);
            m_sizes = sizesFromEnvironment();
            m_script = parseScript(env("REUNITE_LAUNCHER_SCRIPT"));

            SetExitKey(KEY_NULL); // Esc is the pages' back key; the window's close button quits
            SetTargetFPS(60);
            m_look->init();
            m_config.load(m_dataDir / "config.ini", m_game.disc.serial);
            m_controls.load(m_dataDir / "controls.ini", m_game.actions);
            m_packTarget = pack::installFolder(m_dataDir, m_game.disc.serial);
            refresh();
            refreshPack();
            if (!m_iso.empty())
            {
                // The disc main() found (command line, config.ini, REUNITE_ISO, the game folder); PLAY writes it into
                // config.ini when the file names none.
                std::string error;
                if (!loadDisc(m_iso, error))
                    m_firstRunError = pathText(m_iso.filename()) + " can't be used: " + error + ".";
            }
            std::fprintf(stderr, "[launcher] shown%s: %s\n", m_test ? " (test mode)" : "",
                         m_page == PageId::FirstRun ? "first run (no usable disc image)" : "PLAY");

            if (m_snapshot)
            {
                runSnapshots();
                m_outcome.play = false;
                finish();
                return m_outcome;
            }
            sizeWindow();
            if (!m_pad.open())
                std::fprintf(stderr, "[launcher] no controller input (SDL3 unavailable)\n");
            m_start = GetTime();
            while (!m_done)
            {
                Input in;
                gather(in);
                if (WindowShouldClose() || in.close)
                {
                    quit();
                    break;
                }
                update(in);
                if (m_done)
                    break;
                const bool offscreen = m_test && (IsWindowState(FLAG_WINDOW_MINIMIZED) || GetRenderWidth() <= 0);
                const int w = offscreen ? m_sizes.front().first : GetRenderWidth();
                const int h = offscreen ? m_sizes.front().second : GetRenderHeight();
                if (w > 0 && h > 0)
                    render(w, h, 3.0 + (GetTime() - m_start));
                if (!in.shot.empty() && m_target.id != 0u)
                    writeTarget(m_shotDir / (in.shot + ".png"));
                present();
            }
            finish();
            return m_outcome;
        }

        // ---- Input ---------------------------------------------------------------------------------------------------

        bool Launcher::onCancel(Vector2 design) const
        {
            const Hot *hot = design.x >= 0.0f ? hotAt(design) : nullptr;
            return hot && hot->kind == HotKind::Prompt && static_cast<PromptAct>(hot->index) == PromptAct::Cancel;
        }

        void Launcher::gather(Input &in)
        {
            // The mouse in design px (render px over window px for a high-DPI window).
            if (GetScreenWidth() > 0 && GetScreenHeight() > 0 && !IsWindowState(FLAG_WINDOW_MINIMIZED))
            {
                Vector2 device = GetMousePosition();
                device.x *= static_cast<float>(GetRenderWidth()) / static_cast<float>(GetScreenWidth());
                device.y *= static_cast<float>(GetRenderHeight()) / static_cast<float>(GetScreenHeight());
                if (device.x != m_lastDeviceMouse.x || device.y != m_lastDeviceMouse.y)
                {
                    in.mouseMoved = m_lastDeviceMouse.x >= 0.0f; // not the first sample
                    m_lastDeviceMouse = device;
                    m_mouse = m_look->view().toDesign(device);
                }
            }
            const auto pressed = [](int key) { return IsKeyPressed(key) || IsKeyPressedRepeat(key); };
            if (m_capturing)
            {
                // Whatever is pressed next: a key, a mouse button or the wheel (the controller's below); a click on
                // CANCEL cancels.
                for (int key = GetKeyPressed(); key != 0; key = GetKeyPressed())
                {
                    if (key == KEY_ESCAPE)
                    {
                        in.cancel = true;
                        break;
                    }
                    in.binding = keyBinding(key);
                    in.unnamedKey = in.binding.empty();
                    break;
                }
                for (int button = MOUSE_BUTTON_LEFT; button <= MOUSE_BUTTON_BACK && in.binding.empty() && !in.cancel; ++button)
                    if (IsMouseButtonPressed(button))
                    {
                        if (button == MOUSE_BUTTON_LEFT && onCancel(m_mouse))
                            in.cancel = true;
                        else
                            in.binding = mouseButtonBinding(button);
                    }
                const Vector2 wheel = GetMouseWheelMoveV();
                if (in.binding.empty() && !in.cancel && (wheel.x != 0.0f || wheel.y != 0.0f))
                    in.binding = wheelBinding(wheel.x, wheel.y);
            }
            else
            {
                in.up = pressed(KEY_UP);
                in.down = pressed(KEY_DOWN);
                in.left = pressed(KEY_LEFT);
                in.right = pressed(KEY_RIGHT);
                in.confirm = IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || IsKeyPressed(KEY_SPACE);
                in.back = IsKeyPressed(KEY_ESCAPE);
                in.restore = IsKeyPressed(KEY_BACKSPACE);
                in.fullscreen = IsKeyPressed(KEY_F11);
                in.click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
                in.rightClick = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
            }
            if (IsFileDropped())
            {
                const FilePathList files = LoadDroppedFiles();
                if (files.count > 0u)
                    in.dropped = pathFromUtf8(files.paths[0]);
                UnloadDroppedFiles(files);
            }
            if (m_pad.isOpen())
            {
                const PadFrame pad = m_pad.poll();
                if (m_capturing)
                {
                    if (in.binding.empty() && !in.cancel && !pad.captured.empty())
                        in.binding = pad.captured;
                }
                else
                {
                    in.up |= pad.up;
                    in.down |= pad.down;
                    in.left |= pad.left;
                    in.right |= pad.right;
                    in.confirm |= pad.confirm;
                    in.padBack |= pad.back;
                    in.restore |= pad.restore;
                }
            }
            scripted(in);
        }

        // REUNITE_LAUNCHER_SCRIPT: one event per frame, in time order.
        void Launcher::scripted(Input &in)
        {
            const double now = GetTime() - m_start;
            if (m_nextEvent >= m_script.size())
            {
                if (!m_script.empty() && now - m_lastEventAt > 30.0)
                {
                    std::fprintf(stderr, "[launcher] script: 30 s after its last event, quitting\n");
                    in.close = true;
                }
                return;
            }
            const ScriptEvent &event = m_script[m_nextEvent];
            if (now < event.at)
                return;
            ++m_nextEvent;
            m_lastEventAt = now;
            std::fprintf(stderr, "[launcher] script %.2f s: %s %s\n", now, event.command.c_str(), event.argument.c_str());
            const std::string &c = event.command;
            float x = -1.0f, y = -1.0f;
            const bool point = std::sscanf(event.argument.c_str(), "%f %f", &x, &y) == 2;
            if (point && (c == "mouse" || c == "click" || c == "rclick"))
            {
                m_mouse = {x, y};
                in.mouseMoved = true;
            }
            if (c == "up")
                in.up = true;
            else if (c == "down")
                in.down = true;
            else if (c == "left")
                in.left = true;
            else if (c == "right")
                in.right = true;
            else if (c == "enter")
                in.confirm = true;
            else if (c == "esc")
                (m_capturing ? in.cancel : in.back) = true;
            else if (c == "backspace")
                in.restore = true;
            else if (c == "f11")
                in.fullscreen = true;
            else if (c == "padback")
                in.padBack = true;
            else if (c == "bind")
                in.binding = event.argument;
            else if (c == "click" && m_capturing)
            {
                if (onCancel(m_mouse))
                    in.cancel = true;
                else
                    in.binding = mouseButtonBinding(MOUSE_BUTTON_LEFT);
            }
            else if (c == "click")
                in.click = true;
            else if (c == "rclick" && m_capturing)
                in.binding = mouseButtonBinding(MOUSE_BUTTON_RIGHT);
            else if (c == "rclick")
                in.rightClick = true;
            else if (c == "wheel")
            {
                if (m_capturing)
                    in.binding = wheelBinding(0.0f, static_cast<float>(std::atof(event.argument.c_str())));
            }
            else if (c == "drop")
                in.dropped = pathFromUtf8(event.argument);
            else if (c == "shot")
                in.shot = event.argument.empty() ? "shot" : event.argument;
            else if (c == "close")
                in.close = true;
            else if (c != "mouse")
                std::fprintf(stderr, "[launcher] script: unknown command %s\n", c.c_str());
        }

        const Hot *Launcher::hotAt(Vector2 p) const
        {
            // The last added wins: a setting's < and > sides lie over its row.
            for (auto it = m_hots.rbegin(); it != m_hots.rend(); ++it)
                if (CheckCollisionPointRec(p, it->area))
                    return &*it;
            return nullptr;
        }

        void Launcher::select(int row)
        {
            int &selected = m_selected[static_cast<size_t>(m_page)];
            if (selected != row)
                m_message.clear();
            selected = row;
            if (m_page == PageId::Controls && row < actionCount())
                m_controlsColumn = row / columnRows();
        }

        void Launcher::changeSetting(SettingId id, int direction)
        {
            if (id == SettingId::HdTextures && !m_packInUse.installed)
                return; // NONE: no pack to turn on or off (the setting stays on for the pack the page installs)
            const SettingRow before = m_config.row(id);
            if (direction != 0)
                m_config.step(id, direction);
            else if (before.current < 0)
                m_config.step(id, +1);
            else
                m_config.select(id, (before.current + 1) % static_cast<int>(before.choices.size()));
            const SettingRow after = m_config.row(id);
            if (after.currentLabel != before.currentLabel)
                std::fprintf(stderr, "[launcher] %s: %s\n", after.label.c_str(), after.currentLabel.c_str());
            refresh();
            if (id == SettingId::Fullscreen)
                applyFullscreen();
        }

        void Launcher::restoreSetting(SettingId id)
        {
            if (id == SettingId::HdTextures && !m_packInUse.installed)
                return;
            m_config.restoreDefault(id);
            const SettingRow after = m_config.row(id);
            std::fprintf(stderr, "[launcher] %s: %s (default)\n", after.label.c_str(), after.currentLabel.c_str());
            refresh();
            if (id == SettingId::Fullscreen)
                applyFullscreen();
        }

        // FULLSCREEN applies at once (F11's switch); never in a test, which would bring the window to the front.
        void Launcher::applyFullscreen()
        {
            const SettingRow row = m_config.row(SettingId::Fullscreen);
            const bool want = row.current >= 0 && row.choices[static_cast<size_t>(row.current)].value == "1";
            if (want == IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE))
                return;
            if (m_test)
                std::fprintf(stderr, "[launcher] fullscreen %s (not switched in a test)\n", want ? "on" : "off");
            else
                ps2_host_display::toggleBorderless();
        }

        void Launcher::toggleFullscreen()
        {
            if (m_test)
                std::fprintf(stderr, "[launcher] F11 (not switched in a test)\n");
            else
                ps2_host_display::toggleBorderless();
        }

        void Launcher::chooseDisc()
        {
            if (m_test)
            {
                std::fprintf(stderr, "[launcher] CHOOSE .ISO: no file dialog in a test (drop a file instead)\n");
                return;
            }
            const std::filesystem::path chosen = chooseDiscImage(GetWindowHandle(), m_game.name);
            if (!chosen.empty())
                useDisc(chosen);
        }

        // ---- HD TEXTURES ---------------------------------------------------------------------------------------------

        // The pack the game would use (Config::texturePack: the runtime's lookup), what it holds, and whether it is the
        // one in the launcher's own folder.
        void Launcher::refreshPack()
        {
            m_packInUse = m_config.texturePack();
            m_packContents = m_packInUse.installed ? pack::survey(m_packInUse.folder) : pack::Contents{};
            std::error_code error;
            m_packManaged = m_packInUse.installed && std::filesystem::equivalent(m_packInUse.folder, m_packTarget, error);
        }

        void Launcher::openPack()
        {
            refreshPack();
            m_page = PageId::Pack;
            m_packStep = PackStep::Menu;
            m_selected[static_cast<size_t>(PageId::Pack)] = 0;
            m_message.clear();
        }

        bool Launcher::packBusy() const
        {
            return m_job && !m_job->finished();
        }

        // 1: a .zip file, 2: a folder (Windows' Open dialog; none in a test, where packs are dropped).
        void Launcher::choosePack(int chooser)
        {
            m_packChooser = chooser;
            if (m_test)
            {
                std::fprintf(stderr, "[launcher] %s: no file dialog in a test (drop a pack instead)\n",
                             chooser == 1 ? "CHOOSE A .ZIP FILE" : "CHOOSE A FOLDER");
                return;
            }
            const std::filesystem::path chosen =
                chooser == 1 ? chooseTexturePackZip(GetWindowHandle()) : chooseTexturePackFolder(GetWindowHandle());
            if (!chosen.empty())
                checkPack(chosen);
        }

        void Launcher::checkPack(const std::filesystem::path &path)
        {
            std::fprintf(stderr, "[launcher] HD pack: checking %s\n", pathText(path).c_str());
            if (!m_job)
                m_job = std::make_unique<pack::Job>();
            m_job->inspect(path, m_packTarget);
            refreshPack();
            m_page = PageId::Pack;
            m_packStep = PackStep::Checking;
            m_selected[static_cast<size_t>(PageId::Pack)] = 0;
            m_message.clear();
        }

        // A folder or archive dropped on the window, on any page but the first-run one (no disc yet: no game art).
        void Launcher::dropPack(const std::filesystem::path &path)
        {
            if (m_page == PageId::FirstRun)
            {
                m_firstRunError = "That looks like an HD texture pack. Choose your disc image first, then install it.";
                return;
            }
            if (packBusy() || m_capturing)
            {
                std::fprintf(stderr, "[launcher] HD pack: %s dropped while busy, ignored\n", pathText(path).c_str());
                return;
            }
            m_packChooser = 0;
            checkPack(path);
        }

        void Launcher::packProblem(const pack::Inspection &inspection)
        {
            const std::string &d = inspection.detail;
            std::string title, hint;
            switch (inspection.problem)
            {
            case pack::Problem::Missing:
                title = "That file or folder isn't there any more.";
                break;
            case pack::Problem::SevenZip:
                title = "ReUnite can't open .7z files.";
                hint = "Extract the .7z file first, then choose the folder it made.";
                break;
            case pack::Problem::OtherArchive:
                title = "ReUnite can't open " + d + " files.";
                hint = "Extract the file first, then choose the folder it made.";
                break;
            case pack::Problem::Unreadable:
                title = "That .zip file can't be read.";
                hint = "It may be damaged or not fully downloaded. Download it again, or extract it and choose the folder.";
                break;
            case pack::Problem::OtherGame:
                title = "That pack is for another game (" + d + ").";
                hint = std::string(m_game.name) + " is " + m_game.disc.serial + ". Choose a pack made for it.";
                break;
            case pack::Problem::AlreadyInstalled:
                title = "That pack is already installed.";
                break;
            case pack::Problem::NotAPack:
            case pack::Problem::None:
                title = "That isn't an HD texture pack.";
                hint = "A pack has a folder named replacements with PCSX2 texture files in it. Choose the .zip file or the "
                       "folder that holds it.";
                break;
            }
            m_packLines = {{title}};
            m_packHint = hint;
            m_packStep = PackStep::Problem;
            m_selected[static_cast<size_t>(PageId::Pack)] = 0;
        }

        // Each frame: the running job's progress, and a finished one's outcome.
        void Launcher::pollPack()
        {
            if (!m_job)
                return;
            if (m_packStep == PackStep::Copying)
            {
                const uint64_t total = m_packSource.contents.bytes;
                m_packTexturesDone = m_job->texturesDone();
                m_packFraction = total ? static_cast<double>(m_job->bytesDone()) / static_cast<double>(total) : 0.0;
            }
            const bool waiting = m_packStep == PackStep::Checking || m_packStep == PackStep::Copying || m_packStep == PackStep::Removing;
            if (!waiting || !m_job->finished())
                return;
            m_job->wait();
            int &selected = m_selected[static_cast<size_t>(PageId::Pack)];
            selected = 0;
            const pack::Job::Outcome outcome = m_job->outcome();
            if (outcome == pack::Job::Outcome::Cancelled)
            {
                std::fprintf(stderr, "[launcher] HD pack: %s cancelled after %.1f s\n",
                             m_job->kind() == pack::Job::Kind::Install ? "installing" : "checking", m_job->seconds());
                m_packStep = PackStep::Menu;
                m_message = m_job->kind() == pack::Job::Kind::Install
                                ? (m_packInUse.installed ? "Nothing was installed. The pack you had is still there." : "Nothing was installed.")
                                : std::string();
                return;
            }
            switch (m_job->kind())
            {
            case pack::Job::Kind::Inspect:
            {
                const pack::Inspection &result = m_job->inspection();
                const pack::Source &s = result.source;
                std::fprintf(stderr, "[launcher] HD pack: %s: %s, %zu textures in %zu files, %llu bytes (%s%s), %.2f s\n",
                             pathText(s.path).c_str(), result.problem == pack::Problem::None ? "a pack" : "not usable",
                             s.contents.textures, s.contents.files, static_cast<unsigned long long>(s.contents.bytes),
                             s.zip ? "zip entries " : "", s.zip ? s.prefix.c_str() : pathText(s.replacements).c_str(),
                             m_job->seconds());
                if (outcome != pack::Job::Outcome::Done || result.problem != pack::Problem::None)
                {
                    packProblem(result);
                    return;
                }
                m_packSource = s;
                m_packStep = PackStep::Confirm;
                return;
            }
            case pack::Job::Kind::Install:
                if (outcome != pack::Job::Outcome::Done)
                {
                    std::fprintf(stderr, "[launcher] HD pack: installing failed: %s\n", m_job->error().c_str());
                    m_packLines = {{"The pack could not be installed."}};
                    m_packHint = m_job->error();
                    m_packStep = PackStep::Problem;
                    return;
                }
                m_config.usePackInDataFolder();
                {
                    const bool saved = m_config.save();
                    refresh();
                    refreshPack();
                    std::fprintf(stderr, "[launcher] HD pack installed in %s: %zu textures, %llu bytes in %.1f s (config.ini %s)\n",
                                 pathText(m_packTarget).c_str(), m_packContents.textures,
                                 static_cast<unsigned long long>(m_packContents.bytes), m_job->seconds(), saved ? "saved" : "NOT writable");
                }
                m_packLines = {{"HD texture pack installed: " + pack::countText(m_packContents.textures) + " textures."},
                               {"HD TEXTURES is on.", Tone::Good}};
                if (!m_packManaged) // PS2X_PCSX2_TEXTURE_DIR in the environment still points the game elsewhere
                    m_packLines[1] = {"A pack set outside config.ini is used first.", Tone::Soft};
                m_packHint.clear();
                m_packStep = PackStep::Done;
                return;
            case pack::Job::Kind::Remove:
                refresh();
                refreshPack();
                if (outcome != pack::Job::Outcome::Done)
                {
                    std::fprintf(stderr, "[launcher] HD pack: removing failed: %s\n", m_job->error().c_str());
                    m_packLines = {{"The pack could not be removed."}};
                    m_packHint = m_job->error();
                    m_packStep = PackStep::Problem;
                    return;
                }
                std::fprintf(stderr, "[launcher] HD pack removed from %s in %.1f s\n", pathText(m_packTarget).c_str(), m_job->seconds());
                m_packLines = {{"The HD texture pack is removed."}};
                m_packHint.clear();
                m_packStep = PackStep::Done;
                return;
            }
        }

        std::vector<PackRow> Launcher::packRows() const
        {
            switch (m_packStep)
            {
            case PackStep::Menu:
                if (m_packManaged)
                    return {{"CHOOSE A .ZIP FILE", PackAct::ChooseZip}, {"CHOOSE A FOLDER", PackAct::ChooseFolder},
                            {"REMOVE PACK", PackAct::Remove}, {"BACK", PackAct::Back}};
                return {{"CHOOSE A .ZIP FILE", PackAct::ChooseZip}, {"CHOOSE A FOLDER", PackAct::ChooseFolder}, {"BACK", PackAct::Back}};
            case PackStep::Checking:
            case PackStep::Copying:
                return {{"CANCEL", PackAct::Cancel}};
            case PackStep::Confirm:
                return {{"INSTALL", PackAct::Install}, {"CANCEL", PackAct::Cancel}};
            case PackStep::ConfirmRemove:
                return {{"REMOVE", PackAct::RemoveNow}, {"CANCEL", PackAct::Cancel}};
            case PackStep::Removing:
                return {};
            case PackStep::Done:
                return {{"OK", PackAct::Ok}};
            case PackStep::Problem:
                return {{"CHOOSE AGAIN", PackAct::ChooseAgain}, {"BACK", PackAct::Back}};
            }
            return {};
        }

        void Launcher::leavePack()
        {
            switch (m_packStep)
            {
            case PackStep::Checking:
            case PackStep::Copying:
                if (m_job)
                    m_job->cancel(); // pollPack() goes back to the menu once the job has stopped
                return;
            case PackStep::Removing:
                return;
            case PackStep::Confirm:
            case PackStep::ConfirmRemove:
            case PackStep::Problem:
                m_packStep = PackStep::Menu;
                m_selected[static_cast<size_t>(PageId::Pack)] = 0;
                m_message.clear();
                return;
            case PackStep::Menu:
            case PackStep::Done:
                m_page = PageId::Play;
                m_message.clear();
                return;
            }
        }

        void Launcher::activatePack(int row)
        {
            const std::vector<PackRow> rows = packRows();
            if (row < 0 || static_cast<size_t>(row) >= rows.size())
                return;
            switch (rows[static_cast<size_t>(row)].act)
            {
            case PackAct::ChooseZip:
                choosePack(1);
                break;
            case PackAct::ChooseFolder:
                choosePack(2);
                break;
            case PackAct::ChooseAgain:
                if (m_packChooser != 0)
                    choosePack(m_packChooser);
                else
                    leavePack();
                break;
            case PackAct::Remove:
                m_packStep = PackStep::ConfirmRemove;
                m_selected[static_cast<size_t>(PageId::Pack)] = 1; // CANCEL: removing takes two presses
                m_message.clear();
                break;
            case PackAct::RemoveNow:
                std::fprintf(stderr, "[launcher] HD pack: removing %s\n", pathText(m_packTarget).c_str());
                if (!m_job)
                    m_job = std::make_unique<pack::Job>();
                m_job->remove(m_packTarget);
                m_packStep = PackStep::Removing;
                break;
            case PackAct::Install:
                std::fprintf(stderr, "[launcher] HD pack: installing %s into %s\n", pathText(m_packSource.path).c_str(),
                             pathText(m_packTarget).c_str());
                m_packTexturesDone = 0u;
                m_packFraction = 0.0;
                m_job->install(m_packSource, m_packTarget);
                m_packStep = PackStep::Copying;
                m_selected[static_cast<size_t>(PageId::Pack)] = 0;
                break;
            case PackAct::Cancel:
            case PackAct::Back:
                leavePack();
                break;
            case PackAct::Ok:
                m_page = PageId::Play;
                m_message.clear();
                break;
            }
        }

        void Launcher::updatePack(const Input &in, const Hot *click)
        {
            int &selected = m_selected[static_cast<size_t>(PageId::Pack)];
            const int count = static_cast<int>(packRows().size());
            if (click)
            {
                if (click->kind == HotKind::Prompt)
                {
                    const auto act = static_cast<PromptAct>(click->index);
                    if (act == PromptAct::Back || act == PromptAct::Cancel)
                        leavePack();
                    else if (act == PromptAct::Select || act == PromptAct::Ok)
                        activatePack(selected);
                }
                else
                    activatePack(click->index);
                return;
            }
            if (in.back || in.padBack || in.rightClick)
            {
                leavePack();
                return;
            }
            if (count == 0)
                return;
            if (in.up)
                select((selected + count - 1) % count);
            if (in.down)
                select((selected + 1) % count);
            if (in.confirm)
                activatePack(selected);
        }

        // The PLAY page's hint on HD TEXTURES.
        std::string Launcher::playPackHint() const
        {
            if (!m_packInUse.installed)
                return "No HD texture pack is installed. Press Enter to install one.";
            const std::string textures = pack::countText(m_packContents.textures) + " textures.";
            if (m_packManaged)
                return "HD texture pack installed: " + textures + " Press Enter to change or remove it.";
            return "HD texture pack in use: " + textures + " Press Enter to change it.";
        }

        void Launcher::update(const Input &in)
        {
            if (in.fullscreen && !m_capturing)
                toggleFullscreen();
            pollPack();
            if (in.dropped)
            {
                // A folder or an archive is an HD texture pack (for a game with packs); anything else is taken for a disc
                // image.
                if (m_game.texturePacks && pack::looksLikePack(*in.dropped))
                    dropPack(*in.dropped);
                else if (!packBusy())
                    useDisc(*in.dropped);
                return;
            }
            if (m_capturing)
            {
                updateCapture(in);
                return;
            }
            const Hot *hover = m_mouse.x >= 0.0f ? hotAt(m_mouse) : nullptr;
            const bool hand = hover != nullptr && !IsWindowState(FLAG_WINDOW_MINIMIZED);
            if (hand != m_pointerHand)
            {
                SetMouseCursor(hand ? MOUSE_CURSOR_POINTING_HAND : MOUSE_CURSOR_DEFAULT);
                m_pointerHand = hand;
            }
            if (hover && hover->kind != HotKind::Prompt && (in.mouseMoved || in.click))
                select(hover->index);
            switch (m_page)
            {
            case PageId::Play:
                updatePlay(in, in.click ? hover : nullptr);
                break;
            case PageId::Controls:
                updateControls(in, in.click ? hover : nullptr);
                break;
            case PageId::Picture:
                updatePicture(in, in.click ? hover : nullptr);
                break;
            case PageId::FirstRun:
                updateFirstRun(in, in.click ? hover : nullptr);
                break;
            case PageId::Pack:
                updatePack(in, in.click ? hover : nullptr);
                break;
            }
        }

        void Launcher::updatePlay(const Input &in, const Hot *click)
        {
            int &selected = m_selected[static_cast<size_t>(PageId::Play)];
            const auto settingOf = [&](int row) -> std::optional<SettingId>
            {
                if (row < kPlayFirstSetting || static_cast<size_t>(row - kPlayFirstSetting) >= m_playRows.size())
                    return std::nullopt;
                return m_playRows[static_cast<size_t>(row - kPlayFirstSetting)].id;
            };
            const auto activate = [&](int row)
            {
                const auto id = settingOf(row);
                if (id == SettingId::HdTextures) // Enter or a click on the row: the pack; < > turn it on and off
                    openPack();
                else if (id)
                    changeSetting(*id, 0);
                else if (row == kPlay)
                    play();
                else if (row == openControlsRow())
                {
                    m_page = PageId::Controls;
                    m_selected[static_cast<size_t>(PageId::Controls)] = 0;
                    m_controlsColumn = 0;
                    m_message.clear();
                }
                else if (row == openPictureRow())
                {
                    m_page = PageId::Picture;
                    m_selected[static_cast<size_t>(PageId::Picture)] = 0;
                    m_message.clear();
                }
                else if (row == quitRow())
                    quit();
            };
            if (click)
            {
                if (click->kind == HotKind::Prompt)
                {
                    const auto act = static_cast<PromptAct>(click->index);
                    if (act == PromptAct::Play)
                        play();
                    else if (act == PromptAct::Pack)
                        openPack();
                    else if (act == PromptAct::Quit)
                        quit();
                    else if (act == PromptAct::Change)
                    {
                        if (const auto id = settingOf(selected))
                            changeSetting(*id, click->key == 0 ? -1 : +1);
                    }
                }
                else if (click->kind == HotKind::Prev || click->kind == HotKind::Next)
                {
                    if (const auto id = settingOf(click->index))
                        changeSetting(*id, click->kind == HotKind::Prev ? -1 : +1);
                }
                else
                    activate(click->index);
                return;
            }
            const int rows = playRows();
            if (in.up)
                select((selected + rows - 1) % rows);
            if (in.down)
                select((selected + 1) % rows);
            if (const auto id = settingOf(selected))
            {
                if (in.left)
                    changeSetting(*id, -1);
                if (in.right)
                    changeSetting(*id, +1);
                if (in.restore)
                    restoreSetting(*id);
            }
            if (in.confirm)
                activate(selected);
            else if (in.back)
                quit(); // the page's QUIT [Esc]
            else if (in.padBack)
                select(quitRow()); // a controller's back moves to QUIT rather than closing at once
        }

        void Launcher::updateControls(const Input &in, const Hot *click)
        {
            int &selected = m_selected[static_cast<size_t>(PageId::Controls)];
            const int n = actionCount(), per = columnRows();
            const int settings = static_cast<int>(m_controlsRows.size());
            const auto back = [&]
            {
                m_page = PageId::Play;
                m_message.clear();
            };
            const auto restore = [&](int row)
            {
                if (const auto id = controlsSetting(row))
                    restoreSetting(*id);
                else if (row >= 0 && row < n)
                {
                    const ActionRow &action = m_actions[static_cast<size_t>(row)];
                    m_controls.restoreDefault(action.id);
                    std::fprintf(stderr, "[launcher] %s: defaults\n", action.label.c_str());
                    refresh();
                    m_message = action.name + " is back to its defaults.";
                }
            };
            const auto activate = [&](int row)
            {
                if (const auto id = controlsSetting(row))
                    changeSetting(*id, 0);
                else
                    beginCapture(row);
            };
            if (click)
            {
                if (click->kind == HotKind::Prompt)
                {
                    const auto act = static_cast<PromptAct>(click->index);
                    if (act == PromptAct::Back)
                        back();
                    else if (act == PromptAct::Rebind)
                        activate(selected);
                    else if (act == PromptAct::Default)
                        restore(selected);
                    else if (act == PromptAct::Change)
                    {
                        if (const auto id = controlsSetting(selected))
                            changeSetting(*id, click->key == 0 ? -1 : +1);
                    }
                }
                else if (click->kind == HotKind::Prev || click->kind == HotKind::Next)
                {
                    if (const auto id = controlsSetting(click->index))
                        changeSetting(*id, click->kind == HotKind::Prev ? -1 : +1);
                }
                else
                    activate(click->index);
                return;
            }
            if (in.rightClick || in.back || in.padBack)
            {
                back();
                return;
            }
            // Up and down within a column and on through the settings under the table (from either column's ends); left
            // and right to the other column's row at the same height.
            const int first = m_controlsColumn * per, last = std::min(n, first + per) - 1;
            if (in.down)
            {
                if (selected >= n)
                    select(selected + 1 < n + settings ? selected + 1 : first);
                else
                    select(selected == last ? (settings > 0 ? n : first) : selected + 1);
            }
            else if (in.up)
            {
                if (selected >= n)
                    select(selected > n ? selected - 1 : last);
                else
                    select(selected == first ? (settings > 0 ? n + settings - 1 : last) : selected - 1);
            }
            if (const auto id = controlsSetting(selected))
            {
                if (in.left)
                    changeSetting(*id, -1);
                if (in.right)
                    changeSetting(*id, +1);
            }
            else if ((in.left || in.right) && n > per)
                select(std::min(selected < per ? selected + per : selected - per, n - 1));
            if (in.confirm)
                activate(selected);
            else if (in.restore)
                restore(selected);
        }

        void Launcher::updatePicture(const Input &in, const Hot *click)
        {
            int &selected = m_selected[static_cast<size_t>(PageId::Picture)];
            const int count = static_cast<int>(m_pictureRows.size());
            if (count == 0)
                return;
            const auto back = [&]
            {
                m_page = PageId::Play;
                m_message.clear();
            };
            if (click)
            {
                if (click->kind == HotKind::Prompt)
                {
                    const auto act = static_cast<PromptAct>(click->index);
                    if (act == PromptAct::Back)
                        back();
                    else if (act == PromptAct::Change)
                        changeSetting(m_pictureRows[static_cast<size_t>(selected)].id, click->key == 0 ? -1 : +1);
                }
                else if (click->index < count)
                    changeSetting(m_pictureRows[static_cast<size_t>(click->index)].id,
                                  click->kind == HotKind::Prev ? -1 : click->kind == HotKind::Next ? +1 : 0);
                return;
            }
            if (in.rightClick || in.back || in.padBack)
            {
                back();
                return;
            }
            if (in.up)
                select((selected + count - 1) % count);
            if (in.down)
                select((selected + 1) % count);
            const SettingId id = m_pictureRows[static_cast<size_t>(selected)].id;
            if (in.left)
                changeSetting(id, -1);
            if (in.right)
                changeSetting(id, +1);
            if (in.confirm)
                changeSetting(id, 0);
            if (in.restore)
                restoreSetting(id);
        }

        void Launcher::updateFirstRun(const Input &in, const Hot *click)
        {
            if (click)
            {
                if (click->kind == HotKind::Prompt && static_cast<PromptAct>(click->index) == PromptAct::Quit)
                    quit();
                else
                    chooseDisc();
                return;
            }
            if (in.confirm)
                chooseDisc();
            else if (in.back)
                quit();
        }

        // ---- Rebinding -----------------------------------------------------------------------------------------------

        void Launcher::beginCapture(int row)
        {
            if (static_cast<size_t>(row) >= m_actions.size())
                return;
            const ActionRow &action = m_actions[static_cast<size_t>(row)];
            m_capturing = true;
            m_captureAction = action.id;
            m_captureSlot = 0u;
            m_captureSlots = action.slots.size();
            m_captureChanged = false;
            m_captureNotes.clear();
            m_message.clear();
            m_pad.beginCapture();
            std::fprintf(stderr, "[launcher] rebinding %s\n", action.label.c_str());
        }

        // Who a rebind took the binding from, in the table's words ("Team combo", "Move (up)"), else the PS2 input's.
        std::string Launcher::tookFrom(const RebindResult &result, std::string_view binding) const
        {
            std::vector<std::string> names;
            for (const std::string &key : result.tookFrom)
            {
                std::string name = key;
                for (const ActionRow &row : m_actions)
                    for (const ActionSlot &slot : row.slots)
                        if (slot.padKey == key)
                            name = row.slots.size() > 1u ? row.name + " (" + slot.name + ")" : row.name;
                if (std::find(names.begin(), names.end(), name) == names.end())
                    names.push_back(name);
            }
            if (names.empty())
                return {};
            std::string list;
            for (size_t i = 0; i < names.size(); ++i)
                list += (i == 0u ? "" : i + 1u == names.size() ? " and " : ", ") + names[i];
            return bindingKind(binding) == BindingKind::Controller ? "Swapped with " + list + "." : "Taken from " + list + ".";
        }

        void Launcher::updateCapture(const Input &in)
        {
            const auto rowOf = [&]() -> const ActionRow *
            {
                for (const ActionRow &row : m_actions)
                    if (row.id == m_captureAction)
                        return &row;
                return nullptr;
            };
            const auto end = [&](std::string message)
            {
                m_capturing = false;
                m_pad.cancelCapture();
                m_message = std::move(message);
            };
            const ActionRow *row = rowOf();
            if (!row)
            {
                end({});
                return;
            }
            if (in.cancel)
            {
                std::fprintf(stderr, "[launcher] rebinding %s cancelled\n", row->label.c_str());
                end(m_captureChanged ? "Stopped. What you set so far stays." : "Nothing changed.");
                return;
            }
            if (in.unnamedKey)
            {
                m_message = "ReUnite can't use that key. Press another one, or Esc to stop.";
                return;
            }
            if (in.binding.empty())
                return;
            const RebindResult result = m_controls.rebind(m_captureAction, m_captureSlot, in.binding);
            if (!result.ok)
            {
                std::fprintf(stderr, "[launcher] rebinding %s to %s refused: %s\n", row->label.c_str(), in.binding.c_str(), result.reason.c_str());
                m_message = result.reason + " Press another one, or Esc to stop.";
                m_pad.beginCapture(); // a controller's capture ends with each press
                return;
            }
            std::fprintf(stderr, "[launcher] %s slot %zu = %s\n", row->label.c_str(), m_captureSlot, in.binding.c_str());
            m_captureChanged = true;
            const std::string note = tookFrom(result, in.binding);
            if (!note.empty() && std::find(m_captureNotes.begin(), m_captureNotes.end(), note) == m_captureNotes.end())
                m_captureNotes.push_back(note);
            const std::string name = row->name;
            refresh();
            if (++m_captureSlot < m_captureSlots)
            {
                m_message.clear();
                m_pad.beginCapture();
                return;
            }
            std::string message = name + " is set.";
            for (const std::string &n : m_captureNotes)
                message += " " + n;
            end(message);
        }

        // ---- Hints ---------------------------------------------------------------------------------------------------

        std::string Launcher::actionHint(const ActionRow &row) const
        {
            if (row.slots.size() <= 1u)
                return "Press Enter, then the key or controller button you want for " + row.name + ".";
            std::string names;
            for (size_t i = 0; i < row.slots.size(); ++i)
                names += (i == 0u ? "" : ", ") + row.slots[i].name;
            return "Press Enter, then the keys or controller buttons you want for " + row.name + ": " + names + ".";
        }

        std::string Launcher::captureHint() const
        {
            for (const ActionRow &row : m_actions)
            {
                if (row.id != m_captureAction)
                    continue;
                const std::string what = row.mouseAllowed ? "Press a key, mouse button or controller button for " : "Press a key or controller button for ";
                if (row.slots.size() <= 1u)
                    return what + row.name + ". Esc cancels.";
                return what + row.name + ": " + row.slots[m_captureSlot].name + " (" + std::to_string(m_captureSlot + 1u) +
                       " of " + std::to_string(row.slots.size()) + "). Esc cancels.";
            }
            return {};
        }

        // ---- Drawing -------------------------------------------------------------------------------------------------

        void Launcher::render(int width, int height, double t)
        {
            if (m_target.id == 0u || m_target.texture.width != width || m_target.texture.height != height)
            {
                if (m_target.id != 0u)
                    UnloadRenderTexture(m_target);
                m_target = LoadRenderTexture(width, height);
                SetTextureFilter(m_target.texture, TEXTURE_FILTER_BILINEAR);
            }
            PageView view;
            switch (m_page)
            {
            case PageId::Play:
                view = playView();
                break;
            case PageId::Controls:
                view = controlsView();
                break;
            case PageId::Picture:
                view = pictureView();
                break;
            case PageId::FirstRun:
                view = firstRunView();
                break;
            case PageId::Pack:
                view = packView();
                break;
            }
            view.page = m_page;
            view.game = discLabel();
            view.version = std::string("ReUnite ") + kVersion;
            BeginTextureMode(m_target);
            ClearBackground(BLACK);
            BeginBlendMode(BLEND_ALPHA_PREMULTIPLY);
            m_hots.clear();
            m_look->draw(view, width, height, t, m_hots);
            EndBlendMode();
            EndTextureMode();
        }

        void Launcher::present()
        {
            BeginDrawing();
            ClearBackground(BLACK);
            const int w = GetRenderWidth(), h = GetRenderHeight();
            if (m_target.id != 0u && w > 0 && h > 0)
            {
                const float tw = static_cast<float>(m_target.texture.width), th = static_cast<float>(m_target.texture.height);
                DrawTexturePro(m_target.texture, {0.0f, 0.0f, tw, -th}, {0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h)},
                               {0.0f, 0.0f}, 0.0f, WHITE);
            }
            EndDrawing();
        }

        bool Launcher::writeTarget(const std::filesystem::path &file)
        {
            ::Image image = LoadImageFromTexture(m_target.texture);
            ImageFlipVertical(&image);
            std::error_code error;
            std::filesystem::create_directories(file.parent_path(), error);
            const bool ok = ExportImage(image, file.string().c_str());
            UnloadImage(image);
            std::fprintf(stderr, "[launcher] %s %s\n", ok ? "wrote" : "could not write", pathText(file).c_str());
            return ok;
        }

        // A setting's row; HD TEXTURES without a pack says NONE (< > cannot change it; Enter installs one).
        PageRow Launcher::settingRow(const SettingRow &row) const
        {
            return {row.label, &row, row.id == SettingId::HdTextures && !m_packInUse.installed};
        }

        PageView Launcher::playView() const
        {
            PageView view;
            view.selected = m_selected[static_cast<size_t>(PageId::Play)];
            view.rows.push_back({"PLAY"});
            for (const SettingRow &row : m_playRows)
                view.rows.push_back(settingRow(row));
            view.rows.push_back({"CONTROLS"});
            view.rows.push_back({"PICTURE"});
            view.rows.push_back({"QUIT"});
            // Enter on HD TEXTURES opens its page: HD PACK with a pack (< > turn it on and off), INSTALL without one
            // (nothing to change).
            const size_t selectedSetting = static_cast<size_t>(view.selected - kPlayFirstSetting);
            const bool settingSelected = view.selected >= kPlayFirstSetting && selectedSetting < m_playRows.size();
            const bool hdRow = settingSelected && m_playRows[selectedSetting].id == SettingId::HdTextures;
            if (hdRow && m_packInUse.installed)
                view.prompts = {{"HD PACK", {"Enter"}, PromptAct::Pack}, {"CHANGE", {"<", ">"}, PromptAct::Change}, {"QUIT", {"Esc"}, PromptAct::Quit}};
            else if (hdRow)
                view.prompts = {{"INSTALL", {"Enter"}, PromptAct::Pack}, {"QUIT", {"Esc"}, PromptAct::Quit}};
            else
                view.prompts = {{"PLAY", {"Enter"}, PromptAct::Play}, {"CHANGE", {"<", ">"}, PromptAct::Change}, {"QUIT", {"Esc"}, PromptAct::Quit}};
            // The PLAY page's hint shows only when a row must say something: HD TEXTURES (the pack, or how to install
            // one), EXTRAS (what they are), a setting the environment overrides, a disc dropped that cannot be used.
            view.hint = m_message;
            if (view.hint.empty() && settingSelected)
            {
                const SettingRow &row = m_playRows[selectedSetting];
                if (!row.overriddenBy.empty())
                    view.hint = overriddenLine(row);
                else if (row.id == SettingId::HdTextures)
                    view.hint = playPackHint();
                else if ((row.id == SettingId::Extras || row.id == SettingId::ExtrasOnOff) && m_game.extrasHelp)
                    view.hint = m_game.extrasHelp;
            }
            return view;
        }

        PageView Launcher::controlsView() const
        {
            PageView view;
            view.selected = m_selected[static_cast<size_t>(PageId::Controls)];
            view.actions = m_actions;
            view.capturing = m_capturing;
            for (const SettingRow &row : m_controlsRows)
                view.rows.push_back(settingRow(row));
            const auto setting = controlsSetting(view.selected);
            view.hint = m_message;
            if (m_capturing && view.hint.empty())
                view.hint = captureHint();
            else if (view.hint.empty() && setting)
            {
                const SettingRow &row = m_controlsRows[static_cast<size_t>(view.selected - actionCount())];
                view.hint = row.overriddenBy.empty() ? row.help : overriddenLine(row);
            }
            else if (view.hint.empty() && view.selected >= 0 && view.selected < actionCount())
                view.hint = actionHint(m_actions[static_cast<size_t>(view.selected)]);
            if (m_capturing)
                view.prompts = {{"CANCEL", {"Esc"}, PromptAct::Cancel}};
            else if (setting)
                view.prompts = {{"CHANGE", {"<", ">"}, PromptAct::Change}, {"DEFAULT", {"Backspace"}, PromptAct::Default},
                                {"BACK", {"Esc"}, PromptAct::Back}};
            else
                view.prompts = {{"REBIND", {"Enter"}, PromptAct::Rebind}, {"DEFAULT", {"Backspace"}, PromptAct::Default},
                                {"BACK", {"Esc"}, PromptAct::Back}};
            return view;
        }

        PageView Launcher::pictureView() const
        {
            PageView view;
            view.selected = m_selected[static_cast<size_t>(PageId::Picture)];
            for (const SettingRow &row : m_pictureRows)
                view.rows.push_back(settingRow(row));
            // The selected setting's help.
            view.hint = m_message;
            if (view.hint.empty() && static_cast<size_t>(view.selected) < m_pictureRows.size())
            {
                const SettingRow &row = m_pictureRows[static_cast<size_t>(view.selected)];
                view.hint = row.overriddenBy.empty() ? row.help : overriddenLine(row);
            }
            view.prompts = {{"CHANGE", {"<", ">"}, PromptAct::Change}, {"BACK", {"Esc"}, PromptAct::Back}};
            return view;
        }

        PageView Launcher::firstRunView() const
        {
            PageView view;
            view.error = m_firstRunError;
            view.prompts = {{"CHOOSE", {"Enter"}, PromptAct::Choose}, {"QUIT", {"Esc"}, PromptAct::Quit}};
            return view;
        }

        // The HD TEXTURES page: its lines, a progress bar while installing, its rows (the menu's actions), the hint and the
        // prompts.
        PageView Launcher::packView() const
        {
            PageView view;
            view.selected = m_selected[static_cast<size_t>(PageId::Pack)];
            const std::string installed = pack::countText(m_packContents.textures) + " textures, " + pack::sizeText(m_packContents.bytes) + ".";
            switch (m_packStep)
            {
            case PackStep::Menu:
                view.lines = {{m_packInUse.installed ? "Installed: " + installed : "No HD texture pack is installed."}};
                view.hint = !m_message.empty()           ? m_message
                            : m_packManaged              ? "Installing a new pack replaces this one."
                            : m_packInUse.installed      ? "A pack you install here is used instead of this one, which stays."
                                                         : "You can also drop the pack's .zip file or folder on this window.";
                break;
            case PackStep::Checking:
                view.lines = {{"Checking the pack..."}};
                break;
            case PackStep::Confirm:
                view.lines = {{"Install this HD texture pack?"},
                              {m_packSource.name, Tone::Good, true},
                              {pack::countText(m_packSource.contents.textures) + " textures, " + pack::sizeText(m_packSource.contents.bytes), Tone::Soft}};
                if (m_packManaged)
                    view.hint = "It replaces the pack you have now (" + pack::countText(m_packContents.textures) + " textures).";
                else if (m_packInUse.installed)
                    view.hint = "It is used instead of the pack you have now, which stays.";
                break;
            case PackStep::Copying:
                view.lines = {{"Installing the HD texture pack..."}};
                view.bar = true;
                view.fraction = m_packFraction;
                view.caption = pack::countText(std::min(m_packTexturesDone, m_packSource.contents.textures)) + " of " +
                               pack::countText(m_packSource.contents.textures) + " textures";
                break;
            case PackStep::ConfirmRemove:
                view.lines = {{"Remove the HD texture pack?"}, {"It frees " + pack::sizeText(m_packContents.bytes) + ".", Tone::Soft}};
                break;
            case PackStep::Removing:
                view.lines = {{"Removing the HD texture pack..."}};
                break;
            case PackStep::Done:
            case PackStep::Problem:
                view.lines = m_packLines;
                view.hint = m_packHint;
                break;
            }
            for (const PackRow &row : packRows())
                view.rows.push_back({row.label});
            switch (m_packStep)
            {
            case PackStep::Menu:
            case PackStep::Problem:
                view.prompts = {{"SELECT", {"Enter"}, PromptAct::Select}, {"BACK", {"Esc"}, PromptAct::Back}};
                break;
            case PackStep::Confirm:
            case PackStep::ConfirmRemove:
                view.prompts = {{"SELECT", {"Enter"}, PromptAct::Select}, {"CANCEL", {"Esc"}, PromptAct::Cancel}};
                break;
            case PackStep::Checking:
            case PackStep::Copying:
                view.prompts = {{"CANCEL", {"Esc"}, PromptAct::Cancel}};
                break;
            case PackStep::Done:
                view.prompts = {{"OK", {"Enter"}, PromptAct::Ok}};
                break;
            case PackStep::Removing:
                break;
            }
            return view;
        }

        // ---- Snapshots -----------------------------------------------------------------------------------------------

        // "<page>[:<row>[:capture]]": the page, its selected row, a rebind waiting for its first input.
        bool Launcher::setState(const std::string &state)
        {
            std::vector<std::string> parts;
            std::stringstream stream(state);
            for (std::string part; std::getline(stream, part, ':');)
                parts.push_back(trim(part));
            if (parts.empty())
                return false;
            const std::string &page = parts[0];
            m_capturing = false;
            m_message.clear();
            if (page == "firstrun")
            {
                m_page = PageId::FirstRun;
                if (parts.size() > 1u && parts[1] == "error")
                    m_firstRunError = "That file can't be used: this is not " + discLabel() + ".";
                return true;
            }
            if (!m_look->hasArt())
                return false;
            if (page == "pack" && !m_game.texturePacks)
                return false;
            // The pack on disk, or the mockups' sample one (mockup.py pack_pages(): 5,120 textures, 1.4 GB installed;
            // NicktoonsUnite_HD_Pack.zip, 6,034 textures, 1.6 GB, to install).
            refreshPack();
            m_packStep = PackStep::Menu;
            const auto sample = [this](bool installed)
            {
                m_packInUse.installed = installed;
                m_packManaged = installed;
                m_packContents = installed ? pack::Contents{5120u, 5120u, 1503238554ull} : pack::Contents{};
                m_packSource = {};
                m_packSource.name = "NicktoonsUnite_HD_Pack.zip";
                m_packSource.zip = true;
                m_packSource.contents = {6034u, 6034u, 1717986918ull};
            };
            if (page == "pack")
            {
                // pack:<step>[:<row>]: none, installed (the menu without and with a pack), checking, confirm, progress,
                // remove, done, notapack, 7z.
                const std::string step = parts.size() > 1u ? parts[1] : "none";
                sample(step != "none");
                m_page = PageId::Pack;
                int row = 0;
                if (step == "checking")
                    m_packStep = PackStep::Checking;
                else if (step == "confirm")
                    m_packStep = PackStep::Confirm;
                else if (step == "progress")
                {
                    m_packStep = PackStep::Copying;
                    m_packTexturesDone = 2836u;
                    m_packFraction = 0.47;
                }
                else if (step == "remove")
                {
                    m_packStep = PackStep::ConfirmRemove;
                    row = 1;
                }
                else if (step == "done")
                {
                    m_packStep = PackStep::Done;
                    m_packLines = {{"HD texture pack installed: 6,034 textures."}, {"HD TEXTURES is on.", Tone::Good}};
                    m_packHint.clear();
                }
                else if (step == "notapack" || step == "7z")
                {
                    pack::Inspection inspection;
                    inspection.problem = step == "7z" ? pack::Problem::SevenZip : pack::Problem::NotAPack;
                    packProblem(inspection);
                }
                else if (step != "none" && step != "installed")
                    return false;
                m_selected[static_cast<size_t>(PageId::Pack)] = parts.size() > 2u ? std::atoi(parts[2].c_str()) : row;
                return true;
            }
            if (page == "play" && parts.size() > 2u && (parts[2] == "nopack" || parts[2] == "pack"))
                sample(parts[2] == "pack");
            if (page == "play")
                m_page = PageId::Play;
            else if (page == "controls")
                m_page = PageId::Controls;
            else if (page == "picture")
                m_page = PageId::Picture;
            else
                return false;
            const int row = parts.size() > 1u ? std::atoi(parts[1].c_str()) : 0;
            m_selected[static_cast<size_t>(m_page)] = row;
            if (m_page == PageId::Controls && row < actionCount())
                m_controlsColumn = row / columnRows();
            if (parts.size() > 2u && parts[2] == "capture" && m_page == PageId::Controls && row >= 0 && row < actionCount())
            {
                m_capturing = true;
                m_captureAction = m_actions[static_cast<size_t>(row)].id;
                m_captureSlot = 0u;
                m_captureSlots = m_actions[static_cast<size_t>(row)].slots.size();
            }
            return true;
        }

        void Launcher::runSnapshots()
        {
            std::vector<std::string> states;
            std::stringstream stream(env("REUNITE_LAUNCHER_STATES") ? env("REUNITE_LAUNCHER_STATES") : "play:0,controls:2,picture:0,firstrun");
            for (std::string state; std::getline(stream, state, ',');)
                if (!trim(state).empty())
                    states.push_back(trim(state));
            const std::string firstRunError = m_firstRunError;
            for (const auto &[w, h] : m_sizes)
                for (const std::string &state : states)
                {
                    m_firstRunError = firstRunError;
                    if (!setState(state))
                    {
                        std::fprintf(stderr, "[launcher] snapshot %s: not drawn (%s)\n", state.c_str(),
                                     m_look->hasArt() ? "unknown state" : "no disc art");
                        continue;
                    }
                    render(w, h, 3.0);
                    // A second frame: the first one made the keycaps' textures (measured before drawn).
                    render(w, h, 3.0);
                    std::string name = state;
                    std::replace(name.begin(), name.end(), ':', '_');
                    writeTarget(m_shotDir / (name + "_" + std::to_string(w) + "x" + std::to_string(h) + ".png"));
                    present();
                }
            m_capturing = false;
        }
    }

    bool testMode()
    {
        return env("REUNITE_LAUNCHER_SNAPSHOT") != nullptr || env("REUNITE_LAUNCHER_SCRIPT") != nullptr;
    }

    bool shouldShow()
    {
        if (envOne("REUNITE_SKIP_LAUNCHER"))
            return false;
        if (envOne("REUNITE_START_MINIMIZED") && !testMode())
            return false;
        return true;
    }

    Outcome run(const std::filesystem::path &dataDir, const std::filesystem::path &iso, const Game &game)
    {
        Launcher launcher(dataDir, iso, game);
        return launcher.run();
    }
}
