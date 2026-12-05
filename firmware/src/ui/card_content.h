#pragma once

// Fictional fallback for the demo. A provider can supply a card through sync.
namespace card {
constexpr const char *kFirstName = "Alex";
constexpr const char *kLastName = "Maker";
constexpr const char *kPhone = "";
constexpr const char *kEmail = "alex@example.com";
constexpr const char *kVCard =
    "BEGIN:VCARD\r\nVERSION:3.0\r\nN:Maker;Alex;;;\r\nFN:Alex Maker\r\n"
    "EMAIL:alex@example.com\r\nURL:https://example.com\r\nEND:VCARD\r\n";
}
