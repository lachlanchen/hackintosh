#include <mach/mach_types.h>
extern kern_return_t _start(kmod_info_t *, void *);
extern kern_return_t _stop(kmod_info_t *, void *);
#if defined(ORCHARD_SCENE_FRAME)
#ifndef ORCHARD_FRONT_TEAM
#define ORCHARD_FRONT_TEAM ""
#endif
const char orchardFrontTeam[] = ORCHARD_FRONT_TEAM;
const char orchardFrontApp[] = ORCHARD_FRONT_TEAM ".art.lazying.orchard-camera-viewer.front";
KMOD_EXPLICIT_DECL(art.lazying.driver.OrchardFrontVideo, "0.1.0", _start, _stop)
#elif defined(ORCHARD_FIXED_FRAME)
KMOD_EXPLICIT_DECL(art.lazying.driver.OrchardFrontFrame, "0.1.0", _start, _stop)
#elif defined(ORCHARD_ID_ONLY)
KMOD_EXPLICIT_DECL(art.lazying.driver.OrchardFrontID, "0.1.0", _start, _stop)
#else
KMOD_EXPLICIT_DECL(art.lazying.driver.OrchardCamera, "0.2.0", _start, _stop)
#endif
__private_extern__ kmod_start_func_t *_realmain = 0;
__private_extern__ kmod_stop_func_t *_antimain = 0;
__private_extern__ int _kext_apple_cc = __APPLE_CC__;
