// SPDX-License-Identifier: GPL-2.0-only
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <strings.h>

extern "C" {
#include "mlan.h"
void *radio_fixture(unsigned);
mlan_status radio_reply(pmlan_ioctl_req, unsigned, unsigned);
}
using thread_call_t = unsigned *;
static void thread_call_enter(thread_call_t p) { ++*p; }
#include "NativePower.inc"

int main() {
    unsigned accepted = 0, refused = 0;
    for (unsigned cache = 0; cache < 2; ++cache) {
        for (unsigned target = 0; target < 2; ++target) {
            for (unsigned returned : {0u, 1u, 2u, 256u, 65535u}) {
                unsigned wakes = 0;
                void *adapter = radio_fixture(cache);
                RadioPower state{};
                state.expected = target;
                state.issue(adapter, &wakes, true);
                if (target != cache) {
                    assert(wakes == 1 && state.poll(adapter, &wakes) == -1);
                    assert(state.complete(&state.setRequest, radio_reply(&state.setRequest, target, target)));
                } else {
                    assert(!wakes && state.state() == RadioPower::setDone);
                }
                assert(state.poll(adapter, &wakes) == -1 && state.state() == RadioPower::reading);
                assert(wakes == (target == cache ? 1u : 2u));
                assert(state.complete(&state.readRequest, radio_reply(&state.readRequest, 0, returned)));
                const int result = state.poll(adapter, &wakes);
                assert(result == (target == returned ? int(target) : -2));
                assert(state.state() == RadioPower::idle);
                if (result >= 0) ++accepted;
                else ++refused;
            }
        }
    }
    std::printf("NXP radio commands: %u matching GETs, %u conflicting or invalid values refused.\n",
                accepted, refused);
}
