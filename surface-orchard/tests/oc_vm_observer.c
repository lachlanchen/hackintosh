// SPDX-License-Identifier: BSD-2-Clause
// Closed virtual-machine fixture. There is deliberately no SetVariable function.
#include <stdint.h>
#include <stddef.h>

typedef uint64_t Status;
typedef struct {
    uint32_t first;
    uint16_t second, third;
    uint8_t tail[8];
} Guid;

typedef Status (*ReadVariable)(const uint16_t *, const Guid *, uint32_t *, uint64_t *, void *);
typedef struct {
    uint64_t header[3], time[4], address_map[2];
    ReadVariable get;
} Runtime;
typedef struct {
    uint64_t header[3], vendor, revision, console[6];
    Runtime *services;
} System;
_Static_assert(sizeof(Guid) == 16 && offsetof(Runtime, get) == 72 &&
               offsetof(System, services) == 88, "Only the X64 UEFI ABI is supported");

static int fixture(void) {
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x40000000u), "c"(0));
    if (b != 0x54474354 || c != 0x43544743 || d != 0x47435447) return 0;
    uint8_t token;
    __asm__ volatile("inb %w1, %0" : "=a"(token) : "d"(0x504));
    return token == 0xa9;
}

static void emit(const char *s) {
    for (; *s; ++s) __asm__ volatile("outb %0, %w1" :: "a"(*s), "d"(0x504));
}

static int matches(const uint8_t *buf, uint64_t n, const char *expected, uint64_t size) {
    if (n != size && n != size - 1) return 0;
    for (uint64_t i = 0; i < n; ++i)
        if (buf[i] != (uint8_t)expected[i]) return 0;
    return 1;
}

Status observe(void *image, System *system) {
    (void)image;
    if (!fixture() || !system || !system->services || !system->services->get)
        return 0x8000000000000003ULL;
    static const Guid apple = {0x7c436110, 0xab2a, 0x4bbb, {0xa8,0x80,0xfe,0x41,0x99,0x5c,0x9f,0x82}};
    static const uint16_t name[] = {'b','o','o','t','-','a','r','g','s',0};
    static const char initial[] = "orchard-vm-test=1 dart=0", changed[] = "orchard-vm-test=1";
    static const char host[] = "orchard-vm-test=1 dart=0 bt-transport-override=0";
    static const char saved[] = "orchard-vm-test=2 dart=0";
    uint8_t buf[64] = {0};
    uint64_t size = sizeof(buf);
    uint32_t flags = 0;
    Status result = system->services->get(name, &apple, &flags, &size, buf);
#if ORCHARD_VM_ALTERNATE
    emit("trial:");
#else
    emit("after:");
#endif
    if (result == 0x800000000000000eULL) emit("absent");
    else if (result) emit("error");
    else if (matches(buf, size, initial, sizeof(initial))) emit("old");
    else if (matches(buf, size, changed, sizeof(changed))) emit("new");
    else if (matches(buf, size, host, sizeof(host))) emit("host");
    else if (matches(buf, size, saved, sizeof(saved))) emit("saved");
    else emit("other");
    emit(result ? "\n" : flags == 7 ? ":nv\n" : flags == 6 ? ":ram\n" : ":unexpected\n");
    // Terminate the fixture through QEMU's debug-exit device, before any OS boots.
    __asm__ volatile("outl %0, %w1" :: "a"(0x21u), "d"(0xf4));
    return 0;
}
