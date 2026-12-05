#pragma once

#include <algorithm>
#include <cctype>
#include <string>

namespace app_config {
// Accept an HTTP(S) origin (no credentials, path, query or fragment).
// Numeric IPv4 addresses, DNS names and bracketed IPv6 are supported.
inline bool normalize_bridge_url(std::string &value)
{
    while (!value.empty() && value.back() == '/') value.pop_back();
    const size_t start = value.rfind("https://", 0) == 0 ? 8 : value.rfind("http://", 0) == 0 ? 7 : 0;
    if (!start || value.size() <= start || value.size() > 200) return false;
    const std::string authority = value.substr(start);
    if (std::any_of(authority.begin(), authority.end(), [](unsigned char ch) {
        return ch <= 32 || ch >= 127 || ch == '/' || ch == '\\' || ch == '@' || ch == '?' || ch == '#';
    })) return false;
    std::string host, port;
    if (authority[0] == '[') {
        const auto end = authority.find(']');
        if (end == std::string::npos || end <= 1) return false;
        host = authority.substr(1, end - 1);
        if (host.find(':') == std::string::npos || !std::all_of(host.begin(), host.end(), [](unsigned char c) {
            return std::isxdigit(c) || c == ':' || c == '.';
        })) return false;
        if (end + 1 < authority.size()) {
            if (authority[end + 1] != ':') return false;
            port = authority.substr(end + 2);
            if (port.empty()) return false;
        }
    } else {
        const auto colon = authority.find(':');
        host = authority.substr(0, colon);
        if (host.empty() || !std::all_of(host.begin(), host.end(), [](unsigned char c) {
            return std::isalnum(c) || c == '.' || c == '-';
        })) return false;
        if (colon != std::string::npos) {
            port = authority.substr(colon + 1);
            if (port.empty()) return false;
        }
    }
    if (!port.empty()) {
        if (port.size() > 5 || !std::all_of(port.begin(), port.end(), [](unsigned char c) { return std::isdigit(c); })) return false;
        const unsigned long number = std::stoul(port);
        if (!number || number > 65535) return false;
    }
    return true;
}
}
