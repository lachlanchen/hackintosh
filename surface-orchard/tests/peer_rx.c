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
#include "PeerLifetime.h"

static mlan_adapter adapter;
static mlan_private station, second;
static mlan_buffer packet;
static RxPD header;
static unsigned completed, received, delivered;

// Expose the file-local IOCTL entry and substitute only its queue boundary.
static HostCmd_DS_COMMAND *queued;
static mlan_status prepare_address(pmlan_private priv, t_u16 cmd, t_u16 action,
                                   t_u32 oid, t_void *request, t_void *data)
{
    assert(cmd == HostCmd_CMD_802_11_MAC_ADDRESS && !oid && !data);
    if (!queued)
        return MLAN_STATUS_FAILURE;
    return wlan_cmd_802_11_mac_address(priv, queued, action, request);
}
#define wlan_prepare_cmd prepare_address
#include "mlan_sta_ioctl.c"
#undef wlan_prepare_cmd

static unsigned copies;
static t_void *copy_checked(t_void *handle, t_void *dst, const t_void *src, t_u32 n, t_u32 cap)
{
    (void)handle;
    assert(n == MLAN_MAC_ADDR_LENGTH && n <= cap);
    ++copies;
    return __builtin_memcpy(dst, src, n);
}

static void address_replies(mlan_private *priv, mlan_private *other)
{
    struct wire {
        t_u16 length, type;
        HostCmd_DS_COMMAND cmd;
    } tx = {0}, rx = {0};
    assert(__builtin_offsetof(struct wire, cmd) == PCIE_INTF_HEADER_LEN);
    mlan_buffer send = {.pbuf = (t_u8 *)&tx};
    mlan_buffer recv = {.pbuf = (t_u8 *)&rx, .data_offset = PCIE_INTF_HEADER_LEN,
                        .total_pcie_buf_len = sizeof(rx)};
    mlan_ds_bss bss = {.sub_command = MLAN_OID_BSS_MAC_ADDR};
    mlan_ioctl_req req = {.req_id = MLAN_IOCTL_BSS, .action = MLAN_ACT_GET,
                          .bss_index = priv->bss_index, .pbuf = (t_u8 *)&bss,
                          .buf_len = sizeof(bss)};
    cmd_ctrl_node node = {.priv = priv, .cmd_no = HostCmd_CMD_802_11_MAC_ADDRESS,
                          .cmdbuf = &send, .pmbuf = &send, .respbuf = &recv, .pioctl_buf = &req};
    adapter.curr_cmd = &node;
    adapter.ops.intf_header_len = PCIE_INTF_HEADER_LEN;
    adapter.callbacks.moal_memcpy_ext = copy_checked;
    adapter.hw_status = WlanHardwareStatusReady;
    priv->adapter = other->adapter = &adapter;
    orchard_stamp(&adapter, node.orchard_cmd);
    // Use MLAN's own request builder, followed by the PCIe envelope. As in
    // wlan_process_cmdresp the reply command has already had RET_BIT removed.
    queued = &tx.cmd;
    assert(wlan_bss_ioctl_mac_address(&adapter, &req) == MLAN_STATUS_PENDING);
    tx.cmd.seq_num = HostCmd_SET_SEQ_NO_BSS_INFO(255, priv->bss_num, priv->bss_type);
    adapter.seq_num = 0;
    recv.data_len = tx.cmd.size;
    send.data_len = tx.length = tx.cmd.size + PCIE_INTF_HEADER_LEN;
    tx.type = MLAN_TYPE_CMD;
    rx = tx;
    const t_u8 addr[] = {2, 0, 0, 0, 1, (t_u8)(1 + priv->bss_index)};
    __builtin_memcpy(rx.cmd.params.mac_addr.mac_addr, addr, sizeof(addr));
    __builtin_memset(priv->curr_addr, 0, sizeof(addr));
    __builtin_memset(other->curr_addr, 0, sizeof(addr));
    copies = 0;
    for (unsigned tag = 0; tag < 65536; ++tag) {
        rx.cmd.seq_num = tag;
        if (tag == tx.cmd.seq_num)
            continue;
        assert(wlan_ret_802_11_mac_address(priv, &rx.cmd, &req) == MLAN_STATUS_FAILURE);
    }
    rx.cmd.seq_num = tx.cmd.seq_num;
#define REJECT(field, wrong) do { \
    __typeof__(field) saved = (field); (field) = (wrong); \
    assert(wlan_ret_802_11_mac_address(priv, &rx.cmd, &req) == MLAN_STATUS_FAILURE); \
    (field) = saved; \
} while (0)
    REJECT(adapter.curr_cmd, NULL);
    REJECT(adapter.priv[priv->bss_index], other);
    REJECT(adapter.priv_num, 0);
    REJECT(node.priv, other);
    REJECT(node.orchard_cmd[0], node.orchard_cmd[0] + 2);
    if (priv->bss_index) REJECT(node.orchard_cmd[1], node.orchard_cmd[1] + 2);
    REJECT(node.cmd_flag, CMD_F_CANCELED);
    REJECT(node.cmd_flag, CMD_F_HOSTCMD);
    REJECT(node.pmbuf, &recv);
    REJECT(node.pioctl_buf, NULL);
    REJECT(req.bss_index, other->bss_index);
    REJECT(req.action, MLAN_ACT_SET);
    REJECT(req.pbuf, NULL);
    REJECT(req.buf_len, sizeof(bss) - 1);
    REJECT(bss.sub_command, 0);
    REJECT(recv.pbuf, (t_u8 *)&tx);
    REJECT(recv.data_offset, 0xffffffffu);
    REJECT(recv.data_len, rx.cmd.size - 1);
    REJECT(recv.total_pcie_buf_len, tx.length - 1);
    REJECT(send.data_offset, 0xffffffffu);
    REJECT(send.data_len, tx.length + 1);
    REJECT(tx.type, 0);
    REJECT(tx.length, 0);
    REJECT(rx.length, 0);
    REJECT(tx.cmd.command, 0);
    REJECT(tx.cmd.result, 1);
    REJECT(tx.cmd.seq_num, 1);
    REJECT(rx.cmd.size, 0);
    REJECT(rx.cmd.result, 1);
    REJECT(rx.cmd.params.mac_addr.action, HostCmd_ACT_GEN_SET);
    REJECT(rx.cmd.params.mac_addr.mac_addr[0], 1);
    __builtin_memset(rx.cmd.params.mac_addr.mac_addr, 0, sizeof(addr));
    assert(wlan_ret_802_11_mac_address(priv, &rx.cmd, &req) == MLAN_STATUS_FAILURE);
    __builtin_memcpy(rx.cmd.params.mac_addr.mac_addr, addr, sizeof(addr));
    assert(wlan_ret_802_11_mac_address(other, &rx.cmd, &req) == MLAN_STATUS_FAILURE);
    assert(wlan_ret_802_11_mac_address(priv, &rx.cmd, NULL) == MLAN_STATUS_FAILURE);
    assert(!copies && !req.data_read_written);
    assert(wlan_ret_802_11_mac_address(priv, &rx.cmd, &req) == MLAN_STATUS_SUCCESS);
    assert(copies == 2 && req.data_read_written == sizeof(addr) + MLAN_SUB_COMMAND_SIZE);
    assert(!__builtin_memcmp(priv->curr_addr, addr, sizeof(addr)));
    assert(!__builtin_memcmp(&bss.param.mac_addr, addr, sizeof(addr)));
    assert(other->curr_addr[0] == 0);
    REJECT(rx.cmd.params.mac_addr.mac_addr[5], 99);
    assert(copies == 2 && !__builtin_memcmp(priv->curr_addr, addr, sizeof(addr)));

    node.pioctl_buf = NULL;
    assert(wlan_ret_802_11_mac_address(priv, &rx.cmd, NULL) == MLAN_STATUS_FAILURE);
    adapter.hw_status = WlanHardwareStatusInitializing;
    adapter.last_init_cmd = node.cmd_no;
    assert(wlan_cmd_802_11_mac_address(priv, &tx.cmd, HostCmd_ACT_GEN_GET, NULL) == MLAN_STATUS_SUCCESS);
    assert(wlan_ret_802_11_mac_address(priv, &rx.cmd, NULL) ==
           (priv->bss_index ? MLAN_STATUS_SUCCESS : MLAN_STATUS_FAILURE));
    assert(copies == 2 + priv->bss_index);
    node.pioctl_buf = &req;
    adapter.hw_status = WlanHardwareStatusReady;
    req.action = MLAN_ACT_SET;
    copies = 0;
    t_u8 *desired = (t_u8 *)&bss.param.mac_addr;
    desired[0] = 1;
    assert(wlan_bss_ioctl_mac_address(&adapter, &req) == MLAN_STATUS_FAILURE);
    desired[0] = 2;
    desired[5] = 7;
    queued = NULL;
    assert(wlan_bss_ioctl_mac_address(&adapter, &req) == MLAN_STATUS_FAILURE);
    assert(!copies && !__builtin_memcmp(priv->curr_addr, addr, sizeof(addr)));
    queued = &tx.cmd;
    assert(wlan_bss_ioctl_mac_address(&adapter, &req) == MLAN_STATUS_PENDING);
    queued = NULL;
    assert(copies == 1 && tx.cmd.params.mac_addr.mac_addr[5] == 7);
    rx = tx;
    copies = 0;
    REJECT(rx.cmd.params.mac_addr.mac_addr[5], 99);
    REJECT(desired[5], 8);
    orchard_retire(priv);
    assert(orchard_publish(priv));
    if (!priv->bss_index) assert(orchard_publish(other));
    assert(wlan_ret_802_11_mac_address(priv, &rx.cmd, &req) == MLAN_STATUS_FAILURE);
    orchard_stamp(&adapter, node.orchard_cmd);
    REJECT(node.cmd_flag, CMD_F_CANCELED);
    REJECT(rx.cmd.result, 1);
    assert(!copies && !__builtin_memcmp(priv->curr_addr, addr, sizeof(addr)));
    assert(wlan_ret_802_11_mac_address(priv, &rx.cmd, &req) == MLAN_STATUS_SUCCESS);
    assert(copies == 2 && priv->curr_addr[5] == 7 && desired[5] == 7);
    adapter.curr_cmd = NULL;
