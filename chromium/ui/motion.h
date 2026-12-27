// Native motion for the few pieces the HTML pages cannot move (overlay
// bounds: the command bar's list height, the Peek card). Mirrors
// ui/web/shared/motion.css and motion.js (the Mac's Motion enum is the
// reference): settle (arriving), leave (going), glide (a state change), with
// the same durations. Reduce Motion drops movement and keeps fades.
#ifndef BIRCH_UI_MOTION_H_
#define BIRCH_UI_MOTION_H_

#include <functional>
#include <memory>

namespace birch::ui::motion {

// The same numbers as motion.css (a test compares them).
constexpr int kMoveSettleMs = 220;
constexpr int kMoveLeaveMs = 140;
constexpr int kMoveGlideMs = 180;
constexpr int kFadeInMs = 140;
constexpr int kFadeOutMs = 120;
constexpr int kFadeThemeMs = 420;
// The Mac's own times for two cards going (spec/visual/motion.md).
constexpr int kBarCloseMs = 130;
constexpr int kSwitcherCloseMs = 140;

enum class Curve { kSettle, kLeave, kGlide, kLinear };

// Eased progress for linear progress |t| in 0..1 (cubic-bezier curves of
// motion.css).
double Ease(Curve curve, double t);

// The person's Reduce Motion / "no animations" setting, as the sidebar page
// reads it from Chromium (prefers-reduced-motion: GTK's switch on Linux,
// "Animation effects" on Windows) at its start and at every change. One source:
// the pages and the native pieces cannot disagree. Test runs also honour
// BIRCH_REDUCE_MOTION=1 (never read outside test runs).
bool ReducedMotion();
void SetReducedMotion(bool reduced);

// Test runs only: -1 = the real setting, 0 / 1 = off / on.
void ForceReducedForTest(int value);

// Test runs only: holds every running Tween at progress |t| (0..1) until
// ReleaseForTest(), so a screenshot can show a piece mid-animation.
void HoldForTest(double t);
void ReleaseForTest();
bool HeldForTest();
// The held progress (0..1), or -1 when nothing is held.
double HeldAtForTest();

// Steps |step(eased progress)| about every |frame_ms| (16) on the UI thread
// for |ms|, then |done|. Starting again or destroying cancels. Safe if the
// owner dies.
class Tween {
 public:
  Tween();
  ~Tween();
  void Start(int ms, Curve curve, std::function<void(double)> step,
             std::function<void()> done = nullptr, int frame_ms = 16);
  // One display refresh, counted by a page |at_ms| after its own first one:
  // steps now, and the timer stays out of the way while these keep coming.
  void Frame(double at_ms);
  void Cancel();
  bool running() const;

 private:
  struct State;
  static void Step(const std::shared_ptr<State>& state, double elapsed_ms);
  std::shared_ptr<State> state_;
};

// A critically damped spring on one number (the Mac's list height).
class Spring {
 public:
  Spring();
  ~Spring();
  // |changed(value)| runs for every step. Jump: no animation.
  void Snap(double value);
  void Retarget(double target, std::function<void(double)> changed);
  double value() const;
  double target() const;
  bool running() const;
  void Stop();

 private:
  struct State;
  std::shared_ptr<State> state_;
};

}  // namespace birch::ui::motion

#endif  // BIRCH_UI_MOTION_H_
