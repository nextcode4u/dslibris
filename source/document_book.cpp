// SPDX-License-Identifier: MIT
#ifdef DSL_DOCUMENTS
#include "document_book.h"
#include "document.h"
#include "book.h"
#include "app.h"
#include "document/html.h"
#include <unzip.h>
#include <algorithm>
#include <memory>
#include <sys/stat.h>

namespace {
class BookOutput : public document::Output {
    Book *book;
    Text *text;
public:
    explicit BookOutput(Book *book) : book(book), text(book->GetApp()->ts) {}
    unsigned advance(uint32_t code, bool bold, bool italic) override {
        text->SetStyle(bold ? (italic ? TEXT_STYLE_BOLDITALIC : TEXT_STYLE_BOLD)
                            : (italic ? TEXT_STYLE_ITALIC : TEXT_STYLE_REGULAR));
        return text->GetAdvance(code);
    }
    bool page(const char *data, size_t length) override {
        if (length > 65535) return false;
        return book->AppendPage()->SetBuffer((u8*)data, length) == 0;
    }
};

struct PageSpace {
    int width, height, usable, step;
    explicit PageSpace(Text *text)
        : width(text->display.width - text->margin.left - text->margin.right),
          height(text->GetHeight()), usable(text->display.height - text->margin.bottom - text->margin.top),
          step(height * std::max(1, text->linespacing)) {}
    bool valid() const { return step > 0 && width > 0 && usable >= height; }
    unsigned rows() const { return (usable - height) / step + 1; }
    unsigned image_height() const { return std::min<unsigned>(usable, rows() * step); }
};

using document::ImageResult;
class Illustrations {
    Book *book;
    PageSpace space;
    document::Layout &layout;
    unsigned limit;
public:
    Illustrations(Book *book, PageSpace space, document::Layout &layout, bool dsi)
        : book(book), space(space), layout(layout), limit(dsi ? 1024 : 256) {}

    template<typename Probe>
    ImageResult add(epub_image::Reference image, Probe probe) {
        auto &references = book->Illustrations();
        auto found = std::find_if(references.begin(), references.end(), [&](const auto &ref) {
            return ref.member == image.member && ref.file_offset == image.file_offset &&
                   bool(ref.file_bytes) == bool(image.file_bytes);
        });
        size_t index = found - references.begin();
        if (found == references.end()) {
            if (references.size() >= limit || !probe(image)) return ImageResult::Unavailable;
            epub_image::fit(image.width, image.height, space.width, space.image_height());
            references.push_back(std::move(image));
        }
        unsigned reserved = (references[index].height + space.step - 1) / space.step;
        return layout.illustration(index, reserved) ? ImageResult::Inserted : ImageResult::Failed;
    }
};
struct FileClose { void operator()(FILE *file) const { fclose(file); } };
using File = std::unique_ptr<FILE, FileClose>;

std::string parent(const std::string &path)
{
    size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? "" : path.substr(0, slash + 1);
}
}

