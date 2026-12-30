// SPDX-License-Identifier: MIT
// Included inside QueueWindow. This is the sole source of the training
// scheduler's BAR0 views. The worker must retain them even after a fault.
bool observed(const Backing &b,const channel::Binding &id,bool &idle,bool stopped,uint32_t expected) {
    const auto &v=transfer_.views;
    auto selected=[&] { return v.selector.words[channel::pramin::selector%page/4]==expected; };
    return pinned(b,id) && selected() && graphics_.observe(controller_.hold_,id,v.slot,v.dma,idle,stopped) &&
           pinned(b,id) && selected();
}

class Ports final : public channel::WindowProvider, public channel::FifoOwner {
    using Id=channel::Binding;
    using Page=channel::FifoPage;
    using Aperture=channel::WindowPages;
    using Fifo=channel::FifoViews;
    using Deadline=SubmissionWindow;
    QueueWindow &q;
    const Backing &b;
    const Id id;
    const Hold hold;
    const Grant grant;
    const UploadViews &v;
    mutable bool failed=false;
    bool acquired=false,inspected=false,returned=false,isolated=false;
    uint32_t image[page/4]{};

    bool lost() const { failed=true; return false; }
    bool live(const Id &binding) const {
        return !failed && !isolated && !returned && binding==id && q.pinned(b,id);
    }
    static bool exact(Page a,Page p) {
        return a.words==p.words && a.exact(p.barOffset);
    }
    Page userd() const {
        namespace p=channel::pramin;
        return {v.data.words+(id.userd&(p::span-page))/4,p::aperturePage(id.userd),page};
    }
    uint32_t window() const { return channel::pramin::window(id.userd); }
    bool healthy(bool &idle,bool stopped,uint32_t expected) const {
        return !failed && !isolated && !returned && q.observed(b,id,idle,stopped,expected);
    }
    bool sync(UploadSync action,bool stopped,uint32_t expected) {
        BarrierIO io{q,b,q.controller_.last_,&id,expected,stopped};
        return io.active() && barrier::complete(io,action,id.root) && io.active() &&
            q.owner_.synchronize(hold,grant,v,action) && io.active();
    }
    bool snapshot(channel::RunlistReading &s,uint64_t ordinal) const {
        bool idle=false;
        if (!ordinal || !healthy(idle,true,window()) || !idle) return false;
        s={id.generation,grant.ticket,ordinal,q.transfer_.list,q.graphics_.fifoRoute(),
           q.graphics_.runQueues(),idle,true};
        return true;
    }
public:
    Ports(QueueWindow &worker,const Backing &backing)
        : q(worker),b(backing),id(q.queue_.identity_),hold(q.controller_.hold_),
          grant(q.space_.grant_),v(q.transfer_.views) {}
    uint64_t nowUs() const override {
        if (live(id)) return q.controller_.last_;
        lost();
        return UINT64_MAX;
    }
    bool reserve(const Id &binding,Aperture &out) override {
        bool idle=false;
        if (acquired || !live(binding) || id.userd!=q.transfer_.userd || id.channel!=grant.channel ||
            !window() || window()!=channel::pramin::window(q.transfer_.list) ||
            !healthy(idle,true,0)) return lost();
        acquired=true;
        out={v.selector,userd(),id.generation,grant.ticket};
        return true;
    }
    bool current(const Id &binding,const Aperture &a) const override {
        if (!acquired || a.generation!=id.generation || a.ticket!=grant.ticket ||
            !exact(a.selector,v.selector) || !exact(a.data,userd()) || !live(binding)) return lost();
        bool idle=false;
        const uint32_t selected=v.selector.words[channel::pramin::selector%page/4];
        return ((selected==0 || selected==window()) && healthy(idle,false,selected)) || lost();
    }
    bool drain(const Id &binding,const Aperture &a,bool stopped) override {
        if (!current(binding,a)) return lost();
        const uint32_t before=v.selector.words[channel::pramin::selector%page/4];
        if (!stopped && (!inspected || before!=window())) return lost();
        return (sync(stopped ? UploadSync::drain : UploadSync::visibility,stopped,before) &&
                current(binding,a)) || lost();
    }
    bool release(const Id &binding) override {
        bool idle=false;
        if (!acquired || !live(binding) || !healthy(idle,true,0) ||
            !sync(UploadSync::visibility,true,0) || !sync(UploadSync::invalidate,true,0) ||
            !healthy(idle,true,0)) return lost();
        returned=true;
        return true;
    }
    void isolate(const Id &binding) override {
        if (!(id==binding) || isolated || returned) return;
        isolated=true;
        q.owner_.isolate(hold,grant);
    }
    bool resetConfirmed(const Id &binding) const override {
        return isolated && !returned && id==binding && q.owner_.resetConfirmed(hold,grant);
    }
    bool inspect(const Id &binding,Fifo &out,channel::ScheduleReadback &data) override {
        if (!acquired || inspected || !live(binding)) return lost();
        const auto *in=q.graphics_.channel();
        if (!in || !in->routing || !q.graphics_.disjoint(image,sizeof(image))) return lost();
        const auto origin=in->routing->image.ordinal;
        const Deadline deadline{nowUs(),channel::Runlist::budgetUs};
        if (origin>UINT64_MAX-2 || !snapshot(data.before,origin+1)) return lost();
        const auto *source=v.data.words+(q.transfer_.list&(channel::pramin::span-page))/4;
        for (unsigned i=0;i<page/4;++i) {
            bool idle=false;
            if (!(i%64) && (!healthy(idle,true,window()) || !deadline.open(nowUs()))) return lost();
            image[i]=source[i];
        }
        if (!snapshot(data.after,origin+2) || !deadline.open(nowUs())) return lost();
        data.page=reinterpret_cast<const uint8_t *>(image);
        data.bytes=sizeof(image);
        out={q.graphics_.fifoPage(),v.slot,id.generation,grant.ticket};
        inspected=true;
        return true;
    }
    bool current(const Id &binding,const Fifo &f) const override {
        bool idle=false;
        return (inspected && f.generation==id.generation && f.ticket==grant.ticket &&
            exact(f.global,q.graphics_.fifoPage()) && exact(f.slot,v.slot) &&
            binding==id && healthy(idle,false,window())) || lost();
    }
    bool drain(const Id &binding,const Fifo &f,bool &idle) override {
        return (current(binding,f) && healthy(idle,false,window())) || lost();
    }
    bool pause(Deadline deadline) override {
        if (!inspected || !deadline.open(nowUs())) return lost();
#ifdef KERNEL
        IODelay(2);
#endif
        return deadline.open(nowUs()) || lost();
    }
};
