#ifndef UMBRA_PIPELINE_HLS_INDEX_RESOLVER_H_
#define UMBRA_PIPELINE_HLS_INDEX_RESOLVER_H_

#include <memory>
#include <string_view>

#include "absl/status/statusor.h"
#include "umbra/fetch/fetch_types.h"
#include "umbra/manifest/segment_index.h"

namespace umbra::pipeline {

using PlaylistIndexParser =
    absl::StatusOr<std::shared_ptr<const manifest::SegmentIndex>> (*)(
        std::string_view input, std::string_view url);

[[nodiscard]] std::shared_ptr<fetch::IndexResolver> CreateHlsIndexResolver(
    PlaylistIndexParser parser);

}

#endif