int document_open_book(Book *book, const char *path)
{
    auto *text = book->GetApp()->ts;
    bool dsi = isDSiMode();
    document::Limits limits{dsi ? 8u*1024*1024 : 2u*1024*1024,
                            dsi ? 2u*1024*1024 : 384u*1024, dsi ? 4096u : 1024u};
    if (book->format == FORMAT_MARKDOWN) limits.input_bytes = dsi ? 1024*1024 : 256*1024;
    // libmobi keeps record data and reconstructed markup in memory simultaneously.
    if (book->format == FORMAT_MOBI) {
        limits.input_bytes = dsi ? 1024*1024 : 256*1024;
        limits.output_bytes = dsi ? 2*1024*1024 : 384*1024;
    }
    PageSpace space(text);
    if (!space.valid()) return document::LayoutError;
    BookOutput output(book);
    document::Layout layout(output, space.width, space.rows(), limits);
    Illustrations illustrations(book, space, layout, dsi);
    epub_image::Archive zip(dsi);
    bool zip_ready = false;
    auto local_image = [&](const std::string &chapter, const std::string &src, bool archived) {
        std::string member;
        if (!epub_image::member_path(chapter, src, member)) return ImageResult::Unavailable;
        epub_image::Reference image{member};
        if (archived) {
            if (!zip.opened()) zip_ready = zip.open(path) && zip.index_members();
            if (!zip_ready) return ImageResult::Unavailable;
            return illustrations.add(std::move(image), [&](auto &ref) { return zip.probe(ref); });
        }
        std::string filename = parent(path) + member;
        struct stat info{};
        if (stat(filename.c_str(), &info) || !S_ISREG(info.st_mode) ||
            info.st_size <= 0 || uint64_t(info.st_size) > INT32_MAX) return ImageResult::Unavailable;
        image.file_bytes = info.st_size;
        return illustrations.add(std::move(image), [&](auto &ref) {
            File file(fopen(filename.c_str(), "rb"));
            return epub_image::probe_file(file.get(), ref, dsi);
        });
    };
    int status;
    if (book->format == FORMAT_OPF || book->format == FORMAT_OEB_ZIP
        || book->format == FORMAT_HTML_ZIP || book->format == FORMAT_TEXT_ZIP || book->format == FORMAT_PML_ZIP)
        status = document::read_package(path, book->format, layout, limits,
            [&](const std::string &chapter, const std::string &src) {
                return local_image(chapter, src, book->format != FORMAT_OPF);
            });
    else if (book->format == FORMAT_MOBI) {
        File source(fopen(path, "rb"));
        if (!source) return document::ReadError;
        status = document::read_mobi(path, layout, limits, [&](document::FileImage resource) {
            epub_image::Reference image{};
            image.file_offset = resource.offset;
            image.file_bytes = resource.length;
            if (!image.file_bytes) return ImageResult::Unavailable;
            return illustrations.add(std::move(image), [&](auto &ref) {
                return epub_image::probe_file(source.get(), ref, dsi);
            });
        });
    }
    else if (book->format == FORMAT_PDF) status = document::read_pdf(path, layout, limits);
    else if (book->format == FORMAT_FB2 || book->format == FORMAT_FB2_ZIP
             || book->format == FORMAT_DOCX || book->format == FORMAT_ODT)
        status = document::read_xml_book(path, book->format, layout, limits);
    else {
        FILE *file = fopen(path, "rb");
        if (!file) return document::ReadError;
        if (book->format == FORMAT_MARKDOWN) status = document::read_markdown(file, layout, limits,
            [&](const std::string &src) { return local_image("", src, false); });
        else if (book->format == FORMAT_XHTML) status = document::read_html(file, layout, limits,
            [&](const std::string &src, const std::string &) { return local_image("", src, false); });
        else if (book->format == FORMAT_PML) status = document::read_pml(file, layout, limits);
        else if (book->format == FORMAT_TCR) status = document::read_tcr(file, layout, limits);
        else if (book->format == FORMAT_RTF) status = document::read_rtf(file, layout, limits);
        else status = document::read_text(file, layout, limits);
        fclose(file);
    }
    int layout_status = layout.finish();
    text->SetStyle(TEXT_STYLE_REGULAR);
    if (status || layout_status) {
        book->Close();
        // A sink's own memory-limit failure is more useful than a parser abort.
        return layout_status == document::TooLarge ? layout_status : status ? status : layout_status;
    }
    return 0;
}
int document_open_illustrated_epub(Book *book, void *zip, const char *path,
                                    const std::vector<std::string> &chapters)
{
    auto *text = book->GetApp()->ts;
    const bool dsi = isDSiMode();
    document::Limits limits{dsi ? 8u * 1024u * 1024u : 2u * 1024u * 1024u,
                            dsi ? 2u * 1024u * 1024u : 384u * 1024u, dsi ? 4096u : 1024u};
    PageSpace space(text);
    if (!space.valid()) return document::LayoutError;
    BookOutput output(book);
    document::Layout layout(output, space.width, space.rows(), limits);
    Illustrations illustrations(book, space, layout, dsi);
    epub_image::Archive archive(dsi);
    if (!archive.open(path)) return document::ReadError;
    if (!archive.index_members()) return document::Invalid;
    auto image = [&](const std::string &chapter, const std::string &src) {
        std::string member;
        if (!epub_image::member_path(chapter, src, member)) return ImageResult::Unavailable;
        return illustrations.add(epub_image::Reference{std::move(member)},
                                 [&](auto &ref) { return archive.probe(ref); });
    };

    size_t remaining = limits.input_bytes;
    int status = document::Ok;
    for (const auto &chapter : chapters) {
        unz_file_info info{};
        if (!archive.locate(zip, chapter) ||
            unzGetCurrentFileInfo(zip, &info, nullptr, 0, nullptr, 0, nullptr, 0) != UNZ_OK) {
            status = document::Invalid;
            break;
        }
        if (info.flag & 1) { status = document::Encrypted; break; }
        if (info.uncompressed_size > remaining || info.uncompressed_size > (dsi ? 1024u : 384u) * 1024u) {
            status = document::TooLarge;
            break;
        }
        if (unzOpenCurrentFile(zip) != UNZ_OK) { status = document::Invalid; break; }
        std::string data;
        char chunk[4096];
        int got;
        while ((got = unzReadCurrentFile(zip, chunk, sizeof chunk)) > 0) {
            if (data.size() + got > info.uncompressed_size) break;
            data.append(chunk, got);
        }
        if (unzCloseCurrentFile(zip) != UNZ_OK || got != 0 || data.size() != info.uncompressed_size) {
            status = document::Invalid;
            break;
        }
        remaining -= data.size();
        status = document::read_html_data(data.data(), data.size(), layout, limits, document::Encoding::Utf8,
                                          true, [&](const std::string &src, const std::string &) { return image(chapter, src); });
        if (status || !layout.section_break()) {
            if (!status) status = document::LayoutError;
            break;
        }
    }
    auto layout_status = layout.finish();
    text->SetStyle(TEXT_STYLE_REGULAR);
    if (status || layout_status) book->Close();
    return layout_status == document::TooLarge ? layout_status : status ? status : layout_status;
}
#endif
