#include "ui/motion.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <string>

#include "include/cef_task.h"

#include "platform/platform.h"

namespace birch::ui::motion {
namespace {

constexpr int kFrameMs = 16;
double g_hold = -1;  // test runs only

class StepTask : public CefTask {
 public:
  explicit StepTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(StepTask);
};

void PostFrame(std::function<void()> fn, int frame_ms = kFrameMs) {
  CefPostDelayedTask(TID_UI, new StepTask(std::move(fn)), frame_ms);
}

double Now() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// CSS cubic-bezier(x1, y1, x2, y2) evaluated at |x|.
double Bezier(double x1, double y1, double x2, double y2, double x) {
  auto coord = [](double a, double b, double t) {
    const double u = 1 - t;
    return 3 * u * u * t * a + 3 * u * t * t * b + t * t * t;
  };
  double lo = 0, hi = 1, t = x;
  for (int i = 0; i < 24; ++i) {
    t = (lo + hi) / 2;
    (coord(x1, x2, t) < x ? lo : hi) = t;
  }
  return coord(y1, y2, t);
}

}  // namespace

double Ease(Curve curve, double t) {
  t = std::clamp(t, 0.0, 1.0);
  switch (curve) {
    case Curve::kSettle: return Bezier(0.22, 1, 0.36, 1, t);
    case Curve::kLeave: return Bezier(0.4, 0, 1, 1, t);
    case Curve::kGlide: return Bezier(0.4, 0, 0.2, 1, t);
    case Curve::kLinear: break;
  }
  return t;
}

int g_force_reduced = -1;  // test runs only

bool ReducedMotion() {
  if (platform::IsTestRun() && g_force_reduced >= 0) return g_force_reduced == 1;
  if (platform::IsTestRun() && platform::EnvOn("BIRCH_REDUCE_MOTION")) return true;
#if defined(__linux__)
  // GTK's own switch (Settings > Appearance > animations), the same one
  // Chromium maps to prefers-reduced-motion.
  static const bool gtk_off = [] {
    const std::string home = platform::Env("HOME");
    if (home.empty()) return false;
    std::ifstream in(home + "/.config/gtk-3.0/settings.ini");
    std::string line;
    while (std::getline(in, line)) {
      line.erase(std::remove(line.begin(), line.end(), ' '), line.end());
      if (line == "gtk-enable-animations=false" || line == "gtk-enable-animations=0") return true;
    }
    return false;
  }();
  return gtk_off;
#else
  return false;
#endif
}

void ForceReducedForTest(int value) {
  if (platform::IsTestRun()) g_force_reduced = value;
}

void HoldForTest(double t) {
  if (platform::IsTestRun()) g_hold = std::clamp(t, 0.0, 1.0);
}
void ReleaseForTest() { g_hold = -1; }
bool HeldForTest() { return g_hold >= 0; }
double HeldAtForTest() { return g_hold; }

// ---- Tween ---------------------------------------------------------------------------

struct Tween::State {
  int generation = 0;
  bool alive = true;
  double start = 0;
  int ms = 0;
  Curve curve = Curve::kSettle;
  std::function<void(double)> step;
  std::function<void()> done;
  bool active = false;
  double frame_base = -1;  // ms into the tween at the page's first frame
  double frame_at = 0;     // when the last one came
};

Tween::Tween() : state_(std::make_shared<State>()) {}
Tween::~Tween() {
  state_->alive = false;
  state_->active = false;
}

void Tween::Cancel() {
  state_->generation++;
  state_->active = false;
}

bool Tween::running() const { return state_->active; }

void Tween::Step(const std::shared_ptr<State>& state, double elapsed_ms) {
  const int generation = state->generation;
  const bool held = g_hold >= 0;
  const double t = held ? g_hold : elapsed_ms / state->ms;
  if (t < 1 || held) {
    state->step(Ease(state->curve, t));
    return;
  }
  state->active = false;
  state->step(Ease(state->curve, 1));
  if (state->alive && state->generation == generation && state->done) {
    auto done = state->done;
    done();
  }
}

void Tween::Frame(double at_ms) {
  auto state = state_;
  if (!state->active || !std::isfinite(at_ms) || at_ms < 0) return;
  const double now = Now();
  if (state->frame_base < 0) state->frame_base = (now - state->start) * 1000.0 - at_ms;
  state->frame_at = now;
  Step(state, state->frame_base + at_ms);
}

void Tween::Start(int ms, Curve curve, std::function<void(double)> step,
                  std::function<void()> done, int frame_ms) {
  Cancel();
  State& s = *state_;
  s.ms = std::max(1, ms);
  s.curve = curve;
  s.step = std::move(step);
  s.done = std::move(done);
  s.start = Now();
  s.frame_base = -1;
  s.frame_at = 0;
  s.active = true;
  s.step(Ease(curve, 0));
  auto state = state_;
  const int generation = s.generation;
  const int interval = std::clamp(frame_ms, 4, kFrameMs);
  struct Loop {
    static void Go(std::shared_ptr<State> state, int generation, int interval) {
      PostFrame([state, generation, interval] {
        if (!state->alive || state->generation != generation || !state->active) return;
        const double now = Now();
        // A page's frames drive it (Frame): only watch that they keep coming.
        constexpr double kFramesLostS = 0.05;
        if (now - state->frame_at > kFramesLostS) Step(state, (now - state->start) * 1000.0);
        if (state->active && state->generation == generation) Go(state, generation, interval);
      }, interval);
    }
  };
  Loop::Go(state, generation, interval);
}

// ---- Spring ---------------------------------------------------------------------------

struct Spring::State {
  bool alive = true;
  bool active = false;
  int generation = 0;
  double value = 0, velocity = 0, target = 0, last = 0;
  std::function<void(double)> changed;
};

Spring::Spring() : state_(std::make_shared<State>()) {}
Spring::~Spring() {
  state_->alive = false;
  state_->active = false;
}

void Spring::Snap(double value) {
  state_->generation++;
  state_->active = false;
  state_->value = state_->target = value;
  state_->velocity = 0;
}

double Spring::value() const { return state_->value; }
double Spring::target() const { return state_->target; }
bool Spring::running() const { return state_->active; }
void Spring::Stop() { Snap(state_->target); }

void Spring::Retarget(double target, std::function<void(double)> changed) {
  State& s = *state_;
  s.changed = std::move(changed);
  s.target = target;
  if (ReducedMotion()) {
    Snap(target);
    if (s.changed) s.changed(target);
    return;
  }
  if (s.active) return;  // the running spring now heads for the new target
  s.active = true;
  s.last = Now();
  const int generation = ++s.generation;
  struct Loop {
    static void Go(std::shared_ptr<State> state, int generation) {
      PostFrame([state, generation] {
        if (!state->alive || state->generation != generation || !state->active) return;
        const double now = Now();
        double dt = std::min(0.05, now - state->last);
        state->last = now;
        // Critically damped: x'' = -w^2 (x - target) - 2 w x'; w = 22 rad/s
        // settles in about the "settle" time. Semi-implicit Euler in small steps.
        constexpr double w = 22.0;
        if (g_hold < 0) {
          for (double left = dt; left > 0;) {
            const double h = std::min(left, 0.004);
            const double accel = -w * w * (state->value - state->target) - 2 * w * state->velocity;
            state->velocity += accel * h;
            state->value += state->velocity * h;
            left -= h;
          }
        }
        const bool settled = g_hold < 0 && std::fabs(state->value - state->target) < 0.5 &&
                             std::fabs(state->velocity) < 2;
        if (settled) {
          state->value = state->target;
          state->velocity = 0;
          state->active = false;
        }
        if (state->changed) state->changed(state->value);
        if (!settled) Go(state, generation);
      });
    }
  };
  Loop::Go(state_, generation);
}

}  // namespace birch::ui::motion
