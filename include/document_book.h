// SPDX-License-Identifier: MIT
#pragma once
class Book;
int document_open_book(Book *book, const char *path);
#include <string>
#include <vector>
int document_open_illustrated_epub(Book *book, void *zip, const char *path,
                                    const std::vector<std::string> &chapters);
