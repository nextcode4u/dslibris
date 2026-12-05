// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <functional>
#include <string>
#include "document_format.h"

namespace document {
enum Error { Ok = 0, ReadError = 240, TooLarge, Invalid, Unsupported, NoText, LayoutError, Encrypted };
const char *error_message(int code);

struct Limits {
    size_t input_bytes;
    size_t output_bytes;
    size_t pages;
};

enum class ImageResult { Unavailable, Inserted, Failed };
struct FileImage {
    uint32_t offset;
    uint32_t length;
};
using FileImageHandler = std::function<ImageResult(FileImage)>;
using ImageHandler = std::function<ImageResult(const std::string &, const std::string &)>;
using PathImageHandler = std::function<ImageResult(const std::string &)>;
using PackageImageHandler = std::function<ImageResult(const std::string &, const std::string &)>;

class Sink {
public:
    virtual ~Sink() = default;
    virtual bool text(const char *data, size_t length) = 0;
    virtual bool newline() = 0;
    virtual bool style(bool bold, bool italic) = 0;
    virtual bool preformatted(bool enabled) = 0;
};

// Renderer-independent output lets the same layout run in native tests.
class Output {
public:
    virtual ~Output() = default;
    virtual unsigned advance(uint32_t code, bool bold, bool italic) = 0;
    virtual bool page(const char *data, size_t length) = 0;
};

// Page byte 6 is reserved for a two-byte little-endian illustration index.
constexpr unsigned char ImageMarker = 6;

class Layout : public Sink {
public:
    Layout(Output &output, unsigned width, unsigned lines_per_screen, Limits limits);
    bool text(const char *data, size_t length) override;
    bool newline() override;
    bool style(bool bold, bool italic) override;
    bool preformatted(bool enabled) override;
    bool illustration(unsigned index, unsigned rows);
    bool section_break();
    int finish();
private:
    Output &output;
    Limits limits;
    unsigned width, lines_per_page, line = 0, used = 0;
    size_t total = 0, pages = 0;
    bool bold = false, italic = false, literal = false, space = false, visible = false, page_visible = false;
    int error = Ok;
    std::string buffer, word;
    bool append(const char *data, size_t length);
    bool save_page();
    bool flush_word();
    bool glyph(uint32_t code);
};

int read_text(FILE *file, Sink &sink, Limits limits);
int read_markdown_data(const char *data, size_t size, Sink &sink, Limits limits, const PathImageHandler &images = {});
int read_markdown(FILE *file, Sink &sink, Limits limits, const PathImageHandler &images = {});
int read_html(FILE *file, Sink &sink, Limits limits, const ImageHandler &images = {});
int read_xml_book(const char *path, format_t format, Sink &sink, Limits limits);
int read_pml(FILE *file, Sink &sink, Limits limits);
int read_tcr(FILE *file, Sink &sink, Limits limits);
int read_rtf(FILE *file, Sink &sink, Limits limits);
int read_package(const char *path, format_t format, Sink &sink, Limits limits, const PackageImageHandler &images = {});
int read_mobi(const char *path, Sink &sink, Limits limits, const FileImageHandler &images = {});
int read_pdf(const char *path, Sink &sink, Limits limits);
}
