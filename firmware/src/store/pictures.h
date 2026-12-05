#pragma once

// Sleep-screen pictures: sent to the bridge by the user, converted there to
// the panel's format, and kept here in flash (/data/pic/<id>.bin).
//
// A picture is 480 x 800 points, one bit each, rows from the top, most
// significant bit on the left, 1 for white: 48 000 bytes. The bridge gives
// the list in /v1/sync ("pictures"); the network task then fetches the ones
// that are missing (GET /v1/pictures/{id}). See docs/architecture.md.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pictures {

constexpr int kWidth = 480;
constexpr int kHeight = 800;
constexpr size_t kBytes = kWidth * kHeight / 8;

struct Picture {
    std::string id;    // 16 hex digits, given by the bridge
    std::string name;  // shown in Configuration
};

void init();

// Pictures present on the device, in the bridge's order.
std::vector<Picture> list();

// The bridge's list: pictures that left it are deleted here.
void set_wanted(const std::vector<Picture> &wanted);

// Ids the bridge listed and the device does not have yet.
std::vector<std::string> missing();

// Keeps a picture fetched from the bridge; false if it is not kBytes long.
bool store(const std::string &id, const std::string &bits);

// The picture as one byte per point (0 black, 255 white), kWidth x kHeight,
// in external RAM; free with heap_caps_free(). nullptr if it is not there.
uint8_t *load_l8(const std::string &id);

// Incremented whenever list() changes.
uint32_t revision();

}  // namespace pictures
