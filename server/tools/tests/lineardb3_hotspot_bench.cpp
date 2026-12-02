#include "lineardb3.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numeric>
#include <random>
#include <vector>

namespace {

enum Table { map, mapTime, floor, floorTime, biome, lookTime, tableCount };
struct TableSpec {
    const char *path;
    uint32_t keySize;
    uint32_t valueSize;
};
constexpr TableSpec specs[] = {
    {"map.db", 16, 4}, {"mapTime.db", 16, 8}, {"floor.db", 8, 4},
    {"floorTime.db", 8, 8}, {"biome.db", 8, 12}, {"lookTime.db", 8, 8}
};
constexpr uint32_t players = 50;
constexpr uint32_t width = 32;
constexpr uint32_t height = 30;
constexpr uint32_t movement = 9;
constexpr uint32_t area = (width + movement) * height;
constexpr uint32_t hotRows = players * area;
using Key = std::array<int32_t, 4>;
using Clock = std::chrono::steady_clock;

void require(bool result, const char *message) {
    if (!result) {
        std::fprintf(stderr, "benchmark: %s\n", message);
        std::exit(1);
    }
}

Key hotKey(uint32_t player, uint32_t tile, int32_t slot = 0) {
    return {{-12000 + int32_t(player % 10) * 2400 + int32_t(tile % (width + movement)),
             -4800 + int32_t(player / 10) * 2400 + int32_t(tile / (width + movement)),
             slot, 0}};
}

template <typename Value>
void seedRecord(const std::array<FILE *, tableCount> &files, Table table,
                const Key &key, const Value &value) {
    require(sizeof(Value) == specs[table].valueSize, "fixture value size");
    require(std::fwrite(key.data(), specs[table].keySize, 1, files[table]) == 1 &&
            std::fwrite(&value, sizeof(Value), 1, files[table]) == 1, "generate fixture");
}

void generate(uint32_t coldRows) {
    std::array<FILE *, tableCount> files;
    for (unsigned int table = 0; table < tableCount; ++table) {
        const auto &spec = specs[table];
        FILE *file = std::fopen(spec.path, "wb");
        require(file && std::fwrite("Ld2", 3, 1, file) == 1 &&
                std::fwrite(&spec.keySize, 4, 1, file) == 1 &&
                std::fwrite(&spec.valueSize, 4, 1, file) == 1, "generate fixture header");
        files[table] = file;
    }
    std::vector<uint32_t> order(coldRows + hotRows);
    std::iota(order.begin(), order.end(), 0u);
    std::mt19937 rng(0x5eedd);
    std::shuffle(order.begin(), order.end(), rng);
    for (uint32_t id : order) {
        const bool hot = id < hotRows;
        Key key = hot ? hotKey(id / area, id % area) :
            Key{{20000 + int32_t(id % 4096), 20000 + int32_t(id / 4096), 0, 0}};
        const int32_t object = id % 17 == 0 ? 0 : (id % 5 < 2 ? 2 : id % 11 == 0 ? 3 : 1);
        if (!hot || id % 7 != 0) {
            seedRecord(files, map, key, object);
            if (object == 3) {
                key[2] = 2;
                seedRecord(files, map, key, int32_t(1));
                key[2] = 3;
                seedRecord(files, map, key, int32_t(2));
            }
        }
        if (id % 4 != 0) {
            key[2] = 1;
            seedRecord(files, mapTime, key, id % 3 == 0 ? 0.0 : 1900000000.25);
        }
        if (id % (hot ? 8 : 32) == 0) {
            seedRecord(files, floor, key, int32_t(id % 3 == 0 ? 2 : 1));
            seedRecord(files, floorTime, key, id % 9 == 0 ? 0.0 : 1900000000.25);
        }
        if (id % 31 == 0) {
            seedRecord(files, biome, key, std::array<int32_t, 3>{{1, 2, 430000}});
        }
    }
    for (FILE *file : files) {
        require(std::fclose(file) == 0, "close fixture");
    }
}

class HotspotBench {
    std::array<LINEARDB3, tableCount> dbs;
    uint64_t hits = 0;
    uint64_t misses = 0;
    uint64_t writes = 0;

    template <typename Value>
    Value get(Table table, const Key &key) {
        alignas(8) Key alignedKey = key;
        Value value{};
        const int result = LINEARDB3_get(&dbs[table], alignedKey.data(), &value);
        require(result == 0 || result == 1, "read failed");
        hits += result == 0;
        misses += result == 1;
        return value;
    }

    template <typename Value>
    void put(Table table, const Key &key, const Value &value) {
        alignas(8) Key alignedKey = key;
        require(LINEARDB3_put(&dbs[table], alignedKey.data(), &value) == 0, "write failed");
        ++writes;
    }

    void region(uint32_t player, uint32_t start, uint32_t columns) {
        for (uint32_t row : {0u, height}) {
            for (uint32_t col : {start, start + columns}) {
                Key corner = hotKey(player, row * (width + movement));
                corner[0] += col;
                corner[0] /= 100;
                corner[1] /= 100;
                put(lookTime, corner, 1800000000.0);
            }
        }
        for (uint32_t row = 0; row < height; ++row) {
            for (uint32_t col = start; col < start + columns; ++col) {
                Key key = hotKey(player, row * (width + movement) + col);
                const int32_t object = get<int32_t>(map, key);
                get<std::array<int32_t, 3>>(biome, key);
                if (get<int32_t>(floor, key) == 2) {
                    get<double>(floorTime, key);
                }
                if (object == 2) {
                    key[2] = 1;
                    get<double>(mapTime, key);
                } else if (object == 3) {
                    key[2] = 2;
                    if (get<int32_t>(map, key) != 0) {
                        key[2] = 3;
                        get<int32_t>(map, key);
                        key[2] = 4;
                        get<double>(mapTime, key);
                    }
                }
            }
        }
    }

