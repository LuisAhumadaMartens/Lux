#include "umbra/manifest/dash_url_param.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "umbra/manifest/presentation.h"

namespace umbra::manifest {
namespace {

std::string_view QueryOf(std::string_view url) {
  const std::size_t fragment = url.find('#');
  if (fragment != std::string_view::npos) {
    url = url.substr(0, fragment);
  }
  const std::size_t question = url.find('?');
  if (question == std::string_view::npos) {
    return {};
  }
  return url.substr(question + 1);
}

std::optional<std::string_view> QueryValue(std::string_view query,
                                           std::string_view name) {
  while (!query.empty()) {
    const std::size_t amp = query.find('&');
    const std::string_view pair = query.substr(0, amp);
    const std::size_t equals = pair.find('=');
    const std::string_view key = pair.substr(0, equals);
    if (key == name) {
      return equals == std::string_view::npos ? std::string_view()
                                              : pair.substr(equals + 1);
    }
    if (amp == std::string_view::npos) {
      break;
    }
    query.remove_prefix(amp + 1);
  }
  return std::nullopt;
}

std::string ExpandIdentifier(std::string_view identifier,
                             std::string_view mpd_query, bool use_mpd_query,
                             const DashStateLookup& state) {
  if (identifier == "querypart") {
    return use_mpd_query ? std::string(mpd_query) : std::string();
  }
  constexpr std::string_view kQueryPrefix = "query:";
  if (identifier.starts_with(kQueryPrefix)) {
    if (!use_mpd_query) {
      return {};
    }
    return std::string(
        QueryValue(mpd_query, identifier.substr(kQueryPrefix.size()))
            .value_or(std::string_view()));
  }
  if (identifier.starts_with(kDashStatePrefix) && state) {
    return state(identifier).value_or(std::string());
  }
  return {};
}

}

std::string ExpandDashQueryTemplate(const DashRequestParam& param,
                                    std::string_view mpd_url,
                                    const DashStateLookup& state) {
  const std::string_view mpd_query = QueryOf(mpd_url);
  std::string_view rest = param.query_template;
  std::string result;
  while (!rest.empty()) {
    const std::size_t open = rest.find('$');
    if (open == std::string_view::npos) {
      result.append(rest);
      break;
    }
    result.append(rest.substr(0, open));
    const std::size_t close = rest.find('$', open + 1);
    if (close == std::string_view::npos) {
      result.append(rest.substr(open));
      break;
    }
    const std::string_view identifier = rest.substr(open + 1, close - open - 1);
    if (identifier.empty()) {
      result.push_back('$');
    } else {
      result.append(ExpandIdentifier(identifier, mpd_query,
                                     param.use_mpd_url_query, state));
    }
    rest.remove_prefix(close + 1);
  }
  while (!result.empty() && result.back() == '&') {
    result.pop_back();
  }
  return result;
}

std::string AppendDashQuery(std::string_view uri, std::string_view query) {
  if (query.empty()) {
    return std::string(uri);
  }
  const std::size_t fragment = uri.find('#');
  const std::string_view base =
      fragment == std::string_view::npos ? uri : uri.substr(0, fragment);
  const std::string_view tail = fragment == std::string_view::npos
                                    ? std::string_view()
                                    : uri.substr(fragment);
  std::string result(base);
  if (base.find('?') == std::string_view::npos) {
    result.push_back('?');
  } else if (!base.ends_with('?') && !base.ends_with('&')) {
    result.push_back('&');
  }
  result.append(query);
  result.append(tail);
  return result;
}

std::string DashRequestUri(std::string_view uri,
                           const std::optional<DashRequestParam>& param,
                           std::string_view request, std::string_view mpd_url,
                           const DashStateLookup& state) {
  if (!param.has_value() || !param->AppliesTo(request)) {
    return std::string(uri);
  }
  return AppendDashQuery(uri, ExpandDashQueryTemplate(*param, mpd_url, state));
}

}
