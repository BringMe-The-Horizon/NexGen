#pragma once
// Included inside nxnet. Only actual network events advance the wire
// sequence. An unsent IPC error has no matching event on the other peer.
// release() pins at least the oldest outstanding slot, so two events
// arriving out of sequence differ by at most NX_MAX_SLOTS - 1.
struct MissionWindow {
    static_assert(NX_MAX_SLOTS < 64);
    // Keep twice the flight window. Even at 16-bit wrap, the entry one
    // lap earlier has already been replaced by a received event. Record
    // failures/non-missions as empty to make this true on a quiet front.
    Order recent[128]{};
    static unsigned index(uint16_t seq) { return unsigned(seq)&127; }
    static bool earlier(const Order& a,const Order& b) {
        return uint16_t(b.sequence-a.sequence)>0 && uint16_t(b.sequence-a.sequence)<0x8000;
    }
    struct Decision {
        bool stale=false;
        uint16_t replacement=0;
        uint32_t keepAim=0;
    };
    static bool posture(const Order& w) {
        return w.command==NX_DEPLOY && (w.operation==1 || w.operation==2);
    }
    Decision check(const Order& w) const {
        Decision d{};
        if((w.command!=NX_MISSION && !posture(w)) || !w.subject)return d;
        const bool route=w.command==NX_MISSION && (w.operation==2 || w.operation==0x77) && !(w.flags&LiveHold);
        for(int n=NX_MAX_SLOTS-1;n>=1;--n) {
            const uint16_t seq=uint16_t(w.sequence+n);
            const Order& next=recent[index(seq)];
            if(next.sequence!=seq || (next.command!=NX_MISSION && !posture(next)) || next.subject!=w.subject ||
               (next.flags&7)!=(w.flags&7))continue;
            // A target-only follow-up owns the gun, not the route. An older
            // route can still be needed unless a newer route also succeeded.
            if(route && next.operation==0x7e) {
                if(!d.keepAim)d.keepAim=next.argument;
                continue;
            }
            return {true,seq,0};
        }
        return d;
    }
    void finish(const Order& w,bool applied) {
        recent[index(w.sequence)]=applied && (w.command==NX_MISSION || posture(w)) ? w : Order{};
    }
};
struct PublishedSlots {
    uint16_t sequence=0;
    uint32_t slots[64]{};
    void record(uint32_t position) {
        slots[sequence&63]=position;
        ++sequence;
    }
    uint32_t position(uint16_t seq) const {return slots[seq&63];}
};
