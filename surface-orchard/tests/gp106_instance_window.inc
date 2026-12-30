// SPDX-License-Identifier: MIT
// GPU responses only. The card does the selector changes, PDB writes,
// placement, context reads and pointer removal through its own mappings.
static struct FirstRam {
    bool active;
    unsigned fault;
    uint64_t base,root;
    unsigned flushes,evictions,invalidations,clocks;
    uint8_t *want(uint64_t address) {
        assert(address>=ap.low && address<ap.low+ap.expected.size());
        return ap.expected.data()+address-ap.low;
    }
    void begin(const Layout &l,Host &host,unsigned f) {
        *this={};
        ap={};
        ap.instance=l.banks.shadowStart+l.banks.allocationBytes;
        ap.low=ap.instance&~(pr::span-1);
        ap.ram.assign(6*pr::span,0xc7);
        ap.expected=ap.ram;
        base=ap.instance+10*4096; // instance, 64 x 512 USERD, list
        host.fb[0xc80/4]=0x18000;
        host.fb[0xcb8/4]=host.fb[0xcbc/4]=0;
        fault=f;
        fixture::bus.scratch.failReference=f==1;
        active=true;
    }
    void tick(Host &host,Stamp &stamp) {
        ++clocks;
        ap.map();
        if (ap.active && flushes==1) {
            switch (fault) {
            case 2: ++ap.control[ap.index]; break;
            case 3: ++ap.slot[2]; break;
            case 4: ap.slot[3]=1; break;
            case 5: ++stamp.generation; break;
            case 6: stamp.us=0; break;
            case 7: stamp.us+=2000000; break;
            case 8: ++host.fe[0xb00/4]; break;
            }
        }
        for (unsigned index:{0u,4u,1u}) {
            auto &word=ap.cache[index];
            if (!word) continue;
            if ((fault==9 && !index) || (fault==10 && index==4)) {
                word=4;
                return;
            }
            if (fault==11 && index==1) return; // Never completes.
            assert(word==1);
            if (!index) {
                ap.drained=true;
                ++flushes;
            }
            if (index==1) {
                assert(!ap.active);
                ++evictions;
                if (evictions==1 && fault==12) host.fb[0xc80/4]=UINT32_MAX;
                if (evictions==2 && fault==13) ap.flip(ap.instance+0x210);
                if (evictions==2 && fault==14) host.fb[0xc80/4]=0;
                if (evictions==3 && fault==15) ap.flip(root+4096);
                if (evictions==4 && fault==16) ap.flip(base+0x1c);
                if (evictions==5 && fault==17) ap.flip(ap.instance+0x214);
                if (evictions==6 && fault==18) ++host.fe[0xb00/4];
                if (evictions==7 && fault==19) ap.flip(base+0x80000+imageBytes-1);
                if (evictions==8 && fault==20) ap.flip(ap.instance+0x214);
                if (evictions==8 && fault==21) host.fb[0xc80/4]=0x8000;
                if (evictions==6 && fault==22) stamp.us+=20000;
                if (evictions==7 && fault==23) ap.flip(ap.instance+0x200);
                if (evictions==4 && fault==25) ap.flip(root);
                if (evictions==5 && fault==26) ap.flip(root+4096);
                if (evictions==6 && fault==27) ap.flip(root+6*4096);
                if (evictions==7 && fault==28) ap.flip(root+6*4096+7);
                if (evictions==8 && fault==29) ap.flip(root+4095);
            }
            word=0;
        }
        if (host.fb[0xcbc/4]) {
            assert(!ap.active && host.fb[0xcbc/4]==0x80000001 && invalidations<2);
            uint64_t tree=0;
            std::memcpy(&tree,ap.at(ap.instance+0x200),8);
            assert((tree&4095)==0xc00);
            root=tree&~uint64_t(4095);
            assert(root>base && host.fb[0xcb8/4]==root>>8);
            host.fb[0xcbc/4]=host.fb[0xcb8/4]=0;
            ++invalidations;
        }
        if (txn.n==20 && !txn.phase) {
            assert(invalidations==1 && !ap.active && evictions==3);
            txn.phase=1;
        }
        if (txn.n==21 && txn.phase==1) {
            assert(!ap.active && evictions==5);
            txn.phase=2;
        }
        if (txn.n==24 && txn.phase==2) {
            assert(!ap.active && !(host.fe[0xb00/4]>>31));
            auto *saved=ap.at(base+0x80000);
            for (size_t i=0x100;fault!=24 && i<imageBytes;i+=1031)
                saved[i]=want(base+0x80000)[i]=uint8_t(7+i/1031);
            txn.phase=3;
        }
    }
    void checkRoot(const init::Input &in) {
        assert(root && !ap.active && in.channel.slots.instanceVram==ap.instance);
        frame::Placement p{};
        graph::Workspace w{};
        assert(in.arena.initial(in.grant,in.channel,in.binding,p,w));
        assert(p.temporary.offset==root && p.storage.scratch.offset==base &&
               p.storage.scratch.bytes==0x80000+imageBytes);
        assert(init::encode(in,initial1));
        std::memcpy(want(ap.instance),initial1.instance,4096);
        std::memset(want(ap.instance+4096),0,p.workspace.offset-ap.instance-4096);
        std::memset(want(p.workspace.offset+w.tables*4096),0,w.buffers.patch.va-w.buffers.pagePool.va);
        std::memcpy(want(root),initial1.tables,p.temporary.bytes);
        assert(ap.expected==ap.ram);
        want(base)[0x1c]=1;
        std::memset(want(ap.instance+0x210),0,8);
    }
    void finish(const graph::Input &in) {
        assert(active && txn.phase==3 && !ap.active && !ap.control[ap.index] &&
               evictions==8 && invalidations==2 && ap.expected==ap.ram);
        assert(in.golden.bytes==imageBytes &&
               !std::memcmp(in.golden.data,ap.at(base+0x80000),imageBytes));
        ap.fromFecs=true;
        active=false;
        std::printf("First context: %u checks, %u drains, %u writebacks, two local invalidations, %zu saved bytes. RAM only.\n",
                    clocks,flushes,evictions,imageBytes);
    }
} ram;
