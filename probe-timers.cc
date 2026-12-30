#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>
int main() {
  std::system("ps -o pid,ppid,pri,nice,comm -p $PPID");
  std::mutex mutex;
  std::unique_lock guard(mutex);
  std::condition_variable cv;
  for (int ms : {10, 20}) {
    std::vector<double> times;
    for (int i=0;i<80;++i) {
      auto start=std::chrono::steady_clock::now();
      if (ms==10) cv.wait_until(guard,start+std::chrono::milliseconds(ms));
      else std::this_thread::sleep_for(std::chrono::milliseconds(ms));
      times.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
    }
    std::sort(times.begin(),times.end());
    std::cout << ms << "ms waits: p50 " << times[40] << " p95 " << times[76] << " max " << times.back() << " ms\n";
  }
}
