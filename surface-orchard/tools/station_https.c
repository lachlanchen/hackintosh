// One explicit IPv4 test. Do not inherit proxies, follow redirects or print addresses.
#include <arpa/inet.h>
#include <curl/curl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

struct path {
    const char *name;
    unsigned int index;
    struct in_addr address;
    unsigned int bindings;
};

static int usable(struct in_addr addr) {
    uint32_t ip = ntohl(addr.s_addr);
    return (ip >> 24) != 0 && (ip >> 24) != 127 && (ip >> 16) != 0xa9fe && (ip >> 24) < 224;
}

static int same_path(const struct path *p, const struct ifaddrs *list) {
    int matches = 0;
    for (const struct ifaddrs *i = list; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET ||
            i->ifa_addr->sa_len < sizeof(struct sockaddr_in)) continue;
        const struct sockaddr_in *s = (const struct sockaddr_in *)i->ifa_addr;
        if (s->sin_addr.s_addr != p->address.s_addr) continue;
        if (!i->ifa_name || strcmp(i->ifa_name, p->name) ||
            (i->ifa_flags & (IFF_UP | IFF_RUNNING)) != (IFF_UP | IFF_RUNNING)) return 0;
        matches++;
    }
    return matches == 1;
}

static int current(const struct path *p) {
    struct ifaddrs *list = NULL;
    if (!p->index || p->index != if_nametoindex(p->name) ||
        !usable(p->address) || getifaddrs(&list)) return 0;
    int found = same_path(p, list);
    freeifaddrs(list);
    return found;
}

static int pin(int fd, unsigned int index) {
    unsigned int actual = 0;
    socklen_t size = sizeof(actual);
    return index && !setsockopt(fd, IPPROTO_IP, IP_BOUND_IF, &index, sizeof(index)) &&
           !getsockopt(fd, IPPROTO_IP, IP_BOUND_IF, &actual, &size) &&
           size == sizeof(actual) && actual == index;
}

static int before_connect(void *data, curl_socket_t fd, curlsocktype purpose) {
    struct path *p = data;
    if (purpose != CURLSOCKTYPE_IPCXN || !current(p) || !pin(fd, p->index))
        return CURL_SOCKOPT_ERROR;
    p->bindings++;
    return CURL_SOCKOPT_OK;
}

static size_t discard(char *data, size_t size, size_t count, void *context) {
    (void)data;
    size_t *used = context;
    if (!size || count > (4096 - *used) / size) return 0;
    *used += count * size;
    return count * size;
}

// Report the highest observed stage, not the network or a guessed cause.
// A zero duration does not prove that a handshake failed.
static const char *failure(CURLcode result, unsigned bindings, double tcp, double tls, long code) {
    if (result == CURLE_COULDNT_RESOLVE_HOST) return "system name resolution failed";
    if (!bindings) return "no confirmed interface binding";
    if (result == CURLE_PEER_FAILED_VERIFICATION) return "TLS peer verification failed";
    if (result == CURLE_SSL_CONNECT_ERROR) return "TLS negotiation failed";
    if (code) return code == 200 ? "HTTP 200 but response or path check failed" :
                                 "HTTP response other than 200";
    if (tls > 0) return "TLS completed; no HTTP status";
    if (tcp > 0) return "TCP completed; TLS not confirmed";
    if (result == CURLE_COULDNT_CONNECT) return "TCP connection failed";
    if (result == CURLE_OPERATION_TIMEDOUT) return "timeout; TCP not confirmed";
    return "bound socket; TCP not confirmed";
}

#ifndef ORCHARD_STATION_TEST
static int probe(CURL *client, struct path *p) {
    size_t bytes = 0;
    char *local = NULL;
    long code = 0;
    struct in_addr source = {0};
#define OPTION(key, value) do { if (curl_easy_setopt(client, CURLOPT_##key, value) != CURLE_OK) return 0; } while (0)
    OPTION(URL, "https://www.apple.com/library/test/success.html");
    OPTION(PROXY, "");
    OPTION(IPRESOLVE, CURL_IPRESOLVE_V4);
    OPTION(FOLLOWLOCATION, 0L);
    OPTION(SSL_VERIFYPEER, 1L);
    OPTION(SSL_VERIFYHOST, 2L);
    OPTION(TIMEOUT_MS, 12000L);
    OPTION(SOCKOPTDATA, p);
    OPTION(SOCKOPTFUNCTION, before_connect);
    OPTION(WRITEDATA, &bytes);
    OPTION(WRITEFUNCTION, discard);
#undef OPTION
    CURLcode result = curl_easy_perform(client);
    if (curl_easy_getinfo(client, CURLINFO_RESPONSE_CODE, &code) != CURLE_OK) code = 0;
    if (result == CURLE_OK && p->bindings && bytes && code == 200 &&
        curl_easy_getinfo(client, CURLINFO_LOCAL_IP, &local) == CURLE_OK && local &&
        inet_pton(AF_INET, local, &source) == 1 && source.s_addr == p->address.s_addr && current(p))
        return 1;
    double tcp = 0, tls = 0;
    if (curl_easy_getinfo(client, CURLINFO_CONNECT_TIME, &tcp) != CURLE_OK) tcp = 0;
    if (curl_easy_getinfo(client, CURLINFO_APPCONNECT_TIME, &tls) != CURLE_OK) tls = 0;
    fprintf(stderr, "Bound HTTPS: %s.\n", failure(result, p->bindings, tcp, tls, code));
    return 0;
}

int main(int argc, const char **argv) {
    if (argc != 2) return 2;
    struct path p = {.name = argv[1], .index = if_nametoindex(argv[1])};
    char addr[INET_ADDRSTRLEN];
    if (!fgets(addr, sizeof(addr), stdin)) return 77;
    addr[strcspn(addr, "\n")] = 0;
    if (inet_pton(AF_INET, addr, &p.address) != 1 || !current(&p)) return 77;
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return 1;
    CURL *client = curl_easy_init();
    int status = !client ? 1 : probe(client, &p) ? 0 : 77;
    if (client) curl_easy_cleanup(client);
    curl_global_cleanup();
    return status;
}
#endif
