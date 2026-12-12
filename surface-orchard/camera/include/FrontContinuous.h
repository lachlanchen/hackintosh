#pragma once
#include "OrchardFrontVideo.h"

// New selector: one fresh frame from a session bound to the open client.
// Older clients and drivers keep the snapshot protocol.
enum { OCFrontReadLive=2, OCFrontLiveRate=24 };
