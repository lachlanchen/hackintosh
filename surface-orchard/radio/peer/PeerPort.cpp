// SPDX-License-Identifier: GPL-2.0-only
#include "PeerVirtual.hpp"
#include <IOKit/network/IOOutputQueue.h>
#include <net/if.h>
#include <sys/sockio.h>
#include <sys/kpi_mbuf.h>
#include "PeerGroupBSD.hpp"
#include "PeerPort.hpp"
OSDefineMetaClassAndStructors(OrchardPeerPort, IOEthernetInterface)
#include "PeerPort.inc"
