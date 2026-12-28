// Deterministic allocator microbenchmark helper.
// This process is run with LD_PRELOAD to compare allocator implementations.
// It never modifies the application's allocator; it is a standalone benchmark.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

uint64_t peak_rss_kb() {
    FILE* f = std::fopen("/proc/self/status", "r");
    if (!f) return 0;
    char line[256];
    uint64_t rss = 0;
    while (std::fgets(line, sizeof(line), f)) {
        if (std::strncmp(line, "VmHWM:", 6) == 0) {
            std::sscanf(line + 6, "%llu", reinterpret_cast<unsigned long long*>(&rss));
            break;
        }
    }
    std::fclose(f);
    return rss;
}

struct Block {
    void* ptr;
    size_t size;
};

} // namespace

int main(int argc, char** argv) {
    long iterations = 200000;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--iterations") == 0 && i + 1 < argc) {
            iterations = std::strtol(argv[++i], nullptr, 10);
        }
    }
    if (iterations < 100) iterations = 100;
    if (iterations > 50000000) iterations = 50000000;

    const char* label = std::getenv("VELOCITY_ALLOC_LABEL");
    if (!label) label = "unknown";

    std::vector<Block> blocks;
    blocks.reserve(4096);
    uint64_t state = 0x9e3779b97f4a7c15ULL;

    auto next_rand = [&]() -> uint64_t {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
    };

    auto start = std::chrono::steady_clock::now();
    for (long i = 0; i < iterations; ++i) {
        uint64_t r = next_rand();
        size_t size = 16 + static_cast<size_t>(r % 4081);
        if (blocks.size() >= 512) {
            size_t idx = static_cast<size_t>((r >> 16) % blocks.size());
            std::free(blocks[idx].ptr);
            blocks[idx] = blocks.back();
            blocks.pop_back();
        }
        void* p = std::malloc(size);
        if (!p) {
            std::fprintf(stderr, "allocation failure\n");
            return 3;
        }
        static_cast<unsigned char*>(p)[0] = static_cast<unsigned char>(r);
        blocks.push_back(Block{p, size});
        if ((i & 3) == 0) {
            // Force a realloc path periodically.
            size_t idx = static_cast<size_t>((r >> 24) % blocks.size());
            size_t new_size = blocks[idx].size + 32;
            void* q = std::realloc(blocks[idx].ptr, new_size);
            if (q) {
                blocks[idx].ptr = q;
                blocks[idx].size = new_size;
                static_cast<unsigned char*>(q)[0] = 1;
            }
        }
    }
    auto end = std::chrono::steady_clock::now();
    for (auto& b : blocks) std::free(b.ptr);

    double elapsed_ns = std::chrono::duration<double, std::nano>(end - start).count();
    double ns_per_op = elapsed_ns / static_cast<double>(iterations);
    std::printf("allocator=%s\n", label);
    std::printf("iterations=%ld\n", iterations);
    std::printf("ns_per_op=%.2f\n", ns_per_op);
    std::printf("peak_rss_kb=%llu\n", static_cast<unsigned long long>(peak_rss_kb()));
    return 0;
}
