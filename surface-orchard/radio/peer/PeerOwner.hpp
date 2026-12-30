// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#if defined(ORCHARD_PEER_TRY_SESSION) && !defined(ORCHARD_PEER_TRY_PUBLISH)
#error "Established turns require bounded peer publication"
#endif
#if defined(ORCHARD_PEER_TRY_PUBLISH) && (!defined(ORCHARD_PEER_ADMISSION) || \
    !defined(ORCHARD_PEER_STEADY) || !defined(ORCHARD_PEER_TURNS) || !defined(ORCHARD_PEER_RELAY) || \
    !defined(ORCHARD_PEER_BIND_GUARD) || !defined(ORCHARD_PEER_EARLY_MAC))
#error "Publication requires the attended gate and staged peer worker"
#endif
#ifdef ORCHARD_PEER_ADMISSION
#include "PeerEntry.hpp"
#endif
#ifndef ORCHARD_PEER_CORE
#error "Do not publish a peer from the normal station"
#endif
#if defined(ORCHARD_PEER_START) && !defined(ORCHARD_PEER_SETUP)
#error "The delayed owner check requires the reviewed idle peer target"
#endif

#include "PeerGroups.h"
#include "PeerManagement.h"
#include "PeerObservation.h"
#ifdef ORCHARD_PEER_FOLLOW
#include "PeerFollow.h"
#endif
#include "PeerTemplate.hpp"
#ifdef ORCHARD_PEER_STANDBY
#include "PeerStandby.h"
#endif

namespace MarvellW8897MlanHost {
struct Context;
#ifdef ORCHARD_PEER_STANDBY
bool readStandby(Context *,orchard_peer_standby &);
#ifdef ORCHARD_PEER_DEMAND
bool offerPeer(Context *);
#ifdef ORCHARD_PEER_LATE
#ifdef ORCHARD_PEER_WAKE
unsigned desktopGrant(Context *,uint64_t);
#else
bool armDesktop(Context *,uint64_t);
#endif
#endif
bool canRequestPeer(Context *,bool joined);
bool requestPeer(Context *,bool joined);
#endif
#endif
bool readPeer(Context *,uint64_t,bool,orchard_peer_registration &);
bool stationPeerCurrent(Context *,const orchard_peer_registration &);
#ifdef ORCHARD_PEER_IDLE_QUERY
bool peerSyncIdle(Context *,const orchard_peer_registration &);
#ifdef ORCHARD_PEER_FOLLOW
uint32_t followHistory(Context *,uint64_t);
bool invitePeer(Context *,const orchard_peer_registration &,uint64_t,uint64_t,orchard_follow_source &);
bool selectPeer(Context *,const orchard_peer_registration &,const orchard_follow_plan *);
#ifdef ORCHARD_PEER_REPEAT
bool repeatPeer(Context *,const orchard_peer_registration &,const orchard_follow_plan *);
#endif
#endif
#endif
bool renewPeer(Context *,uint64_t,uint64_t);
bool armPeerClock(Context *,const orchard_peer_registration &);
#ifdef ORCHARD_PEER_TURNS
void acceptedPeer(Context *,const orchard_peer_registration &);
unsigned takePeerSignal(Context *,uint64_t);
#endif
uint32_t homeTurn(Context *,uint64_t,bool,bool &);
#ifdef ORCHARD_HOME_RECEIPTS
uint32_t homeReceipts(Context *,uint64_t);
#endif
bool queueObservation(Context *,const orchard_peer_registration &,const orchard_observation &,bool,
                      const orchard_local_schedule *);
bool queueConfirmation(Context *,const orchard_peer_registration &,const orchard_confirmation &);
bool queueReceipts(Context *,const orchard_peer_registration &,const orchard_station_receipts &);
bool queueWindowEnd(Context *,const orchard_peer_registration &,const orchard_local_schedule &);
bool replyPeer(Context *,const orchard_peer_registration &,orchard_sync_key,uint64_t &,orchard_sync_request *);
bool changePeer(Context *,const orchard_peer_registration &,bool,uint64_t &,const orchard_sync_request *);
bool outputPeer(Context *,const orchard_peer_registration &,mbuf_t);
bool inputPeerCurrent(Context *,const orchard_peer_registration &);
const orchard_management *beginManagement(Context *,const orchard_peer_registration &);
bool checkManagement(Context *,const orchard_peer_registration &,orchard_management_stamp &);
void endManagement(Context *);
bool groupsPeer(Context *,const orchard_peer_registration &,const orchard_groups *,uint64_t &);
orchard_change_progress peerProgress(Context *,const orchard_peer_registration &,uint64_t);
}

