// Linux memory pressure from the kernel's pressure-stall information
// (/proc/pressure/memory, "PSI": Documentation/accounting/psi.rst, Linux 4.20
// and later, when the kernel is built with CONFIG_PSI). Engine-free: this file
// only parses that text and classifies it; app/shell polls the file. The two
// levels feed the same warning/critical sleep policies the Mac uses for its
// Dispatch memory-pressure events (core/lifecycle SleepTrigger).
//
// The file reads like
//   some avg10=0.00 avg60=0.00 avg300=0.00 total=1619732
//   full avg10=0.00 avg60=0.00 avg300=0.00 total=1602391
// "some" = share of the last 10 s in which at least one task waited for
// memory; "full" = in which every non-idle task did. Thresholds below are
// Birch's own choice (documented in CLAUDE.md), not a kernel recommendation.
#ifndef BIRCH_CORE_MEMORY_PRESSURE_H_
#define BIRCH_CORE_MEMORY_PRESSURE_H_

#include <string>

namespace birch::core {

enum class MemoryPressure { kNormal, kWarning, kCritical };

struct PressureReading {
  double some10 = 0, full10 = 0;  // percent, the 10-second averages
};

// False for anything that is not the PSI memory text (a missing "some" line,
// a bad number); |out| is untouched then.
bool ParsePressure(const std::string& text, PressureReading* out);

// warning: some >= 20 % or full >= 5 %; critical: some >= 50 % or full >= 15 %.
MemoryPressure ClassifyPressure(const PressureReading& reading);

const char* PressureName(MemoryPressure level);

}  // namespace birch::core

#endif  // BIRCH_CORE_MEMORY_PRESSURE_H_