#undef REJECT
}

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
    station.adapter = second.adapter = &adapter;
    station.curr_addr[0] = 2;
    second.curr_addr[0] = 6;
    for (int dual = 0; dual <= 1; ++dual) {
        adapter.priv_num = 1 + dual;
        adapter.priv[1] = dual ? &second : NULL;
        assert(orchard_publish(dual ? &second : &station));
        orchard_stamp(&adapter, packet.orchard_rx);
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
    for (unsigned sta = 0; sta < 256; ++sta) {
        station.curr_addr[0] = sta;
        for (unsigned peer = 0; peer < 256; ++peer) {
            second.curr_addr[0] = peer;
            int valid = sta && peer && sta != peer && !((sta | peer) & 1);
            test(second.bss_type, 0, valid ? 1 : -1);
            test(station.bss_type, 0, 0);
        }
    }
    puts("Passed: 65536 address pairs isolate peer traffic without blocking station receives.");
    address_replies(&station, &second);
    address_replies(&second, &station);
    station.curr_addr[0] = 2;
    second.curr_addr[0] = 6;
    for (int i = 0; i < 2048; ++i) {
        orchard_stamp(&adapter, packet.orchard_rx);
        orchard_retire(i % 2 ? &second : &station);
        if (!(i % 2)) assert(orchard_publish(&station));
        assert(orchard_publish(&second));
        test(second.bss_type, 0, -1);
        test(station.bss_type, 0, i % 2 ? 0 : -1);
    }
    orchard_stamp(&adapter, packet.orchard_rx);
    puts("Passed: 2048 same-slot resets invalidate stale receives, preserving the continuing station.");
    puts("Passed: 131072 MAC reply tags, startup, SET echo and rejected mismatches before copy.");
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
