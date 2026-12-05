// SPDX-License-Identifier: MIT
#ifdef DSL_DOCUMENTS
#include "epub_images.h"
#include <unzip.h>
#include <png.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_SIMD
#define STBI_MAX_DIMENSIONS 2048
#include <stb_image.h>

namespace epub_image {
namespace {
int hex(unsigned char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

struct Bytes {
    std::unique_ptr<unsigned char[]> data;
    unsigned length = 0;
};

bool locate_member(unzFile zip, const std::string &member, const Position &entry)
{
    if (!zip) return false;
    if (!entry.known) return unzLocateFile(zip, member.c_str(), 1) == UNZ_OK;
    unz_file_pos position{entry.offset, entry.index};
    if (unzGoToFilePos(zip, &position) != UNZ_OK) return false;
    char name[256]{};
    return unzGetCurrentFileInfo(zip, nullptr, name, sizeof name, nullptr, 0, nullptr, 0) == UNZ_OK &&
           name[sizeof name - 1] == 0 && member == name;
}

Bytes read_member(unzFile zip, unsigned limit, unsigned prefix = 0)
{
    unz_file_info info{};
    if (unzGetCurrentFileInfo(zip, &info, nullptr, 0, nullptr, 0, nullptr, 0) != UNZ_OK ||
        !info.uncompressed_size || info.uncompressed_size > limit || (info.flag & 1)) return {};
    unsigned length = info.uncompressed_size;
    if (prefix) length = std::min(length, prefix);
    Bytes bytes{std::unique_ptr<unsigned char[]>(new (std::nothrow) unsigned char[length]), length};
    if (!bytes.data || unzOpenCurrentFile(zip) != UNZ_OK) return {};
    unsigned used = 0;
    while (used < length) {
        int got = unzReadCurrentFile(zip, bytes.data.get() + used, length - used);
        if (got <= 0) break;
        used += got;
    }
    const int close = unzCloseCurrentFile(zip);
    if (used != length || close != UNZ_OK) return {};
    return bytes;
}

bool sizes_ok(unsigned w, unsigned h, unsigned limit)
{
    return w && h && w <= 2048 && h <= 2048 && w <= limit / h;
}

bool is_png(const Bytes &bytes)
{
    return bytes.length >= 8 && png_sig_cmp(bytes.data.get(), 0, 8) == 0;
}

struct Png {
    png_image image{};
    Png() { image.version = PNG_IMAGE_VERSION; }
    ~Png() { png_image_free(&image); }
    bool begin(const Bytes &bytes) {
        return png_image_begin_read_from_memory(&image, bytes.data.get(), bytes.length);
    }
};
unsigned max_pixels(bool dsi) { return (dsi ? 1024u : 512u) * 1024u; }
unsigned max_bytes(bool dsi) { return (dsi ? 2048u : 512u) * 1024u; }

Bytes read_file(FILE *file, const Reference &ref, unsigned limit, unsigned prefix = 0)
{
    if (!file || !ref.file_bytes || ref.file_bytes > limit ||
        ref.file_offset > INT32_MAX || ref.file_bytes > INT32_MAX - ref.file_offset ||
        fseek(file, ref.file_offset, SEEK_SET)) return {};
    unsigned size = prefix ? std::min<unsigned>(ref.file_bytes, prefix) : ref.file_bytes;
    Bytes bytes{std::unique_ptr<unsigned char[]>(new (std::nothrow) unsigned char[size]), size};
    if (!bytes.data || fread(bytes.data.get(), 1, size, file) != size) return {};
    return bytes;
}

bool dimensions(const Bytes &bytes, unsigned &width, unsigned &height)
{
    if (!bytes.data) return false;
    if (is_png(bytes)) {
        Png png;
        if (!png.begin(bytes)) return false;
        width = png.image.width;
        height = png.image.height;
        return true;
    }
    int w, h, channels;
    if (!stbi_info_from_memory(bytes.data.get(), bytes.length, &w, &h, &channels)) return false;
    width = w;
    height = h;
    return true;
}

}

bool member_path(const std::string &chapter, const std::string &src, std::string &result)
{
    if (src.empty() || src.size() > 768) return false;
    std::string decoded;
    for (size_t i = 0; i < src.size() && src[i] != '#'; ++i) {
        unsigned char c = src[i];
        if (c == '%') {
            if (i + 2 >= src.size()) return false;
            int a = hex(src[i + 1]), b = hex(src[i + 2]);
            if (a < 0 || b < 0) return false;
            c = a * 16 + b;
            i += 2;
        }
        if (c < 32 || c == 127 || c == '\\' || c == ':' || c == '?') return false;
        decoded += char(c);
    }
    if (decoded.empty() || decoded.front() == '/') return false;
    const auto slash = chapter.find_last_of('/');
    std::string joined = (slash == std::string::npos ? "" : chapter.substr(0, slash + 1)) + decoded;
    std::vector<std::string> parts;
    for (size_t start = 0; start < joined.size();) {
        size_t end = joined.find('/', start);
        std::string part = joined.substr(start, end - start);
        if (part == "..") {
            if (parts.empty()) return false;
            parts.pop_back();
        } else if (!part.empty() && part != ".") parts.push_back(part);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    result.clear();
    for (const auto &part : parts) {
        if (!result.empty()) result += '/';
        result += part;
    }
    return !result.empty() && result.size() < 256;
}

void fit(unsigned &width, unsigned &height, unsigned max_width, unsigned max_height)
{
    if (!width || !height || !max_width || !max_height) { width = height = 0; return; }
    if (width <= max_width && height <= max_height) return;
    if (uint64_t(width) * max_height >= uint64_t(height) * max_width) {
        height = std::max(1u, unsigned(uint64_t(height) * max_width / width));
        width = max_width;
    } else {
        width = std::max(1u, unsigned(uint64_t(width) * max_height / height));
        height = max_height;
    }
}

Archive::Archive(bool dsi)
    : pixel_limit(max_pixels(dsi)), byte_limit(max_bytes(dsi))
{}

Archive::~Archive() { if (zip) unzClose(zip); }

bool Archive::open(const char *path)
{
    if (tried) return zip != nullptr;
    tried = true;
    zip = unzOpen(path);
    unz_global_info info{};
    if (zip && (unzGetGlobalInfo(zip, &info) != UNZ_OK || info.number_entry > 4096)) {
        unzClose(zip);
        zip = nullptr;
    }
    return zip != nullptr;
}

bool Archive::index_members()
{
    if (!zip) return false;
    int status = unzGoToFirstFile(zip);
    size_t name_bytes = 0;
    for (; status == UNZ_OK; status = unzGoToNextFile(zip)) {
        unz_file_info info{};
        char name[256]{};
        if (unzGetCurrentFileInfo(zip, &info, name, sizeof name, nullptr, 0, nullptr, 0) != UNZ_OK)
            return false;
        if (!info.size_filename || info.size_filename >= sizeof name ||
            std::strlen(name) != info.size_filename) continue;
        name_bytes += info.size_filename;
        if (name_bytes > 256 * 1024) return false;
        unz_file_pos position{};
        if (unzGetFilePos(zip, &position) != UNZ_OK) return false;
        auto result = members.emplace(name, Position{position.pos_in_zip_directory, position.num_of_file, true});
        if (!result.second) result.first->second.known = false;
    }
    return status == UNZ_END_OF_LIST_OF_FILE;
}

bool Archive::locate(void *handle, const std::string &member) const
{
    if (members.empty()) return locate_member(handle, member, {});
    auto item = members.find(member);
    return item != members.end() && item->second.known && locate_member(handle, member, item->second);
}

bool Archive::probe(Reference &image)
{
    if (!locate(zip, image.member)) return false;
    auto found = members.find(image.member);
    if (found != members.end()) image.entry = found->second;
    for (unsigned prefix : {2048u, 32u * 1024u, 64u * 1024u}) {
        auto bytes = read_member(zip, byte_limit, prefix);
        if (!bytes.data) return false;
        if (epub_image::dimensions(bytes, image.width, image.height))
            return sizes_ok(image.width, image.height, pixel_limit);
        if (bytes.length < prefix) break;
        if (!locate_member(zip, image.member, image.entry)) return false;
    }
    return false;
}

bool Archive::dimensions(const std::string &member, unsigned &width, unsigned &height)
{
    Reference image{member};
    if (!probe(image)) return false;
    width = image.width;
    height = image.height;
    return true;
}

namespace {
bool draw_bitmap(const Bytes &bytes, unsigned pixel_limit, const Reference &ref, uint16_t *screen,
                 unsigned stride, unsigned width, unsigned height, int x, int y)
{
    if (!bytes.data) return false;
    if (!screen || width > stride || x < 0 || y < 0 ||
        unsigned(x) >= width || unsigned(y) >= height || !ref.width || !ref.height ||
        ref.width > width - x || ref.height > height - y) return false;
    unsigned w, h, channels = 3;
    std::unique_ptr<unsigned char[]> png_pixels;
    std::unique_ptr<unsigned char, decltype(&stbi_image_free)> jpeg_pixels(nullptr, stbi_image_free);
    if (is_png(bytes)) {
        Png png;
        if (!png.begin(bytes)) return false;
        w = png.image.width;
        h = png.image.height;
        if (!sizes_ok(w, h, pixel_limit)) return false;
        channels = 4;
        png.image.format = PNG_FORMAT_RGBA;
        png_pixels.reset(new (std::nothrow) unsigned char[PNG_IMAGE_SIZE(png.image)]);
        if (!png_pixels || !png_image_finish_read(&png.image, nullptr, png_pixels.get(), 0, nullptr))
            return false;
    } else {
        int jw, jh, jc;
        if (!stbi_info_from_memory(bytes.data.get(), bytes.length, &jw, &jh, &jc) ||
            !sizes_ok(jw, jh, pixel_limit)) return false;
        jpeg_pixels.reset(stbi_load_from_memory(bytes.data.get(), bytes.length, &jw, &jh, &jc, 3));
        if (!jpeg_pixels) return false;
        w = jw;
        h = jh;
    }
    const auto *pixels = channels == 4 ? png_pixels.get() : jpeg_pixels.get();
    std::array<unsigned, 256> columns;
    if (ref.width > columns.size()) return false;
    for (unsigned dx = 0; dx < ref.width; ++dx) columns[dx] = (2 * dx + 1) * w / (2 * ref.width);
    for (unsigned dy = 0; dy < ref.height; ++dy) {
        unsigned sy = (2 * dy + 1) * h / (2 * ref.height);
        for (unsigned dx = 0; dx < ref.width; ++dx) {
            const auto *p = pixels + (sy * w + columns[dx]) * channels;
            auto &dst = screen[(y + dy) * stride + x + dx];
            unsigned r = p[0] >> 3, g = p[1] >> 3, b = p[2] >> 3;
            if (channels == 4 && p[3] != 255) {
                const unsigned a = p[3], behind = 255 - a;
                r = (r * a + (dst & 31) * behind + 127) / 255;
                g = (g * a + ((dst >> 5) & 31) * behind + 127) / 255;
                b = (b * a + ((dst >> 10) & 31) * behind + 127) / 255;
            }
            dst = 0x8000 | r | (g << 5) | (b << 10);
        }
    }
    return true;
}
}

bool Archive::draw(const Reference &ref, uint16_t *screen, unsigned stride,
                   unsigned width, unsigned height, int x, int y)
{
    if (!locate_member(zip, ref.member, ref.entry)) return false;
    return draw_bitmap(read_member(zip, byte_limit), pixel_limit, ref, screen, stride, width, height, x, y);
}

bool probe_file(FILE *file, Reference &ref, bool dsi)
{
    // Metadata such as ICC profiles can precede the JPEG dimensions.
    // Keep common probes small and cap the fallback rather than loading the whole image.
    for (unsigned prefix : {2048u, 32u * 1024u, 64u * 1024u}) {
        const auto bytes = read_file(file, ref, max_bytes(dsi), prefix);
        if (!bytes.data) return false;
        if (dimensions(bytes, ref.width, ref.height))
            return sizes_ok(ref.width, ref.height, max_pixels(dsi));
        if (bytes.length < prefix) break;
    }
    return false;
}

bool draw_file(FILE *file, const Reference &ref, bool dsi, uint16_t *screen, unsigned stride,
               unsigned width, unsigned height, int x, int y)
{
    return draw_bitmap(read_file(file, ref, max_bytes(dsi)), max_pixels(dsi), ref,
                       screen, stride, width, height, x, y);
}
}
#endif
