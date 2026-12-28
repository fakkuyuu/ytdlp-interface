// Regression check for upstream #390 and #391. Only touches a new temporary directory.
#include "queue_storage.hpp"
#include <atomic>
#include <barrier>
#include <cassert>
#include <chrono>
#include <iostream>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

using namespace queue_storage;
using namespace std::chrono_literals;

struct sandbox
{
    fs::path root = fs::temp_directory_path() / ("queue-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    sandbox() { if(!fs::create_directory(root)) throw std::runtime_error("Test directory already exists"); }
    ~sandbox() { std::error_code ignored; fs::remove_all(root, ignored); }
};

const std::string url = "https://example.invalid/item";
const json old_record = {{"title", "before"}};
const json new_record = {{"title", "新しい動画 🎬"}};

#ifdef _WIN32
// A second reader, not a second writer, is sufficient to prevent replacement.
struct reader
{
    HANDLE h;
    explicit reader(const fs::path &path) :
        h(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr))
    {
        assert(h != INVALID_HANDLE_VALUE);
    }
    void close() { if(h != INVALID_HANDLE_VALUE) { CloseHandle(h); h = INVALID_HANDLE_VALUE; } }
    ~reader() { close(); }
};

void sharing(const fs::path &folder, bool baseline, bool source)
{
    store cache(folder);
    const auto path = folder / (key(url) + ".json");
    auto tmp = path;
    tmp += ".tmp";
    assert(cache.save_data(url, old_record));
    // Denying delete on the rename source gives error 32. On the destination
    // Windows can also return error 5 even though the file is writable.
    if(source) std::ofstream{tmp}.close();
    reader lock(source ? tmp : path);
    if(!source && !baseline)
    {
        // An unchanged save must succeed without replacing a locked file.
        assert(cache.save_data(url, old_record));
        assert(error_message().empty() && !fs::exists(tmp));
        std::cout << "Unchanged data: saved without replacement" << std::endl;
    }
    std::atomic<bool> returned{false};
    std::thread release([&] {
        const auto deadline = std::chrono::steady_clock::now() + 3s;
        while(!returned && !(source ? fs::file_size(tmp)>0 : fs::exists(tmp)) && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(1ms);
        std::this_thread::sleep_for(75ms);
        lock.close();
    });
    auto begin = std::chrono::steady_clock::now();
    const bool saved = cache.save_data(url, new_record);
    returned = true;
    release.join();
    const std::string msg = error_message();
    std::cout << (source ? "Temp" : "Destination") << " reader: " << (saved ? "OK" : msg) << std::endl;
    assert(saved != baseline);
    if(!baseline || !source) assert(!fs::exists(tmp));
    assert(cache.read_data(url) == (baseline ? old_record : new_record));
    if(baseline)
    {
        assert(msg.find("Replacing file, system error 32") != std::string::npos ||
               (!source && msg.find("Replacing file, system error 5") != std::string::npos));
        std::cout << "Unmodified v2.21.1: reproduced replacement failure with one writer" << std::endl;
        return;
    }
    assert(msg.empty());
    if(source) return;
    assert(std::chrono::steady_clock::now() - begin < 3s);
    {
        reader held(path);
        begin = std::chrono::steady_clock::now();
        assert(!cache.save_data(url, old_record));
        const auto elapsed = std::chrono::steady_clock::now() - begin;
        assert(elapsed < 4s);
        assert(error_message().find("Replacing file, system error 32") != std::string::npos ||
               error_message().find("Replacing file, system error 5") != std::string::npos);
        assert(!fs::exists(tmp));
        assert(cache.read_data(url) == new_record);
        std::cout << "Persistent lock: bounded failure in "
                  << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()
                  << " ms, original intact, no temporary file" << std::endl;
    }
    assert(cache.save_data(url, old_record));
    assert(cache.read_data(url) == old_record);
    assert(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_READONLY));
    assert(!cache.save_data(url, new_record));
    assert(!fs::exists(tmp) && cache.read_data(url) == old_record);
    assert(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL));
    std::cout << "Recovery after unlocking and read-only destination OK" << std::endl;
}
#endif

json packet(int i)
{
    return {{"id",i},{"payload",std::string(8192 + i, char('a'+i%26))}};
}

void concurrent(const fs::path &folder)
{
    store cache(folder);
    assert(cache.save_data(url, packet(0)));
    constexpr int writes = 80;
    std::atomic<int> failed{0}, bad_reads{0};
    std::barrier<> start(6);
    std::vector<std::thread> workers;
    for(int t = 0; t < 6; ++t)
        workers.emplace_back([&,t] {
            store local(folder);
            start.arrive_and_wait();
            if(t < 4)
            {
                for(int i=1; i<=writes; ++i)
                    if(!local.save_data(url, packet(t*writes+i))) ++failed;
            }
            else
            {
                for(int i=0; i<2*writes; ++i)
                {
                    auto value = local.read_data(url);
                    if(!value.is_object() || !value.contains("id") || value != packet(value.at("id").get<int>())) ++bad_reads;
                }
            }
        });
    for(auto &worker : workers) worker.join();
    std::cout << "320 concurrent saves + 320 reads: " << failed << " failed writes, " << bad_reads << " invalid snapshots" << std::endl;
    assert(!failed && !bad_reads);
    assert(!fs::exists(folder / (key(url)+".json.tmp")));
    assert(cache.mark_done(url) && cache.is_done(url));
    assert(cache.clear_done(url) && !cache.is_done(url));
    assert(cache.save_data(url, new_record) && cache.read_data(url) == new_record);
    assert(cache.reset(url) && !cache.has_data(url));
    assert(error_message().empty());
    std::cout << "Completion records, Unicode and reset OK" << std::endl;
}

int main(int argc, char **argv)
{
    sandbox d;
    auto dir = d.root / "unfinished_qitems";
#ifdef _WIN32
    if(argc >= 2) { sharing(dir, std::string_view(argv[1]) == "baseline", argc > 2); return 0; }
#endif
    concurrent(dir);
}
