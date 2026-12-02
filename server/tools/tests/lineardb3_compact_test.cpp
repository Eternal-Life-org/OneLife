#include "lineardb3.h"
#include "murmurhash2_64.cpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        std::exit(1); \
    } \
} while (false)

using Key = std::array<uint64_t, 2>;

static Key keyFor(uint32_t id) {
    return {{id, id * UINT64_C(2654435761) + 17}};
}

static uint64_t valueFor(uint32_t id, bool updated = false) {
    return (static_cast<uint64_t>(id) << 32) |
        static_cast<uint32_t>(id * 2246822519u + (updated ? 32 : 31));
}

static void put(LINEARDB3 &db, uint32_t id, bool updated = false) {
    const Key key = keyFor(id);
    const uint64_t value = valueFor(id, updated);
    CHECK(LINEARDB3_put(&db, key.data(), &value) == 0);
}

static void get(LINEARDB3 &db, uint32_t id, bool updated = false) {
    const Key key = keyFor(id);
    uint64_t value;
    CHECK(LINEARDB3_get(&db, key.data(), &value) == 0);
    CHECK(value == valueFor(id, updated));
}

static void miss(LINEARDB3 &db, uint32_t id) {
    const Key key = keyFor(id);
    uint64_t value;
    CHECK(LINEARDB3_get(&db, key.data(), &value) == 1);
}

static uint64_t indexBytes(const LINEARDB3 &db) {
    return (db.hashTable->numPages + db.overflowBuckets->numPages) *
        uint64_t(LINEARDB3_BUCKETS_PER_PAGE) * db.hashTable->bucketSizeBytes +
        (db.hashTable->pageAreaSize + db.overflowBuckets->pageAreaSize) *
        sizeof(void *);
}

static void open(LINEARDB3 &db, const char *path, bool compact, uint32_t base) {
    LINEARDB3_setCompactIndex(compact);
    CHECK(LINEARDB3_open(&db, path, 0, base, sizeof(Key), sizeof(uint64_t)) == 0);
}

static void verifySequential(LINEARDB3 &db, uint32_t records, bool updated) {
    CHECK(LINEARDB3_getNumRecords(&db) == records);
    for (uint32_t id = 0; id < records; ++id) {
        get(db, id, updated && id % 3 == 0);
        miss(db, UINT32_MAX - id);
    }
    LINEARDB3_Iterator iterator;
    LINEARDB3_Iterator_init(&db, &iterator);
    Key key;
    uint64_t value;
    for (uint32_t id = 0; id < records; ++id) {
        CHECK(LINEARDB3_Iterator_next(&iterator, key.data(), &value) == 1);
        CHECK(key == keyFor(id));
        CHECK(value == valueFor(id, updated && id % 3 == 0));
    }
    CHECK(LINEARDB3_Iterator_next(&iterator, key.data(), &value) == 0);
}

static void testFallback() {
    LINEARDB3_setMaxLoad(0.8);
    LINEARDB3 db;
    open(db, "fallback.db", true, 3);
    CHECK(db.compactFingerprintBytes == 0);
    CHECK(db.hashTable->bucketSizeBytes == 68);
    for (uint32_t id = 0; id < 20000; ++id) {
        put(db, id);
    }
    CHECK(db.hashTableSizeA > 3);
    verifySequential(db, 20000, false);
    LINEARDB3_close(&db);
}

static void testTwoByte(uint32_t records) {
    const uint32_t base = 65537;
    LINEARDB3_setMaxLoad(0.05);
    uint64_t keyReads = 0;
    uint64_t falseMatches = 0;
    uint64_t largeIndex = 0;
    uint32_t finalBuckets = 0;
    for (bool compact : {false, true}) {
        LINEARDB3 db;
        const char *path = compact ? "compact.db" : "full.db";
        open(db, path, compact, base);
        CHECK(db.hashTable->bucketSizeBytes == (compact ? 52u : 68u));
        for (uint32_t id = 0; id < records; ++id) {
            put(db, id);
            if (id % 17 == 0) {
                get(db, id);
                miss(db, UINT32_MAX - id);
            }
        }
        CHECK(db.hashTableSizeA >= base * 4);
        for (uint32_t id = 0; id < records; id += 3) {
            put(db, id, true);
        }
        verifySequential(db, records, true);
        if (!compact) {
            keyReads = db.fullKeyReadCount;
            falseMatches = db.falseFingerprintMatchCount;
            finalBuckets = db.hashTableSizeB;
            largeIndex = indexBytes(db);
        } else {
            CHECK(keyReads == db.fullKeyReadCount);
            CHECK(falseMatches == db.falseFingerprintMatchCount);
            CHECK(finalBuckets == db.hashTableSizeB);
            CHECK(indexBytes(db) < largeIndex);
            std::printf("multi-round: buckets=%u index_bytes=%llu->%llu "
                        "full_key_reads=%llu false_matches=%llu\n", finalBuckets,
                        (unsigned long long)largeIndex,
                        (unsigned long long)indexBytes(db),
                        (unsigned long long)keyReads,
                        (unsigned long long)falseMatches);
        }
        LINEARDB3_close(&db);

        open(db, path, !compact, 2);
        CHECK(db.hashTable->bucketSizeBytes == (compact ? 68u : 52u));
        verifySequential(db, records, true);
        LINEARDB3_close(&db);
    }

    FILE *raw = std::fopen("expected.raw", "wb");
    CHECK(raw != nullptr);
    for (uint32_t id = 0; id < records; ++id) {
        const Key key = keyFor(id);
        const uint64_t value = valueFor(id, id % 3 == 0);
        CHECK(std::fwrite(key.data(), sizeof(key), 1, raw) == 1);
        CHECK(std::fwrite(&value, sizeof(value), 1, raw) == 1);
    }
    CHECK(std::fclose(raw) == 0);
}

