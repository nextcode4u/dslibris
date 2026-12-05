// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>

namespace epub_image {
struct Position {
    unsigned long offset = 0;
    unsigned long index = 0;
    bool known = false;
};

struct Reference {
    std::string member;
    unsigned width = 0;
    unsigned height = 0;
    Position entry;
    uint32_t file_offset = 0;
    uint32_t file_bytes = 0;
};

// Resolve only ZIP members. Neither URLs nor host filesystem paths are opened.
bool member_path(const std::string &chapter, const std::string &src, std::string &result);
void fit(unsigned &width, unsigned &height, unsigned max_width, unsigned max_height);
bool probe_file(FILE *file, Reference &ref, bool dsi);
bool draw_file(FILE *file, const Reference &ref, bool dsi, uint16_t *screen, unsigned stride,
               unsigned width, unsigned height, int x, int y);

class Archive {
    void *zip = nullptr;
    bool tried = false;
    unsigned pixel_limit;
    unsigned byte_limit;
    std::unordered_map<std::string, Position> members;
public:
    explicit Archive(bool dsi = true);
    ~Archive();
    Archive(const Archive &) = delete;
    Archive &operator=(const Archive &) = delete;
    bool opened() const { return tried; }
    bool open(const char *path);
    bool index_members();
    bool locate(void *handle, const std::string &member) const;
    bool probe(Reference &image);
    bool dimensions(const std::string &member, unsigned &width, unsigned &height);
    bool draw(const Reference &, uint16_t *screen, unsigned stride,
              unsigned screen_width, unsigned screen_height, int x, int y);
};
}
