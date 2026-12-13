// SPDX-License-Identifier: GPL-2.0-only
// Exercise NXP's cache, command builder and response handler. Replace only the
// command transport; the callback below must never touch PCI or the adapter.
#include <assert.h>
#include <stddef.h>
#define wlan_prepare_cmd fixture_prepare_radio
#include "mlan_misc.c"
#undef wlan_prepare_cmd

static mlan_adapter radio;
static mlan_private sta;
static HostCmd_DS_COMMAND wire;
static mlan_ioctl_req *pending;

static t_void *copy_bytes(t_void *context, t_void *dest, const t_void *src, t_u32 size, t_u32 capacity)
{
    assert(!context && size == sizeof(t_u32) && size <= capacity);
    return __builtin_memcpy(dest, src, size);
}

void *radio_fixture(unsigned cache)
{
    assert(!pending);
    sta.adapter = &radio;
    radio.priv[0] = &sta;
    radio.radio_on = cache;
    radio.callbacks.moal_memcpy_ext = copy_bytes;
    return &radio;
}

mlan_status fixture_prepare_radio(pmlan_private priv, t_u16 id, t_u16 action,
                                  t_u32 oid, t_void *request, t_void *argument)
{
    assert(!pending && priv == &sta && !oid && request && argument);
    assert(id == HostCmd_CMD_802_11_RADIO_CONTROL);
    pending = request;
    assert(action == (pending->action == MLAN_ACT_SET ? HostCmd_ACT_GEN_SET : HostCmd_ACT_GEN_GET));
    wire = (HostCmd_DS_COMMAND){0};
    mlan_status rc = wlan_cmd_802_11_radio_control(priv, &wire, action, argument);
    assert(rc == MLAN_STATUS_SUCCESS && wire.command == id);
    assert(wire.size == S_DS_GEN + sizeof(HostCmd_DS_802_11_RADIO_CONTROL));
    assert(wire.params.radio.action == action);
    return rc;
}

mlan_status mlan_ioctl(t_void *adapter, pmlan_ioctl_req req)
{
    assert(adapter == &radio && !pending && req && req->req_id == MLAN_IOCTL_RADIO_CFG);
    assert(!req->bss_index && req->buf_len == sizeof(mlan_ds_radio_cfg));
    assert(((mlan_ds_radio_cfg *)req->pbuf)->sub_command == MLAN_OID_RADIO_CTRL);
    return wlan_radio_ioctl_radio_ctl(&radio, req);
}

mlan_status radio_reply(pmlan_ioctl_req request, unsigned outgoing, unsigned returned)
{
    assert(pending && pending == request && wire.params.radio.control == outgoing);
    pending = NULL;
    wire.params.radio.control = returned;
    mlan_status rc = wlan_ret_802_11_radio_control(&sta, &wire, request);
    assert(request->data_read_written == sizeof(mlan_ds_radio_cfg));
    assert(radio.radio_on == returned);
    return rc;
}
