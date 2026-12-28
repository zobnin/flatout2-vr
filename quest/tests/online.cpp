#include "../../runtime/guest/fo2_online.h"
#include <cassert>
#include <iostream>
#include <sstream>

using namespace fo2online;

static auto config(const std::string& text) {
    std::istringstream input(text);
    return readServer(input);
}

int main() {
    assert(config("  RenwSpy.COM.\r\n") == defaultServer);
    assert(config("games-2.example.org\n") == "games-2.example.org");
    assert(config("192.0.2.3") == "192.0.2.3");
    assert(config("OFF\n") == "");
    for (auto invalid : {"", " \n", ".", "https://example.org", "example.org:28910",
                         "one\ntwo", ".foo", "foo..bar", "-name", "name-", "1.2.3.456"})
        assert(!config(invalid));
    assert(!config(std::string("abc\0def", 7)));
    assert(!config(std::string(64, 'a') + ".org"));
    assert(!config("example.org" + std::string(256, ' ')));

    for (std::string suffix : {"gamespy.com", "openspy.net"}) {
        assert(lookup(suffix, defaultServer) == defaultServer);
        assert(lookup("gpcm." + suffix, defaultServer) == "gpcm.renwspy.com");
        for (std::string game : {"flatout2pc.", "flatout2zp."}) {
            for (std::string service : {"available.", "master.", "ms8.", "ms15."}) {
                auto prefix = game + service;
                assert(lookup(prefix + suffix, defaultServer) == prefix + "renwspy.com");
                assert(lookup(prefix + suffix, "example.org") == prefix + "example.org");
                assert(lookup(prefix + suffix, "192.0.2.3") == "192.0.2.3");
                assert(lookup(prefix + suffix, "").empty());
            }
            for (std::string nat : {"natneg1.", "natneg2."}) {
                assert(lookup(nat + suffix, defaultServer) == nat + "renwspy.com");
                assert(lookup(game + nat + suffix, defaultServer) == nat + "renwspy.com");
                assert(lookup(game + nat + suffix, "example.org") == game + nat + "example.org");
            }
        }
    }
    for (std::string name : {"localhost", "desk.local", "192.0.2.1", "notgamespy.com",
                             "exampleopenspy.net", "gamespy.com.example", "flatout2pc.ms8.renwspy.com"}) {
        assert(lookup(name, defaultServer) == name);
        assert(lookup(name, "192.0.2.3") == name);
        assert(lookup(name, "") == name);
    }
    std::cout << "Online server settings and PC/Zoom host routing passed\n";
}
