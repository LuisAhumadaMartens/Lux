# C++ with CMake

**Package and product names may change before 1.0.0.** No package is published before then, and a vcpkg overlay port
arrives with 1.0; see [ADR-0041](../adr/0041-releases-and-package-publication.md). Until then you build Lux from a
checkout, install it to a prefix and consume it with `find_package`.

This guide takes you from a checkout to a program that plays a file with the public C++ player API.

## Build and install

Install the prerequisites in the [contributing guide](https://github.com/LuisAhumadaMartens/Lux/blob/main/CONTRIBUTING.md), then
configure, build and install the desktop port into a prefix of your choice:

```sh
cmake --preset release -DLUX_BUILD_TESTS=OFF
cmake --build --preset release
cmake --install build/release --prefix "$HOME/lux-install"
```

`LUX_PORT` selects the Penumbra port: `desktop` (the default), `apple` or `none`. `none` installs only Umbra and the
Penumbra interface, for an integrator who supplies their own port. `LUX_BUILD_UI=ON` adds the headless UI module and,
on the desktop port, the desktop window. `LUX_THEMES` lists the theme folders that a UI build embeds; unset, it holds the
official themes of `themes/index.json`, and the first is the default theme. A folder without a committed compiled theme
is compiled with `lux-theme`, so a cross build passes a host copy as `LUX_THEME_TOOL`; each
[release attaches one](../architecture/theme-bundle.md#release-assets).
`LUX_THEME_RUNTIME_LOADER=ON` also links the theme parser, for
[loading themes at run time](../architecture/compiled-and-runtime-themes.md). `LUX_BUILD_ADS=ON` adds the ad scheduling
module. `LUX_THEME_FONTS` links the
OpenType Sanitizer for fonts in runtime themes. The desktop port and native builds with the runtime loader enable it
by default. WebAssembly builds leave it off by default. `LUX_THEME_SIGNATURES=ON`, which needs the runtime loader,
verifies the [signature of a runtime theme](../architecture/theme-signatures.md) against the trust snapshot that
`LUX_THEME_TRUST_SNAPSHOT` names. It is off by default, and the default snapshot is one for tests.

## Find the package

```cmake
cmake_minimum_required(VERSION 3.28)
project(PlayFile LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Lux CONFIG REQUIRED)

add_executable(play_file play_file.cc)
target_link_libraries(play_file PRIVATE lux::player)
```

Configure your project with `-DCMAKE_PREFIX_PATH="$HOME/lux-install"`.

The installed public headers are C++20 and include only the C++20 standard library and other installed Lux headers, so
your project needs no particular compiler beyond C++20. Lux links Abseil statically and requires the exact release
it was built with. If your project uses Abseil too, point `absl_DIR` at the release Lux was built against, or rebuild
Lux with yours. The package finds its other dependencies itself. These are threads, SheenBidi and libunibreak, plus curl, SDL3,
and dav1d for the desktop port.

The package exports these targets:

| Target | Provides |
|--------|----------|
| `umbra::player` | The player: the `HTMLMediaElement`-shaped API, events, settings, and text tracks |
| `umbra::base` | The error catalogue and URL redaction |
| `umbra::drm` | The DRM key-session model |
| `umbra::c_api` | The C API over the player |
| `penumbra::interface` | The port contract that every platform port implements |
| `penumbra::desktop` | The desktop port; exported only when `LUX_PORT=desktop` |
| `lux::player` | `umbra::player` and the desktop port together; exported only when `LUX_PORT=desktop` |
| `umbra::ui`, `lux::desktop_ui` | The headless UI and the desktop window; exported only with `LUX_BUILD_UI=ON` |
| `umbra::ads` | Ad scheduling; exported only with `LUX_BUILD_ADS=ON` |
| `lux::design_tokens` | The design tokens as a header-only library |

## Play a file

The player runs its work on a sequence that you provide. You give it three hooks through `PlayerOptions`: `post_task` runs a task after a delay on your sequence, `runs_on_sequence` tells it whether the
caller is on that sequence, and `on_events_available` wakes your loop when `DispatchEvents` has work. The sample
implements them with a small timer queue and plays the URL given on the command line:

```cpp title="test/consumer/examples/play_file.cc"
#include <chrono>
#include <condition_variable>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include "umbra/player/media_state.h"
#include "umbra/player/play_result.h"
#include "umbra/player/player.h"

namespace {

class TaskQueue {
 public:
  void Post(std::function<void()> task, std::chrono::microseconds delay) {
    const std::scoped_lock lock(mutex_);
    tasks_.emplace(Clock::now() + delay, std::move(task));
    wake_.notify_one();
  }

  bool RunsOnCurrentSequence() const {
    return std::this_thread::get_id() == sequence_;
  }

  void RunReady() {
    for (;;) {
      std::function<void()> task;
      {
        const std::scoped_lock lock(mutex_);
        if (tasks_.empty() || tasks_.begin()->first > Clock::now()) {
          return;
        }
        task = std::move(tasks_.begin()->second);
        tasks_.erase(tasks_.begin());
      }
      task();
    }
  }

  void Wait() {
    std::unique_lock lock(mutex_);
    if (tasks_.empty()) {
      wake_.wait(lock);
    } else {
      wake_.wait_until(lock, tasks_.begin()->first);
    }
  }

 private:
  using Clock = std::chrono::steady_clock;
  const std::thread::id sequence_ = std::this_thread::get_id();
  std::mutex mutex_;
  std::condition_variable wake_;
  std::multimap<Clock::time_point, std::function<void()>> tasks_;
};

}

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "usage: play_file <url>\n";
    return 2;
  }
  TaskQueue queue;
  umbra::player::PlayerOptions options;
  options.headless = true;
  options.post_task = [&queue](std::function<void()> task,
                               std::chrono::microseconds delay) {
    queue.Post(std::move(task), delay);
  };
  options.runs_on_sequence = [&queue] { return queue.RunsOnCurrentSequence(); };
  options.on_events_available = [&queue] { queue.Post([] {}, {}); };
  auto player = umbra::player::Player::Create(std::move(options));
  if (player == nullptr) {
    return 1;
  }

  player->set_src(argv[1]);
  player->Load();
  bool started = false;
  while (!player->ended() && !player->error().has_value()) {
    queue.RunReady();
    player->DispatchEvents();
    if (!started &&
        player->ready_state() >= umbra::player::ReadyState::kHaveMetadata) {
      started = true;
      player->Play([](const umbra::player::PlayResult&) {});
    }
    queue.Wait();
  }
  if (const auto error = player->error()) {
    std::cerr << error->message() << "\n";
    return 1;
  }
  std::cout << "played " << player->duration() << " seconds\n";
  return 0;
}
```

`PlayerOptions::headless` selects null video output and dummy audio output, which suits servers and tests. Without it
the desktop port uses the platform audio output, and video needs a window from `lux::desktop_ui`, as in
[`lux-cli`](../apps/lux-cli.md). `set_src` names the source, `Load` starts loading it, `Play` starts playback once
the metadata is available, and `ended()` and `error()` report completion, as on an `HTMLMediaElement`.

Build it and run it against a `file://` or `http(s)://` URL. The player takes URLs, so turn a local path into a
`file://` URL first:

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH="$HOME/lux-install"
cmake --build build
./build/play_file "file://$PWD/movie.mp4"
```

CI compiles this sample against an installed package and plays a short fixture with it (the `lux_installed_consumer`
test), and a check fails if the preceding code drifts from that file.

## Next steps

- The [C++ API reference](https://lux.cat/api/cpp/) documents every installed symbol with compiled examples.
- [`lux-cli`](../apps/lux-cli.md) is a complete player built on the same API, including the windowed mode.
- [Settings reference](../reference/settings/README.md) lists every setting you can change through `player->settings()`.
- [Error catalogue](../reference/error-catalogue.md) explains every `LUX-` code that `error()` can carry.
