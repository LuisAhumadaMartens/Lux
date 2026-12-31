#ifndef UMBRA_UI_ERROR_FACTS_H_
#define UMBRA_UI_ERROR_FACTS_H_

#include <cstdint>
#include <string>
#include <vector>

#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"

namespace umbra::ui {

struct ErrorFacts {
  std::int32_t server_reply = 0;
  std::string server;
  std::int32_t attempts = 0;
  std::int32_t attempt_limit = 0;
  std::string codec;

  [[nodiscard]] bool empty() const {
    return server_reply == 0 && server.empty() && attempts == 0 &&
           codec.empty();
  }
  friend bool operator==(const ErrorFacts&, const ErrorFacts&) = default;
};

struct ErrorRow {
  std::string label_key;
  std::string value;
  std::int32_t limit = 0;
  friend bool operator==(const ErrorRow&, const ErrorRow&) = default;
};

[[nodiscard]] ErrorFacts ErrorFactsOf(const base::ErrorDetail& detail);

[[nodiscard]] std::vector<ErrorRow> ErrorRowsOf(base::ErrorCode code,
                                                const ErrorFacts& facts);

}

#endif
