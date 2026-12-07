#include <cstdio>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>
#include <cstddef>
#include <cstring>
#include <assert.h>

using word_t = intptr_t;
constexpr size_t FLAG = 1;

/*
 * Aligning function to improve memory access
 */
inline size_t align(size_t n) {
    return (n + sizeof(word_t) - 1) & ~(sizeof(word_t) - 1);
}

struct Block {
  size_t header;
  struct Block *prev;
  struct Block *next;
  word_t data[1];   // payload pointer
};

typedef struct Block Block;

// Helper functions to encode size and usage in header
inline size_t getSize(Block *block) {return block->header & ~FLAG; };
inline void setSize(Block *block, size_t size) {
    block->header = size | (block->header & FLAG);
}
inline bool isUsed(Block *block) {return block->header & FLAG; }
inline void setUsed(Block *block, bool used) {
    block->header = (block->header & ~FLAG) | (used ? FLAG : 0);
}
inline void setSizeUsed(Block* block, size_t size, bool used) { block->header = size | (used ? FLAG : 0); }

enum class SearchMode {
  FirstFit,
  NextFit,
  BestFit,
};

// Heap start, initialized on first allocation
static Block *heapStart = nullptr;

// Current top
static auto top = heapStart;

// Last successful allocation
static Block *searchStart = heapStart;

static auto searchMode = SearchMode::FirstFit;
static size_t g_reuseCount = 0, g_osCount = 0;

/*
 * Returns total allocation size, including the space for the
 * Block struct.
 */
inline size_t allocSize(size_t size) {
    return size + offsetof(Block, data);
}

/*
 * Request more memory from the OS. We only call if no free
 * blocks are available in the linked list.
 */
Block *requestFromOS(size_t size) {
    // Current heap break, beginning of new allocated block
    auto block = (Block *)sbrk(0);

    // OOM
    if (sbrk(allocSize(size)) == (void *) - 1) {
        return nullptr;
    }
    return block;
}

Block *getHeader(word_t *data) {
    return (Block*)((char*)data - offsetof(Block, data));
}

void resetHeap() {
    if (heapStart == nullptr){
        return;
    }

    // Roll back to start
    (void)brk(heapStart);

    heapStart = nullptr;
    top = nullptr;
    searchStart = nullptr;
}

inline bool canSplit(Block *block, size_t size) {
    return getSize(block) >= size + sizeof(Block);
}

/*
 * Splits a block into two sub blocks.
 * Returs the first block which hold the specified size.
 */
Block* split(Block* block, size_t size) {
    const size_t H = offsetof(Block, data);

    // remaining block starts after allocated block of size
    Block* remaining = (Block*)((char*)block + allocSize(size));
    // current block size - (new size + header)
    size_t remainingPayload = getSize(block) - size - H;

    setSizeUsed(remaining, remainingPayload, false);  // free
    remaining->prev = block;
    remaining->next = block->next;
    if (remaining->next) remaining->next->prev = remaining;

    setSize(block, size);
    block->next = remaining;

    if (top == block) top = remaining;
    return block;
}

/*
 * Allocates a block of specified size from the list.
 */
Block *listAllocate(Block* block, size_t size){
    if (canSplit(block, size)) {
        block = split(block, size);
    }
    setUsed(block, true);

    return block;
}

/*
 * Coalesce adjacent blocks together into one block.
 * Returns the merged block.
 */
Block *coalesce(Block *block) {
    const size_t H = offsetof(Block, data);

    // merge next
    if (block->next && !isUsed(block->next)) {
        Block* next = block->next;
        setSize(block, getSize(block) + getSize(next) + H);
        block->next = next->next;
        if (next->next) next->next->prev = block;
        if (top == next)        top = block;
        if (searchStart == next) searchStart = block;
    }

    // merge prev
    if (block->prev && !isUsed(block->prev)) {
        Block* prev = block->prev;
        setSize(prev, getSize(prev) + getSize(block) + H);
        prev->next = block->next;
        if (block->next) block->next->prev = prev;
        if (top == block)        top = prev;
        if (searchStart == block) searchStart = prev;
        block = prev;
    }
    return block;
}

void init(SearchMode mode) {
    searchMode = mode;
    g_reuseCount = 0, g_osCount = 0;
    resetHeap();
}

// Different memory allocation algorithms

/*
 * First-Fit algorithm - linear search for first block greater
 * than or equal to size.
 */
Block *firstFit(size_t size){
    auto block = heapStart;

    while (block != nullptr) {
        if (isUsed(block) || getSize(block) < size){
            block = block->next;
            continue;
        }
        return block;
    }
    return nullptr;
}


/*
 * Next-Fit - modified first-fit, starts search from last allocated block.
 */
