#pragma once

#if defined(TRACY_ENABLE)
#include <tracy/Tracy.hpp>
#define SOS_PROFILE_FRAME() FrameMark
#define SOS_PROFILE_SCOPE() ZoneScoped
#define SOS_PROFILE_SCOPE_N(name) ZoneScopedN(name)
#else
#define SOS_PROFILE_FRAME() ((void)0)
#define SOS_PROFILE_SCOPE() ((void)0)
#define SOS_PROFILE_SCOPE_N(name) ((void)0)
#endif
