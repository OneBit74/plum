#pragma once

// Thin wrapper over Tracy. Engine code uses only these macros, so profiling can be
// compiled out on platforms where Tracy is unavailable (for example WebGL builds).
//
// Names given to ENGINE_PLOT, ENGINE_PLOT_CONFIG, ENGINE_FRAME_MARK_NAMED and
// ENGINE_MESSAGE_L must be string literals: Tracy identifies them by address.

#include <cstdint>

#if defined(ENGINE_PROFILING)
#include <tracy/Tracy.hpp>
#define ENGINE_FRAME_MARK FrameMark
#define ENGINE_FRAME_MARK_NAMED(name) FrameMarkNamed(name)
#define ENGINE_ZONE_SCOPED ZoneScoped
#define ENGINE_ZONE_SCOPED_N(name) ZoneScopedN(name)
// Extra information on the innermost ENGINE_ZONE_SCOPED(_N) of the current scope.
#define ENGINE_ZONE_TEXT(text, size) ZoneText(text, size)
#define ENGINE_ZONE_NAME(text, size) ZoneName(text, size)
#define ENGINE_ZONE_VALUE(value) ZoneValue(static_cast<std::uint64_t>(value))
// A value over time, drawn as a graph under the timeline.
#define ENGINE_PLOT(name, value) TracyPlot(name, value)
#define ENGINE_PLOT_NUMBER(name) TracyPlotConfig(name, tracy::PlotFormatType::Number, false, true, 0)
#define ENGINE_PLOT_PERCENT(name) TracyPlotConfig(name, tracy::PlotFormatType::Percentage, false, true, 0)
#define ENGINE_PLOT_MEMORY(name) TracyPlotConfig(name, tracy::PlotFormatType::Memory, false, true, 0)
// A message on the timeline: a literal, or text with its size.
#define ENGINE_MESSAGE_L(literal) TracyMessageL(literal)
#define ENGINE_MESSAGE(text, size) TracyMessage(text, size)
#define ENGINE_THREAD_NAME(name) tracy::SetThreadName(name)
// Memory events (used by the optional allocation tracking, see engine_profile_memory).
#define ENGINE_ALLOC(pointer, size) TracyAlloc(pointer, size)
#define ENGINE_FREE(pointer) TracyFree(pointer)
#else
#define ENGINE_FRAME_MARK ((void)0)
#define ENGINE_FRAME_MARK_NAMED(name) ((void)0)
#define ENGINE_ZONE_SCOPED ((void)0)
#define ENGINE_ZONE_SCOPED_N(name) ((void)0)
#define ENGINE_ZONE_TEXT(text, size) ((void)0)
#define ENGINE_ZONE_NAME(text, size) ((void)0)
#define ENGINE_ZONE_VALUE(value) ((void)0)
#define ENGINE_PLOT(name, value) ((void)0)
#define ENGINE_PLOT_NUMBER(name) ((void)0)
#define ENGINE_PLOT_PERCENT(name) ((void)0)
#define ENGINE_PLOT_MEMORY(name) ((void)0)
#define ENGINE_MESSAGE_L(literal) ((void)0)
#define ENGINE_MESSAGE(text, size) ((void)0)
#define ENGINE_THREAD_NAME(name) ((void)0)
#define ENGINE_ALLOC(pointer, size) ((void)0)
#define ENGINE_FREE(pointer) ((void)0)
#endif

namespace engine {

// True when the build records Tracy zones (ENGINE_PROFILING).
inline constexpr bool kProfilingEnabled =
#if defined(ENGINE_PROFILING)
    true;
#else
    false;
#endif

}  // namespace engine
