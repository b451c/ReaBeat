// Prints what the ONNX Runtime loader says about the files next to this program:
// "usable" or the message shown to the user. Built and driven by run.sh.
#include "OrtRuntime.h"

#include <onnxruntime_cxx_api.h>

#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

int main()
{
    // The model loads on a worker thread: first use may come from anywhere
    std::atomic<int> usable{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i)
        threads.emplace_back([&] { usable += OrtRuntime::isUsable() ? 1 : 0; });
    for (auto& t : threads)
        t.join();

    if (usable == 0)
    {
        puts(OrtRuntime::error());
        return 0;
    }
    if (usable != 8)
        return 1;
    Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "test");  // a real call through the loaded API
    puts("usable");
    return 0;
}