Block *nextFit(size_t size){
    // empty heap
    if (searchStart == nullptr) return nullptr;

    auto start = searchStart;
    auto block = start;

    // search until we find first fitting block, circle around
    // until we reach the start
    do {
        if (!isUsed(block) && getSize(block) >= size){
            searchStart = block;
            return block;
        }
        block = block->next ? block->next : heapStart;
    } while (block != start);
    return nullptr;
}


/*
 * Best-Fit - search until we find the smallest fitting block.
 */
Block *bestFit(size_t size){
    Block* best = nullptr;

    for (Block *b = heapStart; b != nullptr; b = b->next){
        if (isUsed(b) || getSize(b) < size) continue;

        if (getSize(b) == size) return b;

        if (best == nullptr || getSize(b) < getSize(best)){
            best = b;
        }
    }
    return best;
}

Block *findBlock(size_t size){
    switch (searchMode) {
        case SearchMode::FirstFit:
            return firstFit(size);
        case SearchMode::NextFit:
            return nextFit(size);
        case SearchMode::BestFit:
            return bestFit(size);
        default:
            return nullptr;
    }
}

/*
 * Allocate a block of memory of (at least) 'size' bytes.
 */
word_t *alloc(size_t size) {
    size = align(size);

    // if reusing a free block
    if (auto block = findBlock(size)){
        ++g_reuseCount;
        // returned block from splitting
        block = listAllocate(block, size);
        searchStart = block;
        return block->data;
    }

    // Request block from OS
    auto block = requestFromOS(size);
    if (!block) return nullptr;
    ++g_osCount;
    setSizeUsed(block, size, true);

    if (heapStart == nullptr){
        heapStart = block;
    }

    // block chaining
    if (top != nullptr) {
        top->next = block;
    }
    block->prev = top;
    block->next = nullptr;
    top = block;
    // set searchStart to last alloc, block
    searchStart = block;

    // return payload
    return block->data;
}

/*
 * Frees a block given the payload pointer.
 */
void free(word_t *data){
    Block* block = getHeader(data);
    setUsed(block, false);
    coalesce(block);
}

#ifdef BENCH
#include <chrono>

// Benchmark harness

//xorshift64
static uint64_t benchRng = 0x9E3779B97F4A7C15ULL;

static inline uint64_t benchRand() {
    benchRng ^= benchRng << 13;
    benchRng ^= benchRng >> 7;
    benchRng ^= benchRng << 17;
    return benchRng;
}

// Size mix: 80% small, 15% medium, 5% large (all word-aligned requests).
static inline size_t benchSize() {
    uint64_t r = benchRand() % 100;
    if (r < 80) return 8   + (benchRand() % 56);    //   8..63
    if (r < 95) return 64  + (benchRand() % 448);   //  64..511
    return              512 + (benchRand() % 3584); // 512..4095
}

struct BenchResult {
    const char* name;
    double  opsPerSec;
    size_t  peakHeap;      // max bytes ever handed out by sbrk
    size_t  freeBytes;     // total free payload at end of workload
    size_t  largestFree;   // biggest single free block (external frag proxy)
    size_t  freeBlocks;    // number of free blocks
    size_t  successes;     // allocs that returned non-null
    size_t  reuseCount;
    size_t  osCount;
};

static constexpr size_t BENCH_MAX_LIVE = 512;
static word_t* livePtrs[BENCH_MAX_LIVE];

static BenchResult runBench(SearchMode mode, const char* label, size_t iterations) {
    init(mode);
    benchRng = 0x9E3779B97F4A7C15ULL;
    size_t liveCount = 0;
    size_t peakHeap = 0;
    size_t successes = 0;

    auto t0 = std::chrono::steady_clock::now();

    for (size_t i = 0; i < iterations; ++i) {
        // Allocate if the live set is empty or a coin flip says so, unless full
        bool doAlloc = (liveCount == 0) ||
                       (liveCount < BENCH_MAX_LIVE && (benchRand() & 1));
        if (doAlloc) {
            word_t* p = alloc(benchSize());
            if (!p) break;                     // OOM
            livePtrs[liveCount++] = p;
            ++successes;
        } else {
            size_t idx = benchRand() % liveCount;
            free(livePtrs[idx]);
            livePtrs[idx] = livePtrs[--liveCount];   // swap-remove
        }

        // Track peak heap
        if (heapStart) {
            size_t used = (size_t)((char*)sbrk(0) - (char*)heapStart);
            if (used > peakHeap) peakHeap = used;
        }
    }

    auto t1 = std::chrono::steady_clock::now();
    double secs = std::chrono::duration<double>(t1 - t0).count();
    double opsPerSec = secs > 0.0 ? (double)successes / secs : 0.0;

    // Fragmentation snapshot before cleanup frees
    size_t freeBytes = 0, largestFree = 0, freeBlocks = 0;
    for (Block* b = heapStart; b; b = b->next) {
        if (!isUsed(b)) {
            size_t s = getSize(b);
            freeBytes += s;
            if (s > largestFree) largestFree = s;
            ++freeBlocks;
        }
    }

    // Release remaining live blocks
    while (liveCount > 0) free(livePtrs[--liveCount]);

    return { label, opsPerSec, peakHeap, freeBytes, largestFree, freeBlocks, successes, g_reuseCount, g_osCount };
}

