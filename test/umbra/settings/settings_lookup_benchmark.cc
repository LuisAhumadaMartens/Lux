#include <cstdint>

#include "absl/status/status.h"
#include "benchmark/benchmark.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/setting_types.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::settings {
namespace {

void LookupInteger(benchmark::State& state) {
  const Store store(GetRegistry(), Platform::kLinux);
  for (auto _ : state) {
    static_cast<void>(_);
    std::int64_t value = store.Get(kNetworkRetryMaxAttempts);
    benchmark::DoNotOptimize(value);
  }
  state.SetItemsProcessed(state.iterations());
}

BENCHMARK(LookupInteger);

void LookupOverriddenInteger(benchmark::State& state) {
  Store store(GetRegistry(), Platform::kLinux);
  static_cast<void>(store.Set(Layer::kUser, kNetworkRetryMaxAttempts, 9));
  static_cast<void>(store.Set(Layer::kIntegrator, kNetworkRetryMaxAttempts, 5));
  for (auto _ : state) {
    static_cast<void>(_);
    std::int64_t value = store.Get(kNetworkRetryMaxAttempts);
    benchmark::DoNotOptimize(value);
  }
  state.SetItemsProcessed(state.iterations());
}

BENCHMARK(LookupOverriddenInteger);

void SetFromString(benchmark::State& state) {
  Store store(GetRegistry(), Platform::kLinux);
  for (auto _ : state) {
    static_cast<void>(_);
    const absl::Status status =
        store.SetFromString(Layer::kUser, "network.retry.max_attempts", "7");
    if (!status.ok()) {
      state.SkipWithError("set failed");
      return;
    }
  }
  state.SetItemsProcessed(state.iterations());
}

BENCHMARK(SetFromString);

void TakeSnapshot(benchmark::State& state) {
  const Store store(GetRegistry(), Platform::kLinux);
  for (auto _ : state) {
    static_cast<void>(_);
    const auto snapshot = store.TakeSnapshot();
    benchmark::DoNotOptimize(snapshot.Get(kNetworkRetryMaxAttempts));
  }
  state.SetItemsProcessed(state.iterations());
}

BENCHMARK(TakeSnapshot);

}
}
