#ifndef TEST_API_CONFORMANCE_DRM_SESSION_HARNESS_H_
#define TEST_API_CONFORMANCE_DRM_SESSION_HARNESS_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "event_trace.h"
#include "umbra/drm/clear_key.h"
#include "umbra/drm/drm.h"

namespace umbra::player::conformance {

class DrmSessionHarness {
 public:
  DrmSessionHarness();

  bool RunStep(const TraceStep& step, std::string& error);
  std::vector<std::string> Pull();

 private:
  bool RequestAccess(const std::vector<std::string>& arguments,
                     std::string& error);
  bool CreateSession(std::string& error);
  bool GenerateRequest(const std::vector<std::string>& arguments,
                       std::string& error);
  bool Update(const std::vector<std::string>& arguments, std::string& error);
  bool Close(std::string& error);
  bool Inspect(std::string& error);
  void Record(const drm::OperationResult& result);

  std::shared_ptr<drm::ClearKeyBackend> backend_;
  std::optional<drm::MediaKeys> keys_;
  std::optional<drm::MediaKeySession> session_;
  std::shared_ptr<std::vector<std::string>> events_;
};

}

#endif
