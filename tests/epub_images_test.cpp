// SPDX-License-Identifier: MIT
#include "epub_images.h"
#include "document.h"
#include "html.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <iostream>
#include <vector>

class TestPages : public document::Output {
public:
    std::vector<std::string> pages;
    unsigned advance(uint32_t, bool, bool) override { return 1; }
    bool page(const char *data, size_t length) override {
        pages.emplace_back(data, length);
        return true;
    }
};

int main(int argc, char **argv)
{
    assert(argc == 2);
    std::string path;
    using namespace epub_image;
    assert(member_path("OPS/text/chapter.xhtml", "../images/a%20b.jpg#mark", path));
    assert(path == "OPS/images/a b.jpg");
    assert(!member_path("chapter.xhtml", "../outside.jpg", path));
    assert(!member_path("OPS/chapter.xhtml", "%2fetc/image.jpg", path));
    assert(!member_path("OPS/chapter.xhtml", "https%3a//example.org/p.png", path));
    assert(!member_path("chapter.xhtml", "img%00.png", path));
    assert(!member_path("chapter.xhtml", "img%Q1.png", path));
    assert(!member_path("chapter.xhtml", "data:image/png,xyz", path));
    unsigned w = 525, h = 400;
    fit(w, h, 168, 230);
    assert(w == 168 && h == 128);
    w = 10; h = 8;
    fit(w, h, 168, 230);
    assert(w == 10 && h == 8);

    Archive archive;
    assert(archive.open(argv[1]) && archive.index_members());
    assert(archive.dimensions("OPS/images/a b.jpg", w, h) && w == 12 && h == 8);
    assert(archive.dimensions("OPS/images/alpha.png", w, h) && w == 12 && h == 8);
    assert(!archive.dimensions("OPS/images/broken.jpg", w, h));
    assert(!archive.dimensions("OPS/images/oversized.jpg", w, h));
    assert(!archive.dimensions("OPS/images/absent.jpg", w, h));
    std::array<uint16_t, 32 * 20> screen;
    screen.fill(0xffff);
    assert(archive.draw({"OPS/images/a b.jpg", 6, 4}, screen.data(), 32, 20, 20, 7, 5));
    Reference reference{"OPS/images/a b.jpg"};
    assert(archive.probe(reference) && reference.entry.known);
    Archive reopened;
    assert(reopened.open(argv[1]));
    auto copy = screen;
    assert(reopened.draw(reference, copy.data(), 32, 20, 20, 0, 0));
    reference.member = "OPS/images/broken.jpg";
    assert(!reopened.draw(reference, screen.data(), 32, 20, 20, 0, 0));
    const uint16_t red = screen[5 * 32 + 7];
    assert((red & 31) >= 29 && ((red >> 5) & 31) <= 4 && ((red >> 10) & 31) <= 5);
    assert(screen[5 * 32 + 6] == 0xffff && screen[6 * 32 + 13] == 0xffff);
    assert(archive.draw({"OPS/images/alpha.png", 6, 4}, screen.data(), 32, 20, 20, 7, 10));
    const uint16_t green = screen[10 * 32 + 7];
    assert((green & 31) == 15 && ((green >> 5) & 31) >= 29 && ((green >> 10) & 31) == 15);
    assert(!archive.draw({"OPS/images/a b.jpg", 6, 4}, screen.data(), 32, 20, 20, 15, 5));
    assert(!archive.draw({"OPS/images/broken.jpg", 6, 4}, screen.data(), 32, 20, 20, 7, 5));

    FILE *book = fopen((std::string(argv[1]) + ".records").c_str(), "rb");
    assert(book);
    Reference recorded{};
    recorded.file_offset = 5;
    assert(fseek(book, 0, SEEK_END) == 0);
    recorded.file_bytes = ftell(book) - recorded.file_offset - 16;
    assert(probe_file(book, recorded, true) && recorded.width == 12 && recorded.height == 8);
    fit(recorded.width, recorded.height, 6, 4);
    assert(draw_file(book, recorded, true, screen.data(), 32, 20, 20, 1, 1));
    assert(screen[33] == red);
    ++recorded.file_offset;
    assert(!probe_file(book, recorded, true));
    fclose(book);

    using namespace document;
    TestPages out;
    Limits limits{4096, 4096, 10};
    Layout layout(out, 30, 3, limits);
    const std::string markup = R"(<html><head><img src="hidden.jpg"/></head><body><p>before</p><img src="one&amp;two.jpg"/><p>after</p><img src="missing.jpg" alt="fallback"/></body></html>)";
    unsigned calls = 0;
    auto handler = [&](const std::string &src, const std::string &) {
        ++calls;
        assert(src == "one&two.jpg" || src == "missing.jpg");
        return src == "missing.jpg" ? ImageResult::Unavailable
                                    : layout.illustration(257, 3) ? ImageResult::Inserted : ImageResult::Failed;
    };
    assert(read_html_data(markup.data(), markup.size(), layout, limits, Encoding::Utf8, true, handler) == Ok);
    assert(layout.finish() == Ok && calls == 2 && out.pages.size() == 2);
    const std::string marker{char(ImageMarker), char(1), char(1)};
    assert(out.pages[0] == "before\n\n\n" + marker + "\n\n\n");
    assert(out.pages[1].find("after\nfallback") != std::string::npos);

    TestPages image_only;
    Layout cover(image_only, 30, 3, limits);
    const std::string illustration = "<html> \n<head></head> \n<body> \n<div> <img src=\"cover.jpg\" /></div></body></html>";
    assert(read_html_data(illustration.data(), illustration.size(), cover, limits, Encoding::Utf8, true,
                          [&](const std::string &, const std::string &) {
                              return cover.illustration(0, 3) ? ImageResult::Inserted : ImageResult::Failed;
                          }) == Ok);
    assert(cover.section_break() && cover.finish() == Ok);
    assert(image_only.pages.size() == 1 && image_only.pages[0].front() == ImageMarker);
    std::cout << "PASS: EPUB paths, JPEG/PNG, clipping, missing images and mixed/image-only pagination\n";
}
