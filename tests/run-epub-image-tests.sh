#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
cd "$(dirname "$0")/.."
output=$(mktemp -d)
trap 'python3 -c "import shutil,sys; shutil.rmtree(sys.argv[1])" "$output"' EXIT
python3 tests/make_epub_image_fixture.py "$output/images.epub"
c++ -std=c++17 -DDSL_DOCUMENTS -DIOAPI_NO_64 -g -fsanitize=address,undefined \
    -Iinclude -Ibuild/deps-host/include -Iports/stb -Isource/document source/epub_images.cpp source/ioapi.c source/unzip.c \
    source/document/layout.cpp source/document/html.cpp source/document/entities.cpp source/document/text_input.cpp \
    tests/epub_images_test.cpp -Lbuild/deps-host/lib -lmd4c -lpng -lz -o "$output/test"
"$output/test" "$output/images.epub"
