#pragma once

// Thin wrapper over Tracy. Engine code uses only these macros, so profiling can be
// compiled out on platforms where Tracy is unavailable (for example WebGL builds).

#if defined(ENGINE_PROFILING)
#include <tracy/Tracy.hpp>
#define ENGINE_FRAME_MARK FrameMark
#define ENGINE_ZONE_SCOPED ZoneScoped
#define ENGINE_ZONE_SCOPED_N(name) ZoneScopedN(name)
#else
#define ENGINE_FRAME_MARK ((void)0)
#define ENGINE_ZONE_SCOPED ((void)0)
#define ENGINE_ZONE_SCOPED_N(name) ((void)0)
#endif
