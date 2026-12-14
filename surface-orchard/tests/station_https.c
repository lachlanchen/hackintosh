// No connect(), DNS or remote endpoint. Bind an unconnected socket to loopback.
#include <assert.h>
#include <unistd.h>
#define ORCHARD_STATION_TEST
#include "../tools/station_https.c"

int main(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    assert(fd >= 0);
    unsigned int local = if_nametoindex("lo0");
    assert(local && !pin(fd, 0) && pin(fd, local));
    struct path path = {.name = "lo0", .index = local, .address = { .s_addr = htonl(INADDR_LOOPBACK) }};
    assert(!usable(path.address));
    assert(before_connect(&path, fd, CURLSOCKTYPE_IPCXN) == CURL_SOCKOPT_ERROR);
    assert(!path.bindings);
    close(fd);

    assert(inet_pton(AF_INET, "192.0.2.2", &path.address) == 1 && usable(path.address));
    struct sockaddr_in address = {.sin_len = sizeof(address), .sin_family = AF_INET, .sin_addr = path.address};
    path.name = "en7";
    struct ifaddrs item = {.ifa_addr = (struct sockaddr *)&address,
                           .ifa_name = "en7", .ifa_flags = IFF_UP | IFF_RUNNING};
    assert(same_path(&path, &item));
    item.ifa_flags = IFF_UP;
    assert(!same_path(&path, &item));
    item.ifa_flags |= IFF_RUNNING;
    struct ifaddrs second = item;
    item.ifa_next = &second;
    assert(!same_path(&path, &item));
    second.ifa_name = "en3";
    assert(!same_path(&path, &item));
    assert(!same_path(&path, &second));
    assert(inet_pton(AF_INET, "169.254.10.7", &path.address) == 1 && !usable(path.address));
    size_t used = 0;
    assert(discard(NULL, 1, 4096, &used) == 4096);
    assert(!discard(NULL, SIZE_MAX, 2, &used));
    assert(!discard(NULL, 1, 1, &used));
    assert(used == 4096);
    const CURLcode timeout = CURLE_OPERATION_TIMEDOUT;
    assert(!strcmp(failure(CURLE_COULDNT_RESOLVE_HOST,0,0,0,0),"system name resolution failed"));
    assert(!strcmp(failure(timeout,0,0,0,0),"no confirmed interface binding"));
    assert(!strcmp(failure(timeout,1,0,0,0),"timeout; TCP not confirmed"));
    assert(!strcmp(failure(timeout,1,0.1,0,0),"TCP completed; TLS not confirmed"));
    assert(!strcmp(failure(timeout,1,0.1,0.2,0),"TLS completed; no HTTP status"));
    assert(!strcmp(failure(CURLE_COULDNT_CONNECT,1,0,0,0),"TCP connection failed"));
    assert(!strcmp(failure(CURLE_PEER_FAILED_VERIFICATION,1,1,0,0),"TLS peer verification failed"));
    assert(!strcmp(failure(CURLE_SSL_CONNECT_ERROR,1,1,0,0),"TLS negotiation failed"));
    assert(!strcmp(failure(CURLE_OK,1,1,2,302),"HTTP response other than 200"));
    assert(!strcmp(failure(CURLE_WRITE_ERROR,1,1,2,200),"HTTP 200 but response or path check failed"));
    puts("Station address, binding and size checks passed; no connection attempted.");
    return 0;
}
