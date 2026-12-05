// SPDX-License-Identifier: MIT
#ifdef DSL_DOCUMENTS
#include "mobi_records.h"
#include "html.h"
#include <algorithm>
#include <array>
#include <cstring>

namespace document::mobi_records {
namespace {
unsigned big16(const unsigned char *p) { return (unsigned(p[0]) << 8) | p[1]; }
uint32_t big32(const unsigned char *p)
{
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

bool read_at(FILE *file, uint32_t offset, void *data, size_t size)
{
    return fseek(file, offset, SEEK_SET) == 0 && fread(data, 1, size, file) == size;
}

bool trim_trailer(const unsigned char *bytes, size_t &end, unsigned flags)
{
    for (unsigned bit = 1; bit < 16; ++bit) {
        if (!(flags & (1u << bit))) continue;
        unsigned size = 0;
        bool terminated = false;
        unsigned count = 0;
        for (; count < 4 && count < end; ++count) {
            unsigned byte = bytes[end - 1 - count];
            size |= (byte & 127u) << (7 * count);
            if (byte & 128) { terminated = true; break; }
        }
        if (!terminated || size < count + 1 || size > end) return false;
        end -= size;
    }
    if (flags & 1) {
        if (!end) return false;
        size_t extra = (bytes[end - 1] & 3u) + 1;
        if (extra > end) return false;
        end -= extra;
    }
    return true;
}

bool decompress(const unsigned char *data, size_t length, std::string &text, size_t limit)
{
    const size_t base = text.size();
    for (size_t i = 0; i < length;) {
        unsigned code = data[i++];
        size_t available = limit - (text.size() - base);
        if (code == 0 || (code >= 9 && code < 128)) {
            if (!available) return false;
            text.push_back(char(code));
        } else if (code <= 8) {
            if (code > length - i || code > available) return false;
            text.append(reinterpret_cast<const char *>(data + i), code);
            i += code;
        } else if (code < 192) {
            if (i == length) return false;
            unsigned pair = (code << 8) | data[i++];
            unsigned distance = (pair >> 3) & 2047;
            unsigned count = (pair & 7) + 3;
            if (!distance || distance > text.size() - base || count > available) return false;
            while (count--) {
                char byte = text[text.size() - distance];
                text.push_back(byte);
            }
        } else {
            if (available < 2) return false;
            text.push_back(' ');
            text.push_back(char(code ^ 128));
        }
    }
    return true;
}

size_t parse_index(const char *data, size_t length, unsigned base)
{
    if (!length || length > 8) return 0;
    unsigned value = 0;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = data[i];
        unsigned digit = c >= '0' && c <= '9' ? c - '0' :
                         c >= 'A' && c <= 'V' ? c - 'A' + 10 :
                         c >= 'a' && c <= 'v' ? c - 'a' + 10 : 255;
        if (digit >= base || value > (4096u - digit) / base) return 0;
        value = value * base + digit;
    }
    return value;
}
}

int directory(FILE *file, size_t size, std::vector<uint32_t> &offsets)
{
    offsets.clear();
    unsigned char header[78];
    if (size > INT32_MAX) return TooLarge;
    if (!read_at(file, 0, header, sizeof header)) return Invalid;
    unsigned count = big16(header + 76);
    if (!count) return Invalid;
    if (count > 4096) return TooLarge;
    uint32_t previous = sizeof header + count * 8;
    if (previous > size) return Invalid;
    offsets.reserve(count + 1);
    for (unsigned i = 0; i < count; ++i) {
        unsigned char record[8];
        if (fread(record, 1, sizeof record, file) != sizeof record) return Invalid;
        uint32_t offset = big32(record);
        if (offset < previous || offset >= size) return Invalid;
        offsets.push_back(offset);
        previous = offset;
    }
    offsets.push_back(size);
    return Ok;
}

size_t image_index(const std::string &src, const std::string &recindex)
{
    if (!recindex.empty()) return parse_index(recindex.data(), recindex.size(), 10);
    constexpr char embed[] = "kindle:embed:";
    if (src.compare(0, sizeof embed - 1, embed) != 0) return 0;
    const size_t start = sizeof embed - 1;
    return parse_index(src.data() + start, std::min(src.find('?', start), src.size()) - start, 32);
}

// Read only the text records of a classic, unencrypted illustrated MOBI.
// Bitmap records stay on the card even when the whole book exceeds available RAM.
int read_classic(FILE *file, const std::vector<uint32_t> &offsets, Sink &sink,
                 Limits limits, const FileImageHandler &images)
{
    const size_t count = offsets.size() - 1;
    if (count < 2 || offsets[1] - offsets[0] < 132) return Unsupported;
    std::array<unsigned char, 248> header{};
    char type[8];
    if (!read_at(file, 60, type, sizeof type) || memcmp(type, "BOOKMOBI", sizeof type)) return Unsupported;
    const size_t header_bytes = std::min<size_t>(header.size(), offsets[1] - offsets[0]);
    if (!read_at(file, offsets[0], header.data(), header_bytes)) return ReadError;
    if (memcmp(header.data() + 16, "MOBI", 4)) return Unsupported;
    unsigned compression = big16(header.data());
    if (compression != 1 && compression != 2) return Unsupported;
    if (big16(header.data() + 12)) return Encrypted;
    unsigned header_length = big32(header.data() + 20);
    unsigned version = big32(header.data() + 36);
    if (header_length < 116 || header_length > offsets[1] - offsets[0] - 16 || version >= 8 ||
        (big32(header.data() + 40) != 0xffffffffu && big32(header.data() + 40) != 0))
        return Unsupported;
    unsigned text_records = big16(header.data() + 8);
    unsigned text_length = big32(header.data() + 4);
    unsigned first_image = big32(header.data() + 108);
    unsigned encoding = big32(header.data() + 28);
    if (encoding != 1252 && encoding != 65001) return Unsupported;
    if (!text_records || text_records >= count || first_image <= text_records || first_image >= count)
        return Unsupported;

    // Prefer libmobi's KF8 reconstruction for hybrid books that fit its memory limit.
    if ((big32(header.data() + 128) & 64) && header_length + 16 < offsets[1] - offsets[0]) {
        uint32_t meta = offsets[0] + 16 + header_length;
        unsigned char exth[12];
        if (offsets[1] - meta >= sizeof exth && read_at(file, meta, exth, sizeof exth) && !memcmp(exth, "EXTH", 4)) {
            uint32_t bytes = big32(exth + 4), entries = big32(exth + 8);
            if (bytes < sizeof exth || bytes > offsets[1] - meta || entries > 512) return Invalid;
            uint32_t cursor = meta + sizeof exth;
            while (entries--) {
                unsigned char entry[8];
                if (cursor > meta + bytes || meta + bytes - cursor < sizeof entry ||
                    !read_at(file, cursor, entry, sizeof entry)) return Invalid;
                unsigned length = big32(entry + 4);
                if (length < sizeof entry || length > meta + bytes - cursor) return Invalid;
                if (big32(entry) == 121 && length >= 12) {
                    unsigned char boundary[4];
                    if (!read_at(file, cursor + 8, boundary, sizeof boundary)) return ReadError;
                    if (big32(boundary) != 0xffffffffu) return Unsupported;
                }
                cursor += length;
            }
        }
    }

    unsigned flags = header_length >= 228 && header_bytes >= 244 ? big16(header.data() + 242) : 0;
    size_t budget = std::min({limits.input_bytes, 2u * size_t(1024 * 1024),
                             std::min(size_t(1024 * 1024), limits.output_bytes) * 2});
    if (!text_length || text_length > budget) return TooLarge;
    std::string markup;
    markup.reserve(text_length);
    std::vector<unsigned char> chunk;
    for (size_t rec = 1; rec <= text_records; ++rec) {
        size_t length = offsets[rec + 1] - offsets[rec];
        if (length > 64 * 1024) return TooLarge;
        chunk.resize(length);
        if (!read_at(file, offsets[rec], chunk.data(), length)) return ReadError;
        if (!trim_trailer(chunk.data(), length, flags)) return Invalid;
        if (rec == 1 && length >= 4 && !memcmp(chunk.data(), "%MOP", 4)) return Unsupported;
        if (compression == 1) {
            if (length > budget - markup.size()) return TooLarge;
            if (length) markup.append(reinterpret_cast<const char *>(chunk.data()), length);
        } else if (!decompress(chunk.data(), length, markup, std::min(budget - markup.size(), size_t(64 * 1024)))) {
            return Invalid;
        }
    }
    if (markup.size() < text_length) return Invalid;
    markup.resize(text_length);
    limits.input_bytes = budget;
    return read_html_data(markup.data(), markup.size(), sink, limits,
                          encoding == 1252 ? Encoding::Windows1252 : Encoding::Utf8, false,
                          [&](const std::string &src, const std::string &recindex) {
        const size_t index = image_index(src, recindex);
        if (!index || index > count - first_image) return ImageResult::Unavailable;
        const size_t record = first_image + index - 1;
        return images({offsets[record], offsets[record + 1] - offsets[record]});
    });
}
}
#endif