void runAllBenchmarks(size_t iterations = 100000) {
    BenchResult r[3] = {
        runBench(SearchMode::FirstFit, "First-fit", iterations),
        runBench(SearchMode::NextFit,  "Next-fit",  iterations),
        runBench(SearchMode::BestFit,  "Best-fit",  iterations),
    };

    printf("\n=== Benchmark: %zu iterations, max %zu live, seed fixed ===\n",
           iterations, BENCH_MAX_LIVE);
    printf("%-10s %10s %12s %8s %10s %10s %12s\n",
           "Policy", "ops/sec", "peak heap", "reuse%", "OSallocs",
           "largest", "total-free");
    for (auto& x : r) {
        double reusePct = x.successes
                        ? 100.0 * (double)x.reuseCount / (double)x.successes
                        : 0.0;
        printf("%-10s %10.0f %12zu %7.1f%% %10zu %10zu %12zu\n",
               x.name, x.opsPerSec, x.peakHeap, reusePct, x.osCount,
               x.largestFree, x.freeBytes);
    }
    putchar('\n');
}
#endif

int main() {
    // --------------------------------------
    // Test Case 1: Alignment test
    auto p1 = alloc(3);
    auto plb = getHeader(p1);
    assert(getSize(plb) == sizeof(word_t));

    // --------------------------------------
    // Test Case 2: Exact amount of aligned bytes
    auto p2 = alloc(8);
    auto p2b = getHeader(p2);
    assert(getSize(p2b) == 8);

    // --------------------------------------
    // Test Case 3: Free should mark a block for use
    free(p2);
    assert(isUsed(p2b) == false);

    // --------------------------------------
    // Test Case 4: Block is reused
    auto p3 = alloc(8);
    auto p3b = getHeader(p3);
    assert(getSize(p3b) == 8);
    assert(p3b == p2b);

    // --------------------------------------
    // Test case 5: Next search start position
    //
    init(SearchMode::NextFit);
    // [[8, 1], [8, 1], [8, 1]]
    alloc(8);
    alloc(8);
    alloc(8);

    // [[8, 1], [8, 1], [8, 1], [16, 1], [16, 1]]
    auto o1 = alloc(16);
    // printf("searchStart is at o1: %p\n", (void*)searchStart);
    auto o2 = alloc(16);
    // printf("searchStart is at o2: %p\n", (void*)searchStart);

    // [[8, 1], [8, 1], [8, 1], [16, 0], [16, 0]]
    free(o1);
    free(o2);

    // [[8, 1], [8, 1], [8, 1], [16, 0], [16, 1]]
    // o3 is a new allocation, which forces searchStart to move to o1
    auto o3 = alloc(16);
    // printf("searchStart is now at o1: %p\n", (void*)searchStart);

    // Start position from o3:
    assert(searchStart == getHeader(o3));

    // [[8, 1], [8, 1], [8, 1], [16, 1], [16, 1]]
    //                           ^ start here
    alloc(16);
    auto o4 = alloc(16);
    assert(o3 != o4);   // check that reused blocks are marked as used


    // --------------------------------------
    // Test case 6: Best-fit search
    //
    init(SearchMode::BestFit);
    // [[8, 1], [64, 1], [8, 1], [16, 1]]
    alloc(8);
    auto z1 = alloc(64);
    alloc(8);
    auto z2 = alloc(16);

    // Free the last 16
    free(z2);

    // Free 64:
    free(z1);

    // [[8, 1], [64, 0], [8, 1], [16, 0]]

    // Reuse the last 16 block:
    auto z3 = alloc(16);
    assert(getHeader(z3) == getHeader(z2));

    // [[8, 1], [64, 0], [8, 1], [16, 1]]

    // Reuse 64, splitting it to 16, and 24 (including header)
    z3 = alloc(16);
    assert(getHeader(z3) == getHeader(z1));
    assert(getSize(getHeader(z3)->next) == 24);

    // [[8, 1], [16, 1], [24, 0], [8, 1], [16, 1]]
    puts("\nAll assertions passed!\n");

    // Benchmarks if you care...
    #ifdef BENCH
        runAllBenchmarks();
    #endif
}
