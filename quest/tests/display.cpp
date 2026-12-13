#include "display.h"
#include <cassert>
#include <iostream>

using namespace quest;

int main() {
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
    std::cout << "Display defaults, menu choices, pause sliders and reset passed\n";
}