    static double micros(Clock::duration duration) {
        return std::chrono::duration<double, std::micro>(duration).count();
    }

    static void report(const char *operation, std::vector<double> &times) {
        std::sort(times.begin(), times.end());
        const size_t size = times.size();
        std::printf("%s count=%zu p50_us=%.3f p95_us=%.3f p99_us=%.3f\n", operation, size,
                    times[(size * 50 + 99) / 100 - 1], times[(size * 95 + 99) / 100 - 1],
                    times[(size * 99 + 99) / 100 - 1]);
    }

public:
    explicit HotspotBench(bool compact) {
        const auto start = Clock::now();
#ifndef LINEARDB3_BASELINE
        LINEARDB3_setCompactIndex(compact);
#else
        require(!compact, "baseline has no compact layout");
#endif
        LINEARDB3_setMaxLoad(0.8);
        uint64_t bytes = 0;
        uint64_t records = 0;
        for (unsigned int table = 0; table < tableCount; ++table) {
            const auto &spec = specs[table];
            LINEARDB3 &db = dbs[table];
            require(LINEARDB3_open(&db, spec.path, 0, 16, spec.keySize, spec.valueSize) == 0,
                    "open fixture");
#ifdef LINEARDB3_BASELINE
            const unsigned int bucketSize = sizeof(LINEARDB3_FingerprintBucket);
#else
            const unsigned int bucketSize = db.hashTable->bucketSizeBytes;
#endif
            bytes += (db.hashTable->numPages + db.overflowBuckets->numPages) *
                uint64_t(LINEARDB3_BUCKETS_PER_PAGE) * bucketSize;
            bytes += (db.hashTable->pageAreaSize + db.overflowBuckets->pageAreaSize) * sizeof(void *);
            records += LINEARDB3_getNumRecords(&db);
        }
        std::printf("index_bytes=%llu records=%llu open_ms=%.3f\n",
                    (unsigned long long)bytes, (unsigned long long)records,
                    micros(Clock::now() - start) / 1000);
    }

    ~HotspotBench() {
        for (LINEARDB3 &db : dbs) {
            LINEARDB3_close(&db);
        }
    }

    void run(uint32_t passes) {
        std::vector<double> fullTimes, stripTimes, pickupTimes;
        fullTimes.reserve(passes * players);
        stripTimes.reserve(passes * players);
        pickupTimes.reserve(passes * players * 8);
        for (uint32_t player = 0; player < players; ++player) {
            region(player, 0, width + movement);
        }
        hits = misses = writes = 0;
#ifdef LINEARDB3_LOOKUP_STATS
        for (LINEARDB3 &db : dbs) {
            db.fullKeyReadCount = db.falseFingerprintMatchCount = 0;
        }
#endif
        for (uint32_t pass = 0; pass < passes; ++pass) {
            for (uint32_t index = 0; index < players; ++index) {
                const uint32_t player = (index * 17 + pass) % players;
                auto start = Clock::now();
                region(player, 0, width);
                fullTimes.push_back(micros(Clock::now() - start));
                start = Clock::now();
                region(player, width, movement);
                stripTimes.push_back(micros(Clock::now() - start));
                for (uint32_t pickup = 0; pickup < 8; ++pickup) {
                    uint32_t tile = ((pass * 43 + pickup * 131 + player * 17) % area);
                    for (uint32_t id = player * area + tile;
                         id % 7 == 0 || id % 17 == 0; id = player * area + tile) {
                        tile = (tile + 1) % area;
                    }
                    const Key key = hotKey(player, tile);
                    const Key etaKey = hotKey(player, tile, 1);
                    start = Clock::now();
                    const int32_t object = get<int32_t>(map, key);
                    require(object > 0, "missing pickup object");
                    const double eta = object == 2 ? get<double>(mapTime, etaKey) : 0.0;
                    put(map, key, int32_t(0));
                    put(mapTime, etaKey, 0.0);
                    pickupTimes.push_back(micros(Clock::now() - start));
                    put(map, key, object);
                    put(mapTime, etaKey, eta);
                }
            }
        }
        std::printf("get_hits=%llu get_misses=%llu put_calls=%llu\n", (unsigned long long)hits,
                    (unsigned long long)misses, (unsigned long long)writes);
#ifdef LINEARDB3_LOOKUP_STATS
        uint64_t keyReads = 0;
        uint64_t falseMatches = 0;
        for (const LINEARDB3 &db : dbs) {
            keyReads += db.fullKeyReadCount;
            falseMatches += db.falseFingerprintMatchCount;
        }
        std::printf("full_key_reads=%llu false_matches=%llu\n", (unsigned long long)keyReads,
                    (unsigned long long)falseMatches);
#endif
        report("map_32x30", fullTimes);
        report("strip_9x30", stripTimes);
        report("pickup", pickupTimes);
    }
};

}

int main(int argc, char **argv) {
    require(argc == 3, "usage: generate COLD_ROWS | compact PASSES | full PASSES");
    char *end;
    const unsigned long size = std::strtoul(argv[2], &end, 10);
    require(end != argv[2] && *end == '\0', "invalid size");
    if (std::strcmp(argv[1], "generate") == 0) {
        require(size <= 4000000, "at most 4,000,000 cold rows to limit scratch space");
        generate(size);
    } else {
        require(size > 0 && size <= 1000, "invalid pass count");
        const bool compact = std::strcmp(argv[1], "compact") == 0;
        require(compact || std::strcmp(argv[1], "full") == 0, "invalid mode");
        HotspotBench bench(compact);
        bench.run(size);
    }
}
