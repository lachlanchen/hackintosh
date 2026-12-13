#include <mach/mach_types.h>
extern kern_return_t _start(kmod_info_t *, void *);
extern kern_return_t _stop(kmod_info_t *, void *);
#if defined(ORCHARD_QUALIFICATION)
KMOD_EXPLICIT_DECL(art.lazying.driver.OrchardGP106Qualification, "0.1.0", _start, _stop)
#elif defined(ORCHARD_MEMORY_TRIAL)
KMOD_EXPLICIT_DECL(art.lazying.driver.OrchardGP106MemoryTrial, "0.1.0", _start, _stop)
#elif defined(ORCHARD_APERTURE)
KMOD_EXPLICIT_DECL(art.lazying.driver.OrchardGP106Aperture, "0.1.0", _start, _stop)
#else
KMOD_EXPLICIT_DECL(art.lazying.driver.OrchardGP106Identity, "0.1.0", _start, _stop)
#endif
__private_extern__ kmod_start_func_t *_realmain = 0;
__private_extern__ kmod_stop_func_t *_antimain = 0;
__private_extern__ int _kext_apple_cc = __APPLE_CC__;
