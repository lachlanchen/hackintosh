// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#if !defined(ORCHARD_SLOT_REHEARSAL) || !defined(ORCHARD_PEER_POLICY) || \
    !defined(ORCHARD_VISIT_REHEARSAL) || defined(ORCHARD_PEER_DEVICE)
#error "Not an on-device scheduler"
#endif

/* Single use, owned by the adapter, not the host operation pointer.
 * Both addresses stay unique even after a late or repeated completion. */
enum {
    ORCHARD_VISIT_EMPTY, ORCHARD_VISIT_SENT, ORCHARD_VISIT_REPLIED,
    ORCHARD_VISIT_RETURNED, ORCHARD_VISIT_FAILED, ORCHARD_VISIT_DRAINED
};
typedef struct {
    mlan_ioctl_req request;
    mlan_ds_radio_cfg payload;
    t_u32 phase;
} orchard_visit_cell;
typedef struct {
    orchard_visit_cell cell[2];
    const mlan_ioctl_req *origin;
    const t_u8 *body;
    t_ptr token;
    t_u32 home, channel, period, expired;
    t_u64 submitted[2], dispatched[2], limit_us[2];
} orchard_visit_wire;

enum { ORCHARD_VISIT_REJECTED, ORCHARD_VISIT_PENDING, ORCHARD_VISIT_CONFIRMED };
struct orchard_visit_evidence;
typedef struct {
    t_u64 generation, serial, period_ns;
    t_u64 low_ns, high_ns, before_ns, after_ns;
    t_u32 ppm;
} orchard_visit_edge;
typedef struct {
    t_u64 early_us, late_us, consumed_us;
    orchard_visit_edge edge;
    t_u16 advertised_home;
    t_u8 channel, returning;
} orchard_visit_notice;
int orchard_visit_observe(t_void *,t_ptr,struct orchard_visit_evidence *,orchard_visit_notice *);
int orchard_visit_submit(t_void *, const mlan_ioctl_req *, t_u32, t_u64, t_u64);
int orchard_visit_dispatch(t_void *, const mlan_buffer *);
int orchard_visit_return(t_void *, const mlan_ioctl_req *, mlan_status);
int orchard_visit_drain(t_void *, mlan_ioctl_req *, t_u32, t_u64 *);
int orchard_visit_now(t_void *, t_u64 *);
int orchard_visit_expired(t_void *);
int orchard_visit_receipt(t_void *, t_u32, t_u32, t_u64, t_u64 *);
int orchard_visit_quiet(t_void *);
int orchard_visit_poll(t_void *);
