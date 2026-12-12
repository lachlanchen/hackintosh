// SPDX-License-Identifier: GPL-2.0-only
// Host-only test with no transport. Exercise the pinned MLAN receive dispatcher.
#include <assert.h>
#include <stdio.h>
#include "mlan.h"
#include "mlan_join.h"
#include "mlan_util.h"
#include "mlan_fw.h"
#include "mlan_main.h"
#include "PeerEvents.h"

static mlan_adapter adapter;
static mlan_private station, second;
static mlan_buffer packet;
static RxPD header;
static unsigned completed, received, delivered;

mlan_status wlan_11h_dfs_event_preprocessing(mlan_adapter *a)
{
    (void)a;
    assert(0 && "no regulatory events in this test");
    return MLAN_STATUS_FAILURE;
}

static mlan_status event_done(mlan_adapter *a, mlan_buffer *p, mlan_status result)
{
    assert(a == &adapter && !p && result == MLAN_STATUS_SUCCESS);
    assert(++completed == 1);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status event_received(t_void *p)
{
    assert(p == &station || p == &second);
    assert(!received && !completed);
    received = 1;
    delivered = ((mlan_private *)p)->bss_index;
    return MLAN_STATUS_SUCCESS;
}

static void events(void)
{
    const unsigned link[] = {EVENT_LINK_SENSED, EVENT_DEAUTHENTICATED, EVENT_DISASSOCIATED,
                             EVENT_LINK_LOST, EVENT_PORT_RELEASE};
    adapter.ops.event_complete = event_done;
    station.ops.process_event = second.ops.process_event = event_received;
    for (unsigned index = 0; index < 256; ++index) {
        assert(orchard_station_event(index, MLAN_EVENT_ID_DRV_CONNECTED) == (index == 0));
        assert(orchard_station_event(index, MLAN_EVENT_ID_FW_DISCONNECTED) == (index == 0));
        assert(orchard_station_event(index, MLAN_EVENT_ID_FW_PORT_RELEASE) == (index == 0));
        assert(orchard_station_event(index, MLAN_EVENT_ID_DRV_DEFER_RX_WORK));
        assert(orchard_station_event(index, MLAN_EVENT_ID_DRV_DEFER_CMDRESP));
        assert(orchard_station_event(index, MLAN_EVENT_ID_DRV_DEFER_HANDLING));
        for (unsigned number = 0; number <= BSS_NUM_MASK; ++number) {
            for (unsigned i = 0; i < sizeof(link) / sizeof(link[0]); ++i) {
                completed = received = 0;
                adapter.event_cause = (index << 24) | (number << 16) | link[i];
                mlan_status rc = wlan_process_event(&adapter);
                assert(completed == 1);
                if (number == 0 && (index == station.bss_type || index == second.bss_type)) {
                    assert(received && rc == MLAN_STATUS_SUCCESS && adapter.event_cause == link[i]);
                    assert(delivered == (index == station.bss_type ? 0u : 1u));
                } else {
                    assert(!received && rc == MLAN_STATUS_FAILURE);
                }
            }
        }
    }
    // Shared adapter work can still reach the common handler with a global tag.
    completed = received = 0;
    adapter.event_cause = 0xff000000u | EVENT_PS_AWAKE;
    assert(wlan_process_event(&adapter) == MLAN_STATUS_SUCCESS && completed == 1 && received == 1);
    puts("Passed: 20480 link-event tags, host station isolation and common work.");
}

static mlan_status release(mlan_adapter *a, mlan_buffer *p, mlan_status result)
{
    assert(a == &adapter && p == &packet);
    assert(result == (received ? MLAN_STATUS_SUCCESS : MLAN_STATUS_FAILURE));
    assert(++completed == 1);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status receive(t_void *a, mlan_buffer *p)
{
    assert(a == &adapter && p == &packet && !completed && !received);
    received = 1;
    delivered = p->bss_index;
    return release(a, p, MLAN_STATUS_SUCCESS);
}

static void test(unsigned kind, unsigned number, int expected)
{
    header.bss_type = kind;
    header.bss_num = number;
    packet.pbuf = (t_u8 *)&header;
    packet.data_len = sizeof(header);
    packet.bss_index = 99;
    completed = received = 0;
    delivered = 99;
    mlan_status result = wlan_handle_rx_packet(&adapter, &packet);
    assert(completed == 1);
    if (expected < 0) {
        assert(!received && delivered == 99 && result == MLAN_STATUS_FAILURE);
    } else {
        assert(received && delivered == (unsigned)expected && result == MLAN_STATUS_SUCCESS);
    }
}

int main(void)
{
    adapter.ops.data_complete = release;
    adapter.priv[0] = &station;
    station.bss_index = 0;
    station.bss_type = MLAN_BSS_TYPE_STA;
    station.ops.process_rx_packet = receive;
    second.bss_index = 1;
    second.bss_type = MLAN_BSS_TYPE_WIFIDIRECT;
    second.ops.process_rx_packet = receive;
    for (int dual = 0; dual <= 1; ++dual) {
        adapter.priv_num = 1 + dual;
        adapter.priv[1] = dual ? &second : NULL;
        for (unsigned type = 0; type <= 255; ++type)
            for (unsigned id = 0; id <= 255; ++id) {
                int dest = -1;
                if (!(id & BSS_NUM_MASK)) {
                    if (type == MLAN_BSS_TYPE_STA) dest = 0;
                    if (dual && type == MLAN_BSS_TYPE_WIFIDIRECT) dest = 1;
                }
                test(type, id, dest);
            }
    }
    events();
    second.bss_index = 0;
    test(second.bss_type, 0, -1);
    second.bss_index = MLAN_MAX_BSS_NUM;
    test(second.bss_type, 0, -1);
    second.bss_index = 1;
    second.ops.process_rx_packet = NULL;
    test(second.bss_type, 0, -1);
    station.ops.process_rx_packet = NULL;
    test(station.bss_type, 0, -1);
    puts("Passed: 131072 PCIe receive identities and four invalid bindings, one completion per buffer.");
}
