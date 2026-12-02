// Read-only companion for the optional scan-list ABI. The packed payload goes
// only to the menu's pipe; never print nearby network names to a terminal.
#include "OrchardScan.hpp"
#include <IOKit/IOKitLib.h>
#include <cstdio>
#include <unistd.h>

int main(int argc, char**) {
    if (argc != 1 || isatty(STDOUT_FILENO)) return 2;
    io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault,
        IOServiceMatching("MarvellW8897Controller"));
    if (!service) return 1;
    io_connect_t session = IO_OBJECT_NULL;
    auto status = IOServiceOpen(service, mach_task_self(), 0, &session);
    IOObjectRelease(service);
    if (status != KERN_SUCCESS) return 1;
    OrchardScanList rows{};
    size_t size = sizeof(rows);
    status = IOConnectCallStructMethod(session, 17, nullptr, 0, &rows, &size);
    IOServiceClose(session);
    if (status == kIOReturnUnsupported) return 3;
    if (status != KERN_SUCCESS || size != sizeof(rows) || rows.version != 1 ||
        rows.count > sizeof(rows.rows)/sizeof(rows.rows[0])) return 1;
    return std::fwrite(&rows, 1, size, stdout) == size ? 0 : 1;
}
