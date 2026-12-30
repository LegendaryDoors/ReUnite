// ReUnite, GPL-3.0. See launcher_look.h.
#include "launcher/launcher_look.h"

#include <cmath>

namespace reunite::launcher::ui
{
    // tools/launcher/mockup.py first_run(): before a disc is chosen there is no game art: ReUnite's own purple, Segoe UI.
    void firstRunPage(Painter &paint, const PageView &page, const FirstRunStyle &style, std::vector<Hot> &hots)
    {
        paint.firstRunBackground();
        const Color white{255, 255, 255, 255};
        paint.uiText(UiFont::Black, 96.0, "SELECT YOUR", 180.0, 300.0, white);
        paint.uiText(UiFont::Black, 96.0, "DISC IMAGE.", 180.0, 410.0, style.accent);
        // A line at (184, y); one too long for the page (a game with a long name) in two, broken at the last space that
        // fits, the first `lift` px higher and the second `gap` px under it.
        const auto line = [&paint](UiFont font, double em, const std::string &text, double y, double lift, double gap, Color colour)
        {
            constexpr double kRoom = kDesignW - 184.0 - 80.0;
            size_t cut = std::string::npos;
            if (paint.uiTextWidth(font, em, text) > kRoom)
                for (size_t at = text.find(' '); at != std::string::npos; at = text.find(' ', at + 1u))
                {
                    if (paint.uiTextWidth(font, em, text.substr(0, at)) > kRoom)
                        break;
                    cut = at;
                }
            if (cut == std::string::npos)
            {
                paint.uiText(font, em, text, 184.0, y, colour);
                return;
            }
            paint.uiText(font, em, text.substr(0, cut), 184.0, y - lift, colour);
            paint.uiText(font, em, text.substr(cut + 1u), 184.0, y - lift + gap, colour);
        };
        line(UiFont::Semibold, 38.0, "Your own copy of " + page.game + ", as an .iso file.", 545.0, 15.0, 46.0,
             {225, 215, 235, 255});
        paint.roundedRect(184.0, 640.0, 664.0, 730.0, 45.0, style.button, white, 4.0);
        paint.uiText(UiFont::Black, 40.0, "CHOOSE .ISO", 424.0, 685.0, style.ink, Anchor::Centre, true);
        hots.push_back({area(184.0, 640.0, 481.0, 91.0), HotKind::Prompt, static_cast<int>(PromptAct::Choose), -1});
        if (!page.error.empty())
            line(UiFont::Semibold, 30.0, page.error, 768.0, 0.0, 38.0, {255, 160, 175, 255});
        // The steps: 1 YOUR DISC (this page), 2 PLAY.
        paint.bar(1465.0, 248.0, 1656.0, 252.0, {200, 190, 215, 255});
        constexpr const char *kSteps[] = {"YOUR DISC", "PLAY"};
        for (int i = 0; i < 2; ++i)
        {
            const double cx = 1420.0 + i * 280.0, cy = 250.0;
            const bool on = i == 0;
            paint.disc(cx, cy, 40.5, on ? style.accent : Color{0, 0, 0, 0}, white, 4.0);
            paint.uiText(UiFont::Black, 44.0, std::to_string(i + 1), cx, cy, on ? style.ink : white, Anchor::Centre, true);
            paint.uiText(UiFont::Semibold, 38.0, kSteps[i], cx, cy + 75.0, white, Anchor::Centre, true);
        }
        paint.uiText(UiFont::Regular, 24.0, "ReUnite is not affiliated with Nickelodeon, THQ or Blue Tongue.", 184.0, 980.0,
                     {170, 150, 190, 255});
        // The prompts: the key, then what it does.
        double x = 184.0;
        for (const Prompt &prompt : page.prompts)
        {
            const double start = x;
            for (const std::string &key : prompt.keys)
                x += paint.keycap(x, 895.0, key) + 12.0;
            const double w = paint.uiText(UiFont::Semibold, 38.0, prompt.label, x, 922.0, white, Anchor::Left, true);
            hots.push_back({area(start, 895.0, x + w - start, 53.0), HotKind::Prompt, static_cast<int>(prompt.act), -1});
            x += std::trunc(w) + 50.0;
        }
    }

    void promptHots(const std::vector<PromptPlace> &places, const std::vector<Prompt> &prompts, std::vector<Hot> &hots)
    {
        for (size_t i = 0; i < places.size() && i < prompts.size(); ++i)
        {
            hots.push_back({places[i].item, HotKind::Prompt, static_cast<int>(prompts[i].act), -1});
            if (prompts[i].act == PromptAct::Change)
                for (size_t k = 0; k < places[i].keys.size(); ++k)
                    hots.push_back({places[i].keys[k], HotKind::Prompt, static_cast<int>(prompts[i].act), static_cast<int>(k)});
        }
    }
}
