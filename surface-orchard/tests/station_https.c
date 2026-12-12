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
    puts("Station address, binding and size checks passed; no connection attempted.");
    return 0;
}
