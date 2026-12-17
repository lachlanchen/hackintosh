// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "../gpu/gp106/QualificationReport.h"

#ifndef ORCHARD_BOARD_WINDOW
#error "Only for the one-shot board reader"
#endif
static bool gpuFinished(QualificationReport state) {
    // InitNeeded still permits a GPU request in this build.
#ifdef ORCHARD_BOARD_AUDIT
    if (state==UnusedRetired) return true;
#endif
    return state==Released || state==UnknownEngines || state==BoardChecked || state==BoardBlocked;
}
