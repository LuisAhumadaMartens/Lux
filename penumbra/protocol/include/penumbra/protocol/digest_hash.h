#ifndef PENUMBRA_PROTOCOL_DIGEST_HASH_H_
#define PENUMBRA_PROTOCOL_DIGEST_HASH_H_

#include <string>
#include <string_view>

namespace penumbra::protocol {

[[nodiscard]] std::string Md5Hex(std::string_view data);

[[nodiscard]] std::string Sha256Hex(std::string_view data);

}

#endif
