#pragma once
#include <cstdint>
#include <istream>
#include <optional>
#include <string>

namespace quest::race {
// One process per track, only in the isolated raceTest APK. Written before
// starting the guest and immutable for the lifetime of its threads.
struct Request {
    std::string id;
    unsigned track{}, seconds{};
    bool alphaRange{}; // A three-field request selects the original shader for older runners.

    static std::optional<Request> read(std::istream& in) {
        Request r;
        std::string option, extra;
        if (!(in >> r.id >> r.track >> r.seconds) ||
            r.id.size() != 16 || r.id.find_first_not_of("0123456789abcdef") != std::string::npos ||
            r.seconds < 10 || r.seconds > 175) return {};
        if (in >> option) {
            if (option != "alpha-range" || (in >> extra)) return {};
            r.alphaRange = true;
        }
        // Levels.bed has empty slots between groups and separate event arenas.
        const auto t = r.track;
        if (!((t >= 1 && t <= 6) || (t >= 10 && t <= 18) || (t >= 22 && t <= 24) ||
              (t >= 28 && t <= 33) || (t >= 40 && t <= 45))) return {};
        return r;
    }

    std::string menu() const {
        // Use the standard single-race setup with an in-memory profile.
        // Run once after the game has finished entering the start screen.
        return R"lua(
local init = menu_startscreen.init
function menu_startscreen.init(self)
  init(self)
  Event:AddTimer(function()
    StartGame()
    PlayerProfile:StartCareer()
    PlayerProfile:SetName(ConvertToWString("AI"))
    PlayerProfile:SetGender(0)
    Settings.Game.Camera = 4
    GameFlow.ClearRace()
    local race = db.GameFlow.PreRace
    race.Mode = GM_SINGLE_RACE
    race.Car = 12
    race.CarSkin = 1
    race.Level = )lua" + std::to_string(track) + R"lua(
    race.Laps = 4
    Event:PostEvent(event(EVENT_RACE_BEGIN))
  end,1000,nil,TRUE)
end
)lua";
    }
};
inline std::optional<Request> request;
inline bool useAlphaRange() { return !request || request->alphaRange; }

struct Capture {
    enum Step { Wait, Begin, Record, Complete, Abort };
    int64_t first{}, last{};

    Step sample(int64_t time, bool fresh, unsigned phase, unsigned seconds) {
        if (!first) {
            if (!fresh || phase != 8) return Wait;
            first = last = time;
            return Begin;
        }
        if (time <= last || phase != 8) return Abort;
        last = time;
        return fresh && time - first >= seconds * 1000000000LL ? Complete : Record;
    }
};
} // namespace quest::race
