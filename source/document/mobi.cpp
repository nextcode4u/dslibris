// SPDX-License-Identifier: MIT
#ifdef DSL_DOCUMENTS
#include "document.h"
#include "html.h"
#include "mobi_records.h"
#include "text_input.h"
#include <mobi.h>
#include <algorithm>
#include <memory>
#include <vector>
#include <sys/stat.h>

namespace document {
namespace {
int result(MOBI_RET status)
{
    if (status == MOBI_SUCCESS) return Ok;
    if (status == MOBI_MALLOC_FAILED) return TooLarge;
    if (status == MOBI_FILE_ENCRYPTED || status == MOBI_DRM_UNSUPPORTED) return Encrypted;
    if (status == MOBI_FILE_UNSUPPORTED) return Unsupported;
    return Invalid;
}
struct FileClose { void operator()(FILE *file) const { fclose(file); } };
}
int read_mobi(const char *path, Sink &sink, Limits limits, const FileImageHandler &images)
{
    struct stat info;
    if (stat(path, &info) != 0) return ReadError;
    if (info.st_size < 78) return Invalid;
    std::unique_ptr<FILE, FileClose> file(fopen(path, "rb"));
    if (!file) return ReadError;
    if (!images && uint64_t(info.st_size) > limits.input_bytes) return TooLarge;
    std::vector<uint32_t> offsets;
    int status = mobi_records::directory(file.get(), size_t(info.st_size), offsets);
    if (status) return status;
    if (images) {
        status = mobi_records::read_classic(file.get(), offsets, sink, limits, images);
        if (status != Unsupported) return status;
    }
    if (uint64_t(info.st_size) > limits.input_bytes) return TooLarge;
    rewind(file.get());
    std::unique_ptr<MOBIData, decltype(&mobi_free)> book(mobi_init(), mobi_free);
    if (!book) return TooLarge;
    status = result(mobi_load_file(book.get(), file.get()));
    if (status) return status;
    if (!book->rh) return Invalid;
    if (mobi_is_encrypted(book.get())) return Encrypted;
    if (mobi_is_replica(book.get()) || mobi_is_dictionary(book.get())) return Unsupported;
    if (mobi_is_mobipocket(book.get()) && (!book->mh || !book->mh->text_encoding)) return Unsupported;
    size_t maximum = mobi_get_text_maxsize(book.get());
    // This allocation is additional to compressed records, markup copies and pages.
    size_t text_limit = std::min(size_t(1024*1024), limits.output_bytes) * 2;
    if (maximum == MOBI_NOTSET || maximum > text_limit || book->rh->text_length > text_limit) return TooLarge;
    if (!maximum) return NoText;
    Limits markup_limits = limits;
    markup_limits.input_bytes = text_limit;
    ImageHandler resolve;
    if (images) {
        const size_t first = mobi_get_first_resource_record(book.get());
        resolve = [&, first](const std::string &src, const std::string &recindex) {
            const size_t index = mobi_records::image_index(src, recindex);
            if (!index || first >= offsets.size() - 1 || index >= offsets.size() - first)
                return ImageResult::Unavailable;
            const size_t i = first + index - 1;
            return images({offsets[i], offsets[i + 1] - offsets[i]});
        };
    }
    if (mobi_is_kf8(book.get())) {
        std::unique_ptr<MOBIRawml, decltype(&mobi_free_rawml)> raw(mobi_init_rawml(book.get()), mobi_free_rawml);
        if (!raw) return TooLarge;
        status = result(mobi_parse_rawml_opt(raw.get(), book.get(), false, false, false));
        if (status) return status;
        size_t total = 0;
        bool found = false;
        for (MOBIPart *part = raw->markup; part; part = part->next) {
            if (part->type != T_HTML) continue;
            if (part->size > text_limit - total) return TooLarge;
            total += part->size;
            // libmobi normalizes reconstructed markup to UTF-8; ignore stale meta charset.
            status = read_html_data(reinterpret_cast<const char*>(part->data), part->size,
                                    sink, markup_limits, Encoding::Utf8, false, resolve);
            if (status) return status;
            if (!sink.newline()) return LayoutError;
            found = true;
        }
        return found ? Ok : NoText;
    }
    std::vector<char> text(maximum + 1);
    size_t length = maximum;
    status = result(mobi_get_rawml(book.get(), text.data(), &length));
    if (status) return status;
    if (!mobi_is_mobipocket(book.get()))
        return read_text_data(text.data(), length, sink, markup_limits, Encoding::Windows1252);
    Encoding encoding = *book->mh->text_encoding == MOBI_CP1252 ? Encoding::Windows1252 : Encoding::Utf8;
    return read_html_data(text.data(), length, sink, markup_limits, encoding, false, resolve);
}
}
#endif
