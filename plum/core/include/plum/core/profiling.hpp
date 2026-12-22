// SPDX-License-Identifier: MPL-2.0
#pragma once

// Thin wrapper over Tracy. Engine code uses only these macros, so profiling can be
// compiled out on platforms where Tracy is unavailable (for example WebGL builds).
//
// Names given to PLUM_PLOT, PLUM_PLOT_CONFIG, PLUM_FRAME_MARK_NAMED and
// PLUM_MESSAGE_L must be string literals: Tracy identifies them by address.

#include <cstdint>

#if defined(PLUM_PROFILING)
#include <tracy/Tracy.hpp>
#define PLUM_FRAME_MARK FrameMark
#define PLUM_FRAME_MARK_NAMED(name) FrameMarkNamed(name)
#define PLUM_ZONE_SCOPED ZoneScoped
#define PLUM_ZONE_SCOPED_N(name) ZoneScopedN(name)
// Extra information on the innermost PLUM_ZONE_SCOPED(_N) of the current scope.
#define PLUM_ZONE_TEXT(text, size) ZoneText(text, size)
#define PLUM_ZONE_NAME(text, size) ZoneName(text, size)
#define PLUM_ZONE_VALUE(value) ZoneValue(static_cast<std::uint64_t>(value))
// A value over time, drawn as a graph under the timeline.
#define PLUM_PLOT(name, value) TracyPlot(name, value)
#define PLUM_PLOT_NUMBER(name) TracyPlotConfig(name, tracy::PlotFormatType::Number, false, true, 0)
#define PLUM_PLOT_PERCENT(name) TracyPlotConfig(name, tracy::PlotFormatType::Percentage, false, true, 0)
#define PLUM_PLOT_MEMORY(name) TracyPlotConfig(name, tracy::PlotFormatType::Memory, false, true, 0)
// A message on the timeline: a literal, or text with its size.
#define PLUM_MESSAGE_L(literal) TracyMessageL(literal)
#define PLUM_MESSAGE(text, size) TracyMessage(text, size)
#define PLUM_THREAD_NAME(name) tracy::SetThreadName(name)
// Memory events (used by the optional allocation tracking, see plum_profile_memory).
#define PLUM_ALLOC(pointer, size) TracyAlloc(pointer, size)
#define PLUM_FREE(pointer) TracyFree(pointer)
#else
#define PLUM_FRAME_MARK ((void)0)
#define PLUM_FRAME_MARK_NAMED(name) ((void)0)
#define PLUM_ZONE_SCOPED ((void)0)
#define PLUM_ZONE_SCOPED_N(name) ((void)0)
#define PLUM_ZONE_TEXT(text, size) ((void)0)
#define PLUM_ZONE_NAME(text, size) ((void)0)
#define PLUM_ZONE_VALUE(value) ((void)0)
#define PLUM_PLOT(name, value) ((void)0)
#define PLUM_PLOT_NUMBER(name) ((void)0)
#define PLUM_PLOT_PERCENT(name) ((void)0)
#define PLUM_PLOT_MEMORY(name) ((void)0)
#define PLUM_MESSAGE_L(literal) ((void)0)
#define PLUM_MESSAGE(text, size) ((void)0)
#define PLUM_THREAD_NAME(name) ((void)0)
#define PLUM_ALLOC(pointer, size) ((void)0)
#define PLUM_FREE(pointer) ((void)0)
#endif

namespace plum {

// True when the build records Tracy zones (PLUM_PROFILING).
inline constexpr bool kProfilingEnabled =
#if defined(PLUM_PROFILING)
    true;
#else
    false;
#endif

}  // namespace plum