// One owner per controller, one attachment per power lifetime. The
// network worker pins the station and its MLAN context through retire().
// No command gate waits for that worker or for BSD registration.
class OrchardPeerOwner final {
public:
    // A read-only check of a span pinned through the whole call on this gate.
    using Admission=bool (*)(IO80211Controller *,const void *,unsigned);
    OrchardPeerOwner()=default;
    OrchardPeerOwner(const OrchardPeerOwner &)=delete;
    OrchardPeerOwner &operator=(const OrchardPeerOwner &)=delete;

    // Wi-Fi work queue.
    bool prepare(MarvellW8897Controller *,uint64_t,OrchardPeerCall *,Admission);
    bool witness();
    bool observe(const orchard_observation &,bool bracketed=false,const orchard_local_schedule *clock=nullptr);
    bool windowEnd(const orchard_local_schedule &);
    bool confirm(const orchard_confirmation &);
    bool receipts(const orchard_station_receipts &);
    // One confirmed action, then one request for clock calibration.
    bool management();
    // Synchronous trampoline from the retained, off-gate peer worker.
    bool dispatchManagement(MarvellW8897Controller *,MarvellW8897MlanHost::Context *,uint64_t);
#ifdef ORCHARD_PEER_TRY_SESSION
    enum class Refresh { refused, waiting, claimed, occupied };
    Refresh admittedDispatch(MarvellW8897Controller *,MarvellW8897MlanHost::Context *,
                             uint64_t,OrchardPeerEntry &,bool);
#else
    enum class Refresh { refused, waiting, claimed };
#endif
    Refresh refreshCapabilities(MarvellW8897Controller *,MarvellW8897MlanHost::Context *,uint64_t);
    // Only in the isolated controller. Does not create an interface,
    // authorize a request, start a dwell or change station capabilities.
    unsigned peerChannel(IO80211SkywalkInterface *);
#ifdef ORCHARD_PEER_STANDBY
    unsigned advertisedChannel(IO80211SkywalkInterface *,bool *standby=nullptr);
#else
    unsigned advertisedChannel(IO80211SkywalkInterface *);
#endif
    IOReturn create(IO80211SkywalkInterface *,apple80211_virt_if_create_data *);
    bool queueChange(orchard_sync_key,const void *,unsigned,uint64_t &);
    orchard_change_progress progress(uint64_t);
    // Gate-only. The dispatcher owns one non-reusable handle per original
    // operation, never a user address or a second invocation of the setter.
    class Update final {
        friend class OrchardPeerOwner;
        const OrchardPeerOwner *owner=nullptr;
        uint64_t serial=0,stationID=0,peerID=0;
    public:
        Update()=default;
        Update(const Update &)=delete;
        Update &operator=(const Update &)=delete;
    };
    enum class Result { invalid, waiting, applied };
    bool submit(Update &,const orchard_sync_request &);
    Result complete(const Update &);
    bool abandon(const Update &);
    bool read(orchard_sync_key,orchard_sync_request &);
    // Control data only. A ticket authorizes one bounded local copy,
    // never an action frame or an availability window.
    bool stageTemplate(OrchardPeerTemplate::Ticket &,const OrchardPeerTemplate::Payload &);
    bool takeTemplate(const OrchardPeerTemplate::Ticket &,OrchardPeerTemplate::Payload &);
    bool stageIndication(OrchardPeerIndication::Ticket &,const OrchardPeerIndication::Payload &);
    bool takeIndication(const OrchardPeerIndication::Ticket &,OrchardPeerIndication::Payload &);
    bool stop();
    bool retire();
    // The controller pins its three loops, host and call storage until done.
    // One turn on initial proof, BSD publication, or teardown notification.
    struct Start {
        uint64_t token;
        OrchardPeerCall *call;
        Admission check;
    };
#ifdef ORCHARD_PEER_ADMISSION
    enum class Advance { rejected, waiting, renewing, draining, done, occupied, parked, unentered };
    Advance advance(MarvellW8897Controller *,const Start *,bool shutdown=false,OrchardPeerEntry *entry=nullptr);
#else
    enum class Advance { rejected, waiting, renewing, draining, done, occupied, parked };
    Advance advance(MarvellW8897Controller *,const Start *,bool shutdown=false);
#endif
    // One serialized network worker. The host owner must hold the original
    // Context and controller through a final done, including on errors.
    Advance service(MarvellW8897Controller *,MarvellW8897MlanHost::Context *,
                    uint64_t token,bool shutdown=false);
#ifdef ORCHARD_PEER_STANDBY
#ifdef ORCHARD_PEER_ADMISSION
    Advance attendedService(MarvellW8897Controller *,MarvellW8897MlanHost::Context *,uint64_t,bool,OrchardPeerEntry &);
#else
    Advance standbyService(MarvellW8897Controller *,MarvellW8897MlanHost::Context *,bool);
#endif
    IOReturn typedStandby(IO80211SkywalkInterface *,apple80211_virt_if_create_data &);
#endif
    void endAdmission() { __atomic_store_n(&closing,true,__ATOMIC_RELEASE); }
    // A trusted dispatcher supplies a normalized, kernel-owned operation.
    // No apple80211req, user pointer, arbitrary size or address is accepted.
    class Creation final {
        friend class OrchardPeerOwner;
        const orchard_peer_registration link;
        apple80211_virt_if_create_data body;
        bool used=false,returned=false;
    public:
        Creation(const orchard_peer_registration &r,const apple80211_virt_if_create_data &input)
            : link(r),body(input) {}
        Creation(const Creation &)=delete;
        Creation &operator=(const Creation &)=delete;
        const char *name() const { return returned ? reinterpret_cast<const char *>(body.bsd_name) : nullptr; }
    };
    IOReturn submit(IO80211SkywalkInterface *,Creation &);
    // Only the synchronous typed IO80211InfraProtocol method. Never use
    // a BSD envelope, an opaque ioctl argument or a saved address here.
    IOReturn typedCreation(IO80211SkywalkInterface *,apple80211_virt_if_create_data &);
    // Historical observations, not current state or authority. Never
    // retain a request, address, caller or timing sample for diagnostics.
    enum class CreationBit : uint32_t {
        offered=1, entered=2, notReady=4, otherRole=8, noPair=16,
        tooLate=32, differentAddress=64, denied=128, nameReturned=256
    };
    uint32_t creationHistory() const { return __atomic_load_n(&history,__ATOMIC_RELAXED); }
#ifdef ORCHARD_PEER_START
    uint32_t startHistory() const { return __atomic_load_n(&startStep,__ATOMIC_RELAXED); }
#endif
#ifdef ORCHARD_PEER_RELAY
    uint32_t bindHistory() const { return __atomic_load_n(&bindStep,__ATOMIC_ACQUIRE); }
#endif
#ifdef ORCHARD_PEER_SETUP
    uint32_t setupHistory() const { return __atomic_load_n(&preferences,__ATOMIC_RELAXED); }
#endif
    // Serialized worker, outside both command gates.
    bool publish();
    bool refresh();
    bool disconnect();
    // Synchronous main worker only. Never save a packet or check callback.
    bool input(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,
               const uint8_t *,unsigned,int (*)(void *),void *);
    // Synchronous client factory during IONetworkController::attachInterface.
    bool offer(IONetworkInterface *&);

