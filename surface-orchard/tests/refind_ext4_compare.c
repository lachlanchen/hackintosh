/* Native host test of rEFInd's ext4 reader, not an EFI application. */
#include "test/fsw_posix.h"

/* This host checks file contents only; do not silently emulate EFI metadata. */
void fsw_store_time_posix(struct fsw_dnode_stat *sb, int which, fsw_u32 time) {
    (void)sb; (void)which; (void)time; abort();
}
void fsw_store_attr_posix(struct fsw_dnode_stat *sb, fsw_u16 mode) {
    (void)sb; (void)mode; abort();
}

static int compare(struct fsw_posix_volume *vol, const char *name) {
    char path[1024];
    unsigned char from_ext4[8192], from_reference[8192];
    int len = snprintf(path, sizeof(path), "/OrchardTrials/OrchardGP106/%s", name);
    if (len < 0 || (size_t)len >= sizeof(path)) return 0;
    struct fsw_posix_file *file = fsw_posix_open(vol, path, O_RDONLY, 0);
    if (!file) return 0;
    FILE *reference = fopen(name, "rb");
    int ok = 0;
    if (reference) {
        for (;;) {
            ssize_t n = fsw_posix_read(file, from_ext4, sizeof(from_ext4));
            if (n < 0 || (size_t)n > sizeof(from_ext4)) break;
            if (n == 0) {
                ok = fgetc(reference) == EOF && !ferror(reference);
                break;
            }
            if (fread(from_reference, 1, (size_t)n, reference) != (size_t)n ||
                memcmp(from_ext4, from_reference, (size_t)n) != 0) break;
        }
        fclose(reference);
    }
    fsw_posix_close(file);
    return ok;
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    struct fsw_posix_volume *vol = fsw_posix_mount(argv[1], NULL);
    if (!vol) return 2;
    int status = 0;
    for (int i = 2; i < argc; ++i) {
        if (!compare(vol, argv[i])) {
            fprintf(stderr, "Missing or different firmware-readable file: %s\n", argv[i]);
            status = 1;
            break;
        }
    }
    /* The upstream POSIX adapter frees its volume but leaves the fd open. */
    int fd = vol->fd;
    fsw_posix_unmount(vol);
    close(fd);
    return status;
}
