// Aggregate BSD counters for one named peer interface. No routing socket or packets.
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <net/if.h>
#include <net/if_mib.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

static int peer_name(const char *name) {
    if (strncmp(name, "awdl", 4) || !name[4] || strlen(name) >= IFNAMSIZ ||
        (name[4] == '0' && name[5])) return 0;
    unsigned unit = 0;
    for (const char *p = name + 4; *p; ++p) {
        if (*p < '0' || *p > '9') return 0;
        unsigned digit = (unsigned)(*p - '0');
        if (unit > ((unsigned)INT_MAX - digit) / 10) return 0;
        unit = unit * 10 + digit;
    }
    return 1;
}

static unsigned counters(const char *name, uint64_t *tx, uint64_t *rx) {
    unsigned index = if_nametoindex(name);
    if (!index || index > INT_MAX) return 0;
    int mib[] = {CTL_NET, PF_LINK, NETLINK_GENERIC, IFMIB_IFDATA, (int)index, IFDATA_GENERAL};
    struct ifmibdata sample = {0};
    size_t size = sizeof(sample);
    if (sysctl(mib, 6, &sample, &size, NULL, 0) || size != sizeof(sample) ||
        !memchr(sample.ifmd_name, 0, IFNAMSIZ) || strcmp(sample.ifmd_name, name) ||
        !(sample.ifmd_flags & IFF_UP) || if_nametoindex(name) != index) return 0;
    *tx = sample.ifmd_data.ifi_obytes;
    *rx = sample.ifmd_data.ifi_ibytes;
    return index;
}

int main(int argc, char **argv) {
    if (argc != 2 || !peer_name(argv[1])) return 77;
    uint64_t tx = 0, rx = 0;
    unsigned index = counters(argv[1], &tx, &rx);
    if (!index) return 77;
    printf("%u %" PRIu64 " %" PRIu64 "\n", index, tx, rx);
    return 0;
}
