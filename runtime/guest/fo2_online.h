#pragma once

#include <arpa/inet.h>
#include <istream>
#include <optional>
#include <string>
#include <string_view>

namespace fo2online {
inline constexpr char defaultServer[] = "renwspy.com";

// An empty result string disables online play. A malformed override must
// never silently send requests for a private server to the public host.
inline std::optional<std::string> readServer(std::istream& file) {
    char buffer[256];
    file.read(buffer, sizeof buffer);
    if (!file.eof() || file.bad()) return std::nullopt;
    std::string text(buffer, file.gcount());
    constexpr auto space = " \t\r\n";
    text.erase(0, text.find_first_not_of(space));
    if (text.empty()) return std::nullopt;
    text.erase(text.find_last_not_of(space) + 1);
    for (char& c : text)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (text == "off") return std::string{};
    if (text.back() == '.') text.pop_back();
    constexpr std::string_view longestPrefix = "flatout2pc.available.";
    if (text.empty() || text.size() + longestPrefix.size() > 253) return std::nullopt;
    if (text.find_first_not_of("0123456789.") == std::string::npos) {
        in_addr ip{};
        if (inet_pton(AF_INET, text.c_str(), &ip) != 1) return std::nullopt;
        return text;
    }
    if (text.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-.") != std::string::npos)
        return std::nullopt;
    std::string_view rest(text);
    for (;;) {
        const auto dot = rest.find('.');
        const auto label = rest.substr(0, dot);
        if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-')
            return std::nullopt;
        if (dot == rest.npos) break;
        rest.remove_prefix(dot + 1);
    }
    return text;
}

// The guest resolver lowercases the input. Keep the game ID and master
// shard intact so PC and Zoom see their own lists on the same service.
inline std::string lookup(const std::string& name, const std::string& server) {
    for (std::string_view domain : {"gamespy.com", "openspy.net"}) {
        if (name.size() < domain.size()) continue;
        const size_t pos = name.size() - domain.size();
        if ((pos && name[pos - 1] != '.') || name.compare(pos, domain.size(), domain) != 0) continue;
        in_addr ip{};
        if (server.empty() || inet_pton(AF_INET, server.c_str(), &ip) == 1) return server;
        std::string prefix = name.substr(0, pos);
        // RenwSpy uses two distinct NAT negotiation addresses. The game's
        // per-title natneg2 name has no DNS record, which aborts discovery.
        if (server == defaultServer) {
            if (prefix == "flatout2pc.natneg1." || prefix == "flatout2zp.natneg1.") prefix = "natneg1.";
            if (prefix == "flatout2pc.natneg2." || prefix == "flatout2zp.natneg2.") prefix = "natneg2.";
        }
        return prefix + server;
    }
    return name;
}
} // namespace fo2online
