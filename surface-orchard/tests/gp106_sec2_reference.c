/* Host comparison only. The upstream operations are extracted after
 * checking all source hashes. Synthetic cursors stand in for device I/O. */
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
#define BIT(i) (1u<<(i))
#define ARRAY_SIZE(a) ((int)(sizeof(a)/sizeof((a)[0])))
#define ALIGN(n,k) (((n)+(k)-1)&~((k)-1))
#define container_of(p,t,m) ((t *)((u8 *)(p)-offsetof(t,m)))
#define msecs_to_jiffies(n) (n)
#define FLCNQ_ERR(...) ((void)0)
#define DMEM 1
#include "queues.h"

_Static_assert(sizeof(struct nv_sec2_init_msg)==32, "GP102 init");
_Static_assert(sizeof(struct nv_sec2_acr_bootstrap_falcon_cmd)==16, "GP102 command");
_Static_assert(sizeof(struct nv_sec2_acr_bootstrap_falcon_msg)==16, "GP102 reply");
_Static_assert(NVKM_FALCON_QMGR_SEQ_NUM==16, "Falcon sequences");

struct nvkm_device { u32 raw[2], which; };
struct nvkm_subdev { struct nvkm_device *device; };
struct nvkm_acr { struct nvkm_subdev subdev; };
struct nvkm_falcon { u32 head, tail, read; };
struct manager { struct nvkm_falcon *falcon; };
struct nvkm_falcon_cmdq {
    struct manager *qmgr;
    u32 head_reg, tail_reg, offset, size;
    u8 *output, sequence;
    u32 captured[3];
};
struct nvkm_falcon_msgq {
    struct manager *qmgr;
    u32 head_reg, position, offset;
    const u8 *init;
    u32 captured[3];
};
struct sec2_ops { u8 unit_acr; };
struct nvkm_sec2 {
    const struct sec2_ops *func;
    struct nvkm_falcon falcon;
    struct nvkm_falcon_cmdq *cmdq;
    struct nvkm_falcon_msgq *msgq;
    struct { struct nvkm_subdev subdev; } engine;
};
enum nvkm_acr_lsf_id { Fecs=2, Gpccs=3 };

static void nvkm_wr32(struct nvkm_device *d, u32 reg, u32 which)
{
    assert(reg==0x100cd4 && (which==2 || which==3));
    d->which=which-2;
}
static u32 nvkm_rd32(struct nvkm_device *d, u32 reg)
{
    assert(reg==0x100cd4);
    return d->raw[d->which];
}
static u32 nvkm_falcon_rd32(struct nvkm_falcon *f, u32 reg)
{
    assert(reg<=1);
    return reg ? f->tail : f->head;
}
static void nvkm_falcon_pio_rd(struct nvkm_falcon *f, u32 zero, u32 mem, u32 addr,
                               void *p, u32 offset, u32 n)
{
    assert(!zero && mem==DMEM && !offset && n==16 && p);
    f->read=addr;
}

#define gp102_sec2_acr_bootstrap_falcon_callback NULL
static int nvkm_falcon_cmdq_send(struct nvkm_falcon_cmdq *q, struct nvfw_falcon_cmd *cmd,
                                 void *unused, void *context, unsigned timeout)
{
    assert(!unused && context && timeout==1000 && cmd->size==16);
    cmd->seq_id=q->sequence;
    cmd->ctrl_flags=CMD_FLAGS_STATUS | CMD_FLAGS_INTR;
    memcpy(q->output,cmd,cmd->size);
    // The three bytes after cmd_type are C padding; only the transport
    // we control guarantees they are initialized.
    memset(q->output+5,0,3);
    return 0;
}

static int nvkm_falcon_msgq_recv_initmsg(struct nvkm_falcon_msgq *q, void *dst, u32 n)
{
    assert(n==32);
    memcpy(dst,q->init,n);
    return 0;
}
static void nvkm_falcon_cmdq_init(struct nvkm_falcon_cmdq *q, u32 idx, u32 base, u32 size)
{
    q->captured[0]=idx; q->captured[1]=base; q->captured[2]=size;
}
static void nvkm_falcon_msgq_init(struct nvkm_falcon_msgq *q, u32 idx, u32 base, u32 size)
{
    q->captured[0]=idx; q->captured[1]=base; q->captured[2]=size;
}
#include "operations.h"

bool oracleRoom(u32 base, u32 size, u32 head, u32 tail, bool *wrap)
{
    struct nvkm_falcon falcon={.head=head, .tail=tail};
    struct manager m={&falcon};
    struct nvkm_falcon_cmdq q={.qmgr=&m, .tail_reg=1, .offset=base, .size=size};
    return nvkm_falcon_cmdq_has_room(&q,16,wrap);
}

void oracleRegion(u32 start, u32 end, u64 *a, u64 *b)
{
    struct nvkm_device dev={.raw={start,end}};
    struct nvkm_acr acr={.subdev={&dev}};
    gm200_acr_wpr_check(&acr,a,b);
}

void oracleCommand(u8 id, u8 seq, u8 *bytes)
{
    const struct sec2_ops ops={NV_SEC2_UNIT_ACR};
    struct nvkm_falcon_cmdq q={.output=bytes,.sequence=seq};
    struct nvkm_sec2 sec={.func=&ops,.cmdq=&q};
    assert(gp102_sec2_acr_bootstrap_falcon(&sec.falcon,id)==0);
}

bool oracleRead(u32 base, u32 head, u32 tail, u32 *addr)
{
    struct nvkm_falcon falcon={.head=head};
    struct manager m={&falcon};
    struct nvkm_falcon_msgq q={.qmgr=&m, .position=tail, .offset=base};
    u8 data[16];
    if (nvkm_falcon_msgq_pop(&q,data,sizeof(data))) return false;
    *addr=falcon.read;
    return true;
}

void oracleQueues(const u8 *init, u32 *out)
{
    struct nvkm_falcon_msgq mq={.init=init};
    struct nvkm_falcon_cmdq cq={0};
    struct nvkm_sec2 sec={.cmdq=&cq,.msgq=&mq};
    assert(gp102_sec2_initmsg(&sec)==0);
    memcpy(out,cq.captured,sizeof(cq.captured));
    memcpy(out+3,mq.captured,sizeof(mq.captured));
}
