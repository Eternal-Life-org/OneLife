#!/usr/bin/env bash
set -euo pipefail

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
server_dir=$(CDPATH= cd -- "$script_dir/../.." && pwd)
work_dir=$(mktemp -d "${TMPDIR:-/tmp}/lineardb3-compact-test.XXXXXX")
trap 'rm -rf "$work_dir"' EXIT

cxx=${CXX:-g++}
records=${LINEARDB3_TEST_RECORDS:-120000}
legacy_ref=${LINEARDB3_LEGACY_REF:-0a68a3e8}
flags=(-std=c++11 -O2)
hash_flags=()
if [[ ${LINEARDB3_TEST_X86_HASH:-0} == 1 ]]; then
    hash_flags+=(-DENVIRONMENT64)
fi
if [[ ${LINEARDB3_SANITIZE:-0} == 1 ]]; then
    flags+=(-fsanitize=address,undefined -fno-sanitize-recover=all -g)
fi

"$cxx" "${flags[@]}" ${hash_flags[@]+"${hash_flags[@]}"} -DLINEARDB3_LOOKUP_STATS -I"$server_dir" \
    "$script_dir/lineardb3_compact_test.cpp" \
    "$server_dir/lineardb3.cpp" \
    -o "$work_dir/lineardb3_compact_test"

cd -- "$work_dir"
./lineardb3_compact_test test "$records"
cmp compact.db full.db
if [[ ${LINEARDB3_TEST_WIDE:-0} == 1 ]]; then
    ./lineardb3_compact_test wide
fi

mkdir legacy
for file in lineardb3.h lineardb3.cpp murmurhash2_64.cpp; do
    git -C "$server_dir" show "${legacy_ref}:server/$file" > "legacy/$file"
done
"$cxx" -std=c++11 -O2 ${hash_flags[@]+"${hash_flags[@]}"} -Ilegacy "$script_dir/lineardb3_fixture.cpp" \
    legacy/lineardb3.cpp -o legacy_fixture
./legacy_fixture verify compact.db 16 8 expected.raw
./legacy_fixture write from-legacy.db 16 8 expected.raw
./lineardb3_compact_test verify-legacy "$records"
cmp compact.db from-legacy.db
printf 'Ld2 interoperability with %s: ok\n' "$legacy_ref"

if [[ ${LINEARDB3_BENCH:-0} == 1 ]]; then
    cold_rows=${LINEARDB3_BENCH_COLD_ROWS:-800000}
    passes=${LINEARDB3_BENCH_PASSES:-12}
    bench="$script_dir/lineardb3_hotspot_bench.cpp"
    "$cxx" -std=c++11 -O2 ${hash_flags[@]+"${hash_flags[@]}"} -Ilegacy -DLINEARDB3_BASELINE "$bench" \
        legacy/lineardb3.cpp -o bench-legacy
    "$cxx" -std=c++11 -O2 ${hash_flags[@]+"${hash_flags[@]}"} -I"$server_dir" "$bench" \
        "$server_dir/lineardb3.cpp" -o bench-current
    "$cxx" -std=c++11 -O2 ${hash_flags[@]+"${hash_flags[@]}"} -I"$server_dir" -DLINEARDB3_LOOKUP_STATS "$bench" \
        "$server_dir/lineardb3.cpp" -o bench-stats
    mkdir seed trial
    (cd seed && ../bench-current generate "$cold_rows")
    for order in 'legacy full compact' 'compact legacy full' 'full compact legacy'; do
        for mode in $order; do
            cp seed/*.db trial/
            printf '\nlatency (%s)\n' "$mode"
            if [[ $mode == legacy ]]; then
                (cd trial && ../bench-legacy full "$passes")
            else
                (cd trial && ../bench-current "$mode" "$passes")
            fi
        done
    done
    for mode in full compact; do
        cp seed/*.db trial/
        (cd trial && ../bench-stats "$mode" "$passes") > "$mode.stats"
        printf '\nkey reads (%s): ' "$mode"
        grep '^full_key_reads=' "$mode.stats"
    done
    diff -u <(grep '^full_key_reads=' full.stats) <(grep '^full_key_reads=' compact.stats)
fi
