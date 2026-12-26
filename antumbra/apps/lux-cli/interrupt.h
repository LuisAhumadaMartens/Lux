#ifndef LUX_CLI_INTERRUPT_H_
#define LUX_CLI_INTERRUPT_H_

#include <atomic>
#include <csignal>
#include <cstdio>
#include <iostream>

namespace lux::cli {

[[nodiscard]] inline std::atomic<int>& ReceivedInterrupt() {
  static_assert(std::atomic<int>::is_always_lock_free);
  static std::atomic<int> number{0};
  return number;
}

extern "C" inline void LuxCliRecordInterrupt(int number) {
  ReceivedInterrupt().store(number);
  static_cast<void>(std::signal(number, SIG_DFL));
}

inline void CatchInterrupts() {
  ReceivedInterrupt().store(0);
  for (const int number : {SIGINT, SIGTERM}) {
    if (std::signal(number, &LuxCliRecordInterrupt) == SIG_IGN) {
      static_cast<void>(std::signal(number, SIG_IGN));
    }
  }
}

[[nodiscard]] inline bool Interrupted() {
  return ReceivedInterrupt().load() != 0;
}

[[nodiscard]] inline int ExitAfterInterrupt(int exit_code) {
  const int number = ReceivedInterrupt().load();
  if (number != 0) {
    std::cout.flush();
    static_cast<void>(std::fflush(nullptr));
    static_cast<void>(std::signal(number, SIG_DFL));
    static_cast<void>(std::raise(number));
  }
  return exit_code;
}

}

#endif