    struct Hold { bool valid=false; };
    bool writable(const void *,unsigned);
    bool snapshot(orchard_peer_registration &);
    bool acquire(const orchard_peer_registration &,Hold &);
    bool inspect(Hold &,orchard::wifi::PeerPortReport &);
    bool review(Hold &,const orchard_peer_registration &);
    bool commit(Hold &);
    void cancel(Hold &hold) { hold.valid=false; }
    bool stopping() const { return __atomic_load_n(&closing,__ATOMIC_ACQUIRE); }
private:
    enum class Cache { idle, offering, current, withdrawing, unconfirmed };
    struct {
        Cache phase=Cache::idle;
        thread_t caller=nullptr;
        bool answered=false,duplicate=false;
#ifdef ORCHARD_PEER_STANDBY
        bool standby=false;
#endif
    } cache;
    unsigned checkedChannel(IO80211SkywalkInterface *);
#ifdef ORCHARD_PEER_STANDBY
    bool cacheMatches(unsigned,bool retiring=false,bool standby=false);
#else
    bool cacheMatches(unsigned,bool retiring=false);
#endif
    bool publishCapabilities(bool &waiting);
    bool withdrawCapabilities();
#ifdef ORCHARD_PEER_TRY_SESSION
    bool dispatch(MarvellW8897Controller *,MarvellW8897MlanHost::Context *,uint64_t,bool *,
                  OrchardPeerEntry *entry=nullptr,bool *occupied=nullptr);
#else
    bool dispatch(MarvellW8897Controller *,MarvellW8897MlanHost::Context *,uint64_t,bool *);
#endif
    enum class Stage { idle, staged, failed, waiting, observed, checking, stopped, detached, retired, parked };
#ifdef ORCHARD_PEER_STANDBY
    struct {
        orchard_peer_standby seed{};
        orchard_peer_standby associated{};
        uint64_t created=0;
    } park;
    bool inactivePort() const { return park.created && !generation; }
    static bool currentStandby(IO80211Controller *,const orchard_peer_standby &,orchard_peer_standby *);
#ifdef ORCHARD_PEER_IDLE_QUERY
    static bool idleStandby(IO80211Controller *,IO80211SkywalkInterface *,uint32_t);
#ifdef ORCHARD_PEER_INTENT
    bool listenStandby();
#endif
#endif
    bool attachPeer(MarvellW8897Controller *,uint64_t,OrchardPeerCall *,Admission,bool);
    bool checkStandby(uint64_t);
    bool standbyAvailable(IO80211SkywalkInterface *);
#ifdef ORCHARD_PEER_DEMAND
    class Guard;
    IOReturn nameStandby(IO80211SkywalkInterface *,apple80211_virt_if_create_data &,bool,const Guard &);
#endif
    bool activateStandby(unsigned,bool &);
#ifdef ORCHARD_PEER_ADMISSION
#ifdef ORCHARD_PEER_TRY_PUBLISH
    bool mayEnter(const Start *) const;
#endif
    Advance servicePort(MarvellW8897Controller *,MarvellW8897MlanHost::Context *,uint64_t,bool,bool,
                        OrchardPeerEntry *entry=nullptr);
#else
    Advance servicePort(MarvellW8897Controller *,MarvellW8897MlanHost::Context *,uint64_t,bool,bool);
#endif
#endif
    // IOKit can reenter while preparing or terminating an interface.
    // An interrupting stop latches closing; the original worker drains.
    class Guard {
        bool *flag;
    public:
        explicit Guard(bool &f):flag(__atomic_exchange_n(&f,true,__ATOMIC_ACQ_REL) ? nullptr : &f) {}
        ~Guard() { if (flag) __atomic_store_n(flag,false,__ATOMIC_RELEASE); }
        Guard(const Guard &)=delete;
        Guard &operator=(const Guard &)=delete;
        explicit operator bool() const { return flag!=nullptr; }
    };
    uint32_t history=0;
    // Last completed step of the single attachment. Never used to grant access.
    enum class Startup : uint32_t {
        admitted=1, configured, attached, registered, allocated, started,
        verified, port, network, published, witnessed
    };
#ifdef ORCHARD_PEER_RELAY
    uint32_t bindStep=0;
#endif
#ifdef ORCHARD_PEER_START
    uint32_t startStep=0;
    void reached(Startup step) { __atomic_store_n(&startStep,uint32_t(step),__ATOMIC_RELAXED); }
#else
    void reached(Startup) {}
#endif
#ifdef ORCHARD_PEER_SETUP
    uint32_t preferences=0;
#ifdef ORCHARD_PEER_FOLLOW
    thread_t delivering=nullptr;
#endif
#endif
    void note(CreationBit bit) { __atomic_fetch_or(&history,uint32_t(bit),__ATOMIC_RELAXED); }
    static uint64_t timeNS();
    bool publishing(uint64_t now) const {
#ifdef ORCHARD_PEER_STANDBY
        if (inactivePort()) return now>=park.created && now-park.created<5000000000ULL;
#endif
        return initial.sampled_ns && now>=initial.sampled_ns && now-initial.sampled_ns<5000000000ULL;
    }
    bool creating(uint64_t now) const { return bound && now>=bound && now-bound<100000000; }
    static bool current(IO80211Controller *,const orchard_peer_registration &);
    bool connected() const;
    bool valid() const;
    bool startSkywalk();
    void releaseSkywalk();
#ifdef ORCHARD_CONTROLLER_PEER
    bool associateController();
    bool unpublishController();
    bool controllerCurrent() const;
#endif
    bool matches(orchard::wifi::PeerPortReport &);
    bool enqueueTiming(orchard_sync_key,const void *,unsigned,uint64_t &);
    orchard_change_progress poll(uint64_t);
    bool owns(const Update &) const;
    void discardChange(bool);
    bool canDispatch() const;
    template<class Slot,class Submit>
    bool stageMessage(Slot &,typename Slot::Ticket &,const typename Slot::Payload &,Submit);
    template<class Slot,class Check>
    bool takeMessage(Slot &,const typename Slot::Ticket &,typename Slot::Payload &,Check);
    static bool ownsCreation(IO80211Controller *,const void *,unsigned);
    IOReturn finishCreation(IO80211SkywalkInterface *,Creation &,apple80211_virt_if_create_data *);
    struct Task {
        MarvellW8897Controller *controller=nullptr;
        MarvellW8897MlanHost::Context *context=nullptr;
        IO80211SkywalkInterface *infra=nullptr;
        IO80211WorkQueue *wifi=nullptr;
        IOWorkLoop *net=nullptr,*irq=nullptr;
        uint64_t token=0;
        OrchardPeerCall call;
        Advance last=Advance::rejected;
        bool worker=false;
#ifdef ORCHARD_PEER_TURNS
        // Pin the task across runAction without occupying the family
        // request turn while waiting to enter the Wi-Fi gate.
        bool serial=false;
#endif
#ifdef ORCHARD_PEER_STATION
        bool namedByFamily=false;
#endif
#ifdef ORCHARD_CONTROLLER_PEER
        enum class Reference { none, observed, installed, clearing, released };
        Reference reference=Reference::none;
#endif
        thread_t writer=nullptr;
        apple80211_virt_if_create_data command{};
    } task;
    alignas(8) orchard_sync_request record{};
    uint64_t serial=0,pending=0;
    Stage stage=Stage::idle;
    bool busy=false,progressing=false,closing=false,attached=false,started=false,network=false,requested=false;
    bool offered=false,claimed=false;
    thread_t actor=nullptr;
    MarvellW8897Controller *card=nullptr;
    IO80211WorkQueue *queue=nullptr;
    IO80211SkywalkInterface *station=nullptr;
    MarvellW8897MlanHost::Context *host=nullptr;
    OrchardPeerInterface *peer=nullptr;
    OrchardPeerPort *port=nullptr;
    OrchardPeerCallbacks callbacks{};
    Admission accepts=nullptr;
    orchard_peer_registration initial{};
    orchard::wifi::PeerPortReport assigned{};
    uint64_t generation=0,bound=0;
};
