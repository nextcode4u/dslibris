// SPDX-License-Identifier: MIT
#include "document.h"
#include <cassert>
#include <iostream>
#include <string>
#include "mobi_records.h"

struct Capture : document::Sink {
    std::string value;
    bool bold = false;
    bool text(const char *s, size_t n) override { value.append(s, n); return true; }
    bool newline() override { value += '\n'; return true; }
    bool style(bool b, bool) override { bold |= b; return true; }
    bool preformatted(bool) override { return true; }
};
int main(int argc, char **argv)
{
    assert(argc == 2);
    std::string root = std::string(argv[1]) + "/";
    document::Limits limits{1024*1024, 1024*1024, 4096};
    for (const char *name : {"Palm.pdb", "Compressed.prc", "Book.mobi", "Book.azw", "Book.azw3", "Legacy.mobi", "Legacy.azw3"}) {
        Capture out;
        int status = document::read_mobi((root+name).c_str(), out, limits);
        if (status) std::cerr << name << ": " << status << '\n';
        assert(!status);
        assert(out.value.find("HIDDEN") == std::string::npos);
        if (std::string(name).find("Book.") == 0) {
            assert(out.value.find("MOBI START") != std::string::npos);
            assert(out.value.find("Ω") != std::string::npos && out.bold);
        } else assert(out.value.find("Café") != std::string::npos);
    }
    Capture palm;
    assert(!document::read_mobi((root+"Palm.pdb").c_str(), palm, limits));
    assert(palm.value == "PALMDOC START\nCafé text.\nPALMDOC END");
    Capture legacy;
    assert(!document::read_mobi((root+"Legacy.mobi").c_str(), legacy, limits));
    assert(legacy.value.find("“quotes”") != std::string::npos);
    for (const char *name : {"Broken.mobi", "BadOffset.mobi"}) {
        Capture out;
        assert(document::read_mobi((root+name).c_str(), out, limits) == document::Invalid);
    }
    Capture encrypted;
    assert(document::read_mobi((root+"Encrypted.azw").c_str(), encrypted, limits) == document::Encrypted);
    Capture tiny;
    assert(document::read_mobi((root+"Book.mobi").c_str(), tiny, {16,1024,10}) == document::TooLarge);
    assert(document::read_mobi((root+"Book.mobi").c_str(), tiny, {1024*1024,16,10}) == document::TooLarge);
    const std::string illustrated = root + "Illustrated.mobi";
    Capture no_images;
    assert(document::read_mobi(illustrated.c_str(), no_images, limits) == document::TooLarge);
    Capture pictures;
    unsigned image_count = 0;
    FILE *container = fopen(illustrated.c_str(), "rb");
    assert(container);
    auto handle_image = [&](document::FileImage image) {
        unsigned char bytes[8]{};
        assert(image.length <= sizeof bytes && fseek(container, image.offset, SEEK_SET) == 0);
        assert(fread(bytes, 1, image.length, container) == image.length);
        if (!image_count++) assert(image.length == 4 && bytes[0] == 255 && bytes[1] == 216);
        else assert(image.length == 8 && bytes[0] == 137 && bytes[1] == 'P');
        pictures.value += "[image]";
        return document::ImageResult::Inserted;
    };
    assert(!document::read_mobi(illustrated.c_str(), pictures, limits, handle_image));
    assert(image_count == 2 && pictures.value == "Before [image] after\n[image]unavailable");
    fclose(container);
    Capture kindle;
    unsigned kindle_images = 0;
    auto kindle_image = [&](document::FileImage image) {
        assert(image.length == (kindle_images ? 8 : 4));
        ++kindle_images;
        return document::ImageResult::Inserted;
    };
    assert(!document::read_mobi((root+"Illustrated.azw3").c_str(), kindle, limits, kindle_image));
    assert(kindle_images == 2 && kindle.value.find("unavailable") != std::string::npos);
    auto unused = [](document::FileImage) { return document::ImageResult::Unavailable; };
    Capture rejected;
    assert(document::read_mobi((root+"IllustratedEncrypted.mobi").c_str(), rejected, limits, unused) == document::Encrypted);
    assert(document::read_mobi((root+"IllustratedBadTrailer.mobi").c_str(), rejected, limits, unused) == document::Invalid);
    using document::mobi_records::image_index;
    assert(image_index("", "00017") == 17 && image_index("kindle:embed:001A?mime=image/jpeg", "") == 42);
    assert(!image_index("kindle:embed:00AA", "invalid") && !image_index("http://never-open/01.jpg", ""));
    for (const char *ext : {"mobi", "PRC", "PDB", "AZW", "AZW3"})
        assert(document_format((std::string("Book.")+ext).c_str()) == FORMAT_MOBI);
    std::cout << "PalmDOC/MOBI text, compression, encoding and rejection tests passed\n";
}
