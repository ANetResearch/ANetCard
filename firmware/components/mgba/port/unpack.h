/* The first game inside a ZIP file.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
struct ZipEntry { char name[128]; uint32_t size, packed, at, crc; int method; };
bool ZipFind(FILE* f, struct ZipEntry* out);
bool ZipToMemory(FILE* f, const struct ZipEntry* e, void* to);
