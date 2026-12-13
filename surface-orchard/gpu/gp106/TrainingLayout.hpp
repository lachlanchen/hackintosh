// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace orchard::pascal {
constexpr unsigned page = 4096, code = 0, constants = page, qmd = 2*page;
constexpr unsigned weights = 4*page, labels = 5*page, commands = 6*page, completion = 7*page;
constexpr unsigned bytes = 8*page, steps = 24, qmdStride = 256, rowStride = 64, pushWords = 9;
static_assert(qmd + steps*qmdStride <= weights && steps*rowStride <= page &&
              4*pushWords <= rowStride, "nonoverlapping training buffers");

namespace vm {
constexpr unsigned dataPages = bytes/page, root = dataPages, pd2 = root+1,
                   pd1 = pd2+1, pd0 = pd1+1, small = pd0+1, pages = small+1;
constexpr unsigned extent = pages*page, dmaBits = 47;
using DmaPages = uint64_t[pages];
}
}
