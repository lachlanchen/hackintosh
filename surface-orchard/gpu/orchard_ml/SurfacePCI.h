#pragma once
#include <stdbool.h>
#include <stdint.h>

// IORegistry identifiers change on a detach/reattach, even at the same BDF.
typedef struct {
    uint64_t bridge, gpu;  // gpu == 0 only for a positively identified, empty RP05
    uint32_t status[2], capability[2];
} SurfacePCI;

bool readSurfacePCI(SurfacePCI *out);
