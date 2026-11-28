#include "core/memory_pressure.h"

#include <cmath>
#include <cstdlib>
#include <sstream>

namespace birch::core {

namespace {

// "avg10=12.34" on a "some"/"full" line -> 12.34.
bool Avg10(const std::string& line, double* out) {
  const size_t at = line.find("avg10=");
  if (at == std::string::npos) return false;
  const char* begin = line.c_str() + at + 6;
  char* end = nullptr;
  const double v = std::strtod(begin, &end);
  if (end == begin || !std::isfinite(v) || v < 0 || v > 100) return false;
  *out = v;
  return true;
}

}  // namespace

bool ParsePressure(const std::string& text, PressureReading* out) {
  std::istringstream in(text);
  std::string line;
  PressureReading r;
  bool some = false;
  while (std::getline(in, line)) {
    if (line.rfind("some ", 0) == 0) {
      if (!Avg10(line, &r.some10)) return false;
      some = true;
    } else if (line.rfind("full ", 0) == 0) {
      if (!Avg10(line, &r.full10)) return false;
    }
  }
  if (!some) return false;
  *out = r;
  return true;
}

MemoryPressure ClassifyPressure(const PressureReading& r) {
  if (r.some10 >= 50 || r.full10 >= 15) return MemoryPressure::kCritical;
  if (r.some10 >= 20 || r.full10 >= 5) return MemoryPressure::kWarning;
  return MemoryPressure::kNormal;
}

const char* PressureName(MemoryPressure level) {
  switch (level) {
    case MemoryPressure::kWarning: return "warning";
    case MemoryPressure::kCritical: return "critical";
    case MemoryPressure::kNormal: break;
  }
  return "normal";
}

}  // namespace birch::core
