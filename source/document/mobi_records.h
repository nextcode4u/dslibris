// SPDX-License-Identifier: MIT
#pragma once
#include "document.h"
#include <vector>

namespace document::mobi_records {
// The validated Palm database directory, including one final end-of-file offset.
int directory(FILE *file, size_t size, std::vector<uint32_t> &offsets);
int read_classic(FILE *file, const std::vector<uint32_t> &offsets, Sink &sink,
                 Limits limits, const FileImageHandler &images);
size_t image_index(const std::string &src, const std::string &recindex);
}
