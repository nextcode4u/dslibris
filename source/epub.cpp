/* 

dslibris - an ebook reader for the Nintendo DS.

 Copyright (C) 2007-2008 Ray Haleblian

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA 02111-1307 USA

*/

#include "epub.h"
#include "document.h"
#include "parse.h"
#include "unzip.h"
#ifdef DSL_DOCUMENTS
#include "document_book.h"
#include "epub_images.h"
#endif
#include <array>
#include <cstring>
#include <memory>
#include <strings.h>
#include <vector>

namespace {
struct Item {
    std::string id, href, type;
};

struct Package {
    std::string rootfile, title, creator;
    std::vector<std::string> context;
    std::vector<Item> manifest;
    std::vector<std::string> spine;
};

const char *attribute(const char **attributes, const char *key)
{
    for (unsigned i = 0; attributes[i]; i += 2)
        if (!strcmp(attributes[i], key)) return attributes[i + 1];
    return "";
}

const char *local_name(const char *name)
{
    const char *colon = strrchr(name, ':');
    return colon ? colon + 1 : name;
}

void container_start(void *data, const char *element, const char **attrs)
{
    auto &pkg = *static_cast<Package *>(data);
    if (pkg.rootfile.empty() && !strcmp(local_name(element), "rootfile"))
        pkg.rootfile = attribute(attrs, "full-path");
}

void package_start(void *data, const char *element, const char **attrs)
{
    auto &pkg = *static_cast<Package *>(data);
    const std::string name = local_name(element);
    if (!pkg.context.empty()) {
        const auto &parent = pkg.context.back();
        if (name == "item" && parent == "manifest")
            pkg.manifest.push_back({attribute(attrs, "id"), attribute(attrs, "href"), attribute(attrs, "media-type")});
        else if (name == "itemref" && parent == "spine")
            pkg.spine.emplace_back(attribute(attrs, "idref"));
    }
    pkg.context.push_back(name);
}

void package_end(void *data, const char *)
{
    static_cast<Package *>(data)->context.pop_back();
}

void package_text(void *data, const char *text, int length)
{
    auto &pkg = *static_cast<Package *>(data);
    if (pkg.context.empty()) return;
    if (pkg.context.back() == "title") pkg.title.append(text, length);
    if (pkg.context.back() == "creator") pkg.creator.append(text, length);
}

bool parse_member(unzFile zip, const std::string &path, XML_Parser parser, size_t budget)
{
    if (unzLocateFile(zip, path.c_str(), 1) != UNZ_OK ||
        unzOpenCurrentFile(zip) != UNZ_OK) return false;
    std::array<char, 4096> chunk;
    bool ok = false;
    for (;;) {
        int got = unzReadCurrentFile(zip, chunk.data(), chunk.size());
        if (got < 0 || size_t(got) > budget) break;
        if (XML_Parse(parser, chunk.data(), got, !got) == XML_STATUS_ERROR) break;
        budget -= got;
        if (!got) { ok = true; break; }
    }
    return unzCloseCurrentFile(zip) == UNZ_OK && ok;
}

bool chapter_file(const Item &item)
{
    if (item.type == "application/xhtml+xml" || item.type == "text/html") return true;
    const char *ext = strrchr(item.href.c_str(), '.');
    return ext && (!strcasecmp(ext, ".xhtml") || !strcasecmp(ext, ".html") || !strcasecmp(ext, ".htm"));
}
}

int epub(Book *book, std::string path, bool metadataonly)
{
    const size_t xml_limit = isDSiMode() ? 2u * 1024u * 1024u : 512u * 1024u;
    std::unique_ptr<void, decltype(&unzClose)> zip(unzOpen(path.c_str()), unzClose);
    if (!zip) return document::ReadError;
    unz_global_info info{};
    if (unzGetGlobalInfo(zip.get(), &info) != UNZ_OK) return document::Invalid;
    if (info.number_entry > 4096) return document::TooLarge;

    std::unique_ptr<XML_ParserStruct, decltype(&XML_ParserFree)> parser(XML_ParserCreate(nullptr), XML_ParserFree);
    if (!parser) return document::ReadError;
    Package pkg;
    XML_SetUserData(parser.get(), &pkg);
    XML_SetStartElementHandler(parser.get(), container_start);
    if (!parse_member(zip.get(), "META-INF/container.xml", parser.get(), xml_limit) || pkg.rootfile.empty())
        return document::Invalid;
    if (!XML_ParserReset(parser.get(), nullptr)) return document::ReadError;
    XML_SetUserData(parser.get(), &pkg);
    XML_SetElementHandler(parser.get(), package_start, package_end);
    XML_SetCharacterDataHandler(parser.get(), package_text);
    if (!parse_member(zip.get(), pkg.rootfile, parser.get(), xml_limit)) return document::Invalid;

    if (metadataonly) {
        if (!pkg.title.empty()) book->SetTitle(pkg.title.c_str());
        if (!pkg.creator.empty()) book->SetAuthor(pkg.creator);
        return document::Ok;
    }

    std::vector<std::string> chapters;
    auto add = [&](const Item &item) {
        if (!chapter_file(item)) return;
        std::string member;
#ifdef DSL_DOCUMENTS
        if (!epub_image::member_path(pkg.rootfile, item.href, member)) return;
#else
        size_t slash = pkg.rootfile.find_last_of('/');
        member = (slash == std::string::npos ? "" : pkg.rootfile.substr(0, slash + 1)) + item.href;
#endif
        chapters.push_back(std::move(member));
    };
    if (pkg.spine.empty()) {
        for (const auto &item : pkg.manifest) add(item);
    } else {
        for (const auto &id : pkg.spine)
            for (const auto &item : pkg.manifest)
                if (item.id == id) { add(item); break; }
    }

#ifdef DSL_DOCUMENTS
    for (const auto &item : pkg.manifest)
        if (item.type == "image/jpeg" || item.type == "image/png")
            return document_open_illustrated_epub(book, zip.get(), path.c_str(), chapters);
#endif

    for (const auto &chapter : chapters) {
        if (!XML_ParserReset(parser.get(), nullptr)) return document::ReadError;
        parsedata_t pd;
        parse_init(&pd);
        pd.book = book;
        pd.app = book->GetApp();
        pd.ts = pd.app->ts;
        pd.prefs = pd.app->prefs;
        XML_SetUserData(parser.get(), &pd);
        XML_SetElementHandler(parser.get(), xml::book::start, xml::book::end);
        XML_SetCharacterDataHandler(parser.get(), xml::book::chardata);
        XML_SetDefaultHandler(parser.get(), xml::book::fallback);
        XML_SetProcessingInstructionHandler(parser.get(), xml::book::instruction);
        if (!parse_member(zip.get(), chapter, parser.get(), xml_limit)) return document::Invalid;
    }
    return document::Ok;
}
