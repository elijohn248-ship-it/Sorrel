#pragma once
#include <functional>
#include <memory>
#include <string>
#include "core/json.h"
namespace birch::ui {
// One updater per application. Linux helper verifies all security decisions;
// the UI supplies only check/install verbs, never URLs, keys or file paths.
class UpdateHost {
 public:
  explicit UpdateHost(std::function<void()> changed);
  ~UpdateHost();
  // |automatic|: the timer's check. Its failure never hides an update already offered.
  void Check(bool automatic=false);
  void Install();
  void CancelCheck();
  bool installing() const { return busy_ && operation_=="install"; }
  std::string Status() const { return status_.dump(); }
 private:
  struct Job;
  struct Life { UpdateHost* owner; };
  void Start(const std::string& operation);
  void Poll();
  std::function<void()> changed_;
  std::shared_ptr<Job> job_;
  std::shared_ptr<Life> life_;
  core::Json status_, previous_;
  std::string operation_, helper_, config_;
  // The build this process started from. The files on disk can become newer.
  core::Json running_build_=0;
  std::string running_version_;
  bool supported_=false,busy_=false,automatic_=false;
};
}
