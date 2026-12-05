// SPDX-License-Identifier: MIT
#pragma once
#include <functional>
#include "document.h"
#include "text_input.h"
namespace document {
enum class ImageResult { Unavailable, Inserted, Failed };
using ImageHandler = std::function<ImageResult(const std::string &)>;
int read_html_data(const char *data, size_t size, Sink &sink, Limits limits, Encoding encoding,
                   bool honor_charset = false, const ImageHandler &images = {});
}