static uint32_t fingerprintFor(uint32_t id, uint32_t mod) {
    const Key key = keyFor(id);
    uint64_t hash = MurmurHash64(key.data(), sizeof(key), 0xb9115a39);
    if (hash % mod == 0) {
        hash = hash == UINT64_MAX ? hash - 1 : hash + 1;
    }
    return hash % mod;
}

static std::pair<uint32_t, uint32_t> findCollision(uint32_t mod) {
    std::unordered_map<uint32_t, uint32_t> seen;
    for (uint32_t id = 100000000; id < 100500000; ++id) {
        const auto result = seen.emplace(fingerprintFor(id, mod), id);
        if (!result.second) {
            return {result.first->second, id};
        }
    }
    CHECK(false);
    return {};
}

static void testOverflowAndCollision() {
    const uint32_t base = 65537;
    LINEARDB3_setMaxLoad(64.5 / (8 * base));
    std::vector<uint32_t> chain;
    uint32_t zeroQuotient = 0;
    uint64_t reads = 0;
    uint64_t collisions = 0;
    for (bool compact : {false, true}) {
        LINEARDB3 db;
        open(db, compact ? "compact-chain.db" : "full-chain.db", compact, base);
        if (chain.empty()) {
            for (uint32_t id = 1; id < 20000000 &&
                 (chain.size() < 60 || zeroQuotient == 0); ++id) {
                const uint32_t fingerprint = fingerprintFor(id, db.fingerprintMod);
                if (fingerprint < base) {
                    zeroQuotient = id;
                } else if (fingerprint % base == 0 && chain.size() < 60) {
                    chain.push_back(id);
                }
            }
            CHECK(chain.size() == 60 && zeroQuotient != 0);
        }
        for (uint32_t id : chain) {
            put(db, id);
        }
        CHECK(db.hashTableSizeB == base && db.maxOverflowDepth >= 7);
        put(db, zeroQuotient);
        get(db, zeroQuotient);

        const auto pair = findCollision(db.fingerprintMod);
        put(db, pair.first);
        const uint64_t before = db.falseFingerprintMatchCount;
        miss(db, pair.second);
        CHECK(db.falseFingerprintMatchCount == before + 1);
        put(db, pair.second);
        put(db, pair.second, true);

        for (uint32_t id = 20000000; id < 20000003; ++id) {
            put(db, id);
        }
        CHECK(db.hashTableSizeB > base);
        for (uint32_t id : chain) {
            get(db, id);
        }
        get(db, zeroQuotient);
        get(db, pair.first);
        get(db, pair.second, true);
        CHECK(LINEARDB3_getNumRecords(&db) == 66);
        if (!compact) {
            reads = db.fullKeyReadCount;
            collisions = db.falseFingerprintMatchCount;
        } else {
            CHECK(reads == db.fullKeyReadCount);
            CHECK(collisions == db.falseFingerprintMatchCount);
            std::printf("overflow/collision: depth=%u full_key_reads=%llu "
                        "false_matches=%llu\n", db.maxOverflowDepth,
                        (unsigned long long)reads, (unsigned long long)collisions);
        }
        LINEARDB3_close(&db);
    }
}

static void testOneByte() {
    const uint32_t base = 8388609;
    const uint32_t records = 10000;
    const uint32_t splits = 65536;
    LINEARDB3_setMaxLoad(double(records) / ((base + splits) * LINEARDB3_RECORDS_PER_BUCKET));
    LINEARDB3 db;
    CHECK(LINEARDB3_open(&db, "one-byte.db", 0, base, sizeof(Key), sizeof(uint64_t)) == 0);
    CHECK(db.compactFingerprintBytes == 1);
    CHECK(db.hashTable->bucketSizeBytes == 44);
    bool hasMovingKey = false;
    for (uint32_t id = 0; id < records; ++id) {
        if (!hasMovingKey && db.hashTableSizeB == base) {
            const uint32_t fingerprint = fingerprintFor(id, db.fingerprintMod);
            hasMovingKey = fingerprint % base < splits && (fingerprint / base & 1) != 0;
        }
        put(db, id);
    }
    CHECK(hasMovingKey && db.hashTableSizeB >= base + splits);
    for (uint32_t id = 0; id < records; id += 3) {
        put(db, id, true);
    }
    verifySequential(db, records, true);
    LINEARDB3_close(&db);
    std::puts("one-byte layout and expansion: ok");
}

int main(int argc, char **argv) {
    CHECK(argc >= 2);
    const std::string mode = argv[1];
    if (mode == "wide" && argc == 2) {
        testOneByte();
    } else if ((mode == "test" || mode == "verify-legacy") && argc == 3) {
        const unsigned long records = std::strtoul(argv[2], nullptr, 10);
        CHECK(records >= 105000 && records <= 1000000);
        if (mode == "test") {
            testFallback();
            testTwoByte(records);
            testOverflowAndCollision();
        } else {
            LINEARDB3_setMaxLoad(0.05);
            LINEARDB3 db;
            open(db, "from-legacy.db", true, 2);
            CHECK(db.compactFingerprintBytes == 2);
            verifySequential(db, records, true);
            LINEARDB3_close(&db);
        }
    } else {
        return 2;
    }
    return 0;
}
