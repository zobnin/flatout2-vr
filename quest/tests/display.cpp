#include "display.h"
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <iostream>

using namespace quest;

static void testRaceHud() {
    char dir[] = "work/test-display-XXXXXX";
    if (!mkdtemp(dir)) std::abort();
    DisplaySettings settings;
    NativeDisplayMenu menu;
    settings.load(dir, "Quest 3");
    assert(settings.showHud && !settings.showFps);
    const auto path = settings.path;
    // The last file has the old sixth field set to Off. Ignore it.
    for (auto config : {"1920 1440 90", "1920 1440 90 0", "1920 1440 90 1 invalid",
                        "1920 1440 90 1 2", "1920 1440 90 1", "1920 1440 90 1 1 0"}) {
        std::ofstream(path) << config << '\n';
        settings.load(dir, "Quest 3");
        assert(settings.showHud && settings.target == 90);
    }
    menu.sync(settings);
    assert(menu.rowCount == 4 && menu.selection(4) == -1);
    assert(menu.row(menu.Hud).label == "Race HUD" && menu.row(menu.Hud).value == "On");
    assert(menu.showRaceHud() && menu.selection(menu.Counter) == 1);

    // Disable before the start. The first frame after leaving pause can
    // precede the next OpenXR settings update.
    menu.adjust(menu.Hud, -1);
    assert(menu.selection(menu.Hud) == 0 && menu.row(menu.Hud).percent == 0);
    assert(menu.showRaceHud());
    menu.leave();
    assert(!menu.showRaceHud());
    assert(raceHudPhase(7, false) && raceHudPhase(7, true)); // on the grid
    assert(raceHudPhase(8, false)); // after the start
    assert(!raceHudPhase(8, true) && !raceHudPhase(9, false)); // results
    assert(!raceHudPhase(6, false)); // before the countdown
    menu.sync(settings); // a focus change while the save is still pending
    assert(!menu.showRaceHud());
    auto off = menu.take();
    assert(off && !off->showHud && off->showFps && !menu.showRaceHud());
    assert(settings.save(*off));
    std::string saved;
    std::getline(std::ifstream(path), saved);
    assert(saved == "1920 1440 90 1 0");
    settings.load(dir, "Quest 3");
    menu.sync(settings);
    assert(!menu.showRaceHud() && menu.row(menu.Hud).value == "Off");
    assert(settings.showFps && settings.target == 90 && settings.selected == 2);

    // Toggle from Game Options, simulate a rejected save, then reset.
    assert(menu.selection(menu.Hud, 1) == 1);
    menu.leave();
    assert(menu.showRaceHud());
    auto on = menu.take();
    assert(on && on->showHud && on->showFps);
    menu.sync(settings);
    assert(!menu.showRaceHud() && menu.selection(menu.Hud) == 0);
    menu.reset();
    menu.leave();
    auto defaults = menu.take();
    assert(defaults && defaults->showHud && !defaults->showFps);
    assert(settings.save(*defaults));
    settings.load(dir, "Quest 3");
    menu.sync(settings);
    assert(menu.showRaceHud() && !settings.showFps);

    std::filesystem::remove(path);
    std::filesystem::remove(dir);
}

int main() {
    testRaceHud();
    DisplaySettings settings;
    NativeDisplayMenu menu;
    settings.load(nullptr, "Oculus Quest 2");
    menu.sync(settings);
    assert(menu.row(menu.Resolution).label == "Quest 2");
    assert(menu.row(menu.Resolution).value == "1832x1920");
    assert(menu.row(menu.Rate).value == "Auto" && menu.row(menu.Rate).percent == 0);
    assert(menu.row(menu.Counter).value == "Off");
    menu.adjust(menu.Rate, 1);
    menu.adjust(menu.Counter, -1);
    menu.leave();
    assert(!menu.take());

    settings.load(nullptr, "Meta Quest 3");
    settings.rates = {72, 80, 90, 120};
    menu.sync(settings);
    assert(menu.row(menu.Resolution).label == "Quest 3");
    assert(menu.row(menu.Resolution).value == "2064x2208");
    assert(menu.row(menu.Rate).value == "72 Hz");
    // The main menu and pause sliders share values, bounds and pending edits.
    for (unsigned row = 0; row < menu.rowCount; ++row) {
        const auto choices = menu.choices(row);
        for (int i = 0; i < int(choices.size()); ++i) {
            assert(menu.selection(row, i) == i);
            assert(menu.row(row).value == choices[i]);
            menu.adjust(row, 1);
            assert(menu.selection(row) == std::min(i + 1, int(choices.size()) - 1));
        }
        assert(menu.row(row).percent == 100);
        assert(menu.selection(row, 99) == int(choices.size()) - 1);
    }
    menu.adjust(menu.Resolution, -1);
    menu.adjust(menu.Rate, -1);
    menu.sync(settings);
    menu.leave();
    menu.sync(settings);
    auto choice = menu.take();
    assert(choice && choice->size == quest2Size && choice->hz == 90 && choice->showFps);
    assert(!menu.take());
    menu.reset();
    menu.leave();
    choice = menu.take();
    assert(choice && choice->size == quest3Size && choice->hz == 72 && !choice->showFps);

    settings.rates = {90};
    menu.sync(settings);
    assert(menu.row(menu.Rate).value == "90 Hz" && menu.row(menu.Rate).percent == 100);
    settings.rates.clear();
    menu.sync(settings);
    assert(menu.row(menu.Rate).value == "Auto");
    menu.adjust(menu.Counter, 1);
    menu.leave();
    choice = menu.take();
    assert(choice && choice->hz == settings.target && choice->showFps);
    std::cout << "Display defaults, pause sliders, HUD persistence and reset passed\n";
}
