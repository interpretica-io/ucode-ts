#!/bin/bash
# Copyright (C) 2025-2026 Interpretica Unipessoal Lda
#
# Ensure the ucode binaries under test exist on the agent and stage the input
# generator.  Idempotent: an already-built tree is left alone.
#
#   build.sh <ucode-src-dir>
#
# Builds, if missing:
#   <src>/build-asan/ucode   ucode + libucode.so, -fsanitize=address,undefined
#   <src>/build-rel/ucode    release build (honest SIGSEGV reality check)
# Stages:
#   <src>/ucode_gen.py       the nested-source generator
#   <src>/gen/               scratch dir for generated inputs
set -u
SELF_DIR="$(cd "$(dirname "$0")" && pwd -P)"
SRC="${1:?usage: build.sh <ucode-src-dir>}"

if [ ! -d "${SRC}" ]; then
    echo "build.sh: ucode source dir ${SRC} does not exist" >&2
    exit 1
fi
cd "${SRC}" || exit 1

NPROC="$(nproc 2>/dev/null || echo 2)"

if [ ! -x "${SRC}/build-asan/ucode" ]; then
    echo "build.sh: configuring+building build-asan"
    cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug \
        -DCMAKE_C_FLAGS="-g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fsanitize-recover=all" \
        -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined" \
        -DCMAKE_SHARED_LINKER_FLAGS="-fsanitize=address,undefined" \
        -DCMAKE_MODULE_LINKER_FLAGS="-fsanitize=address,undefined" \
        -DBUILD_OPTIMIZE_SIZE=OFF -DCOMPILE_SUPPORT=ON >/dev/null 2>&1
    cmake --build build-asan -j"${NPROC}" --target ucode >/dev/null 2>&1
fi
if [ ! -x "${SRC}/build-rel/ucode" ]; then
    echo "build.sh: configuring+building build-rel"
    cmake -S . -B build-rel -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_OPTIMIZE_SIZE=OFF -DCOMPILE_SUPPORT=ON >/dev/null 2>&1
    cmake --build build-rel -j"${NPROC}" --target ucode >/dev/null 2>&1
fi

cp -f "${SELF_DIR}/ucode_gen.py" "${SRC}/ucode_gen.py"
cp -f "${SELF_DIR}/ucode_fuzz_gen.py" "${SRC}/ucode_fuzz_gen.py"
mkdir -p "${SRC}/gen" "${SRC}/genfuzz"

ok=0
[ -x "${SRC}/build-asan/ucode" ] && echo "build.sh: asan  OK ${SRC}/build-asan/ucode" || { echo "build.sh: asan  MISSING" >&2; ok=1; }
[ -x "${SRC}/build-rel/ucode" ]  && echo "build.sh: rel   OK ${SRC}/build-rel/ucode"  || { echo "build.sh: rel   MISSING" >&2; ok=1; }
[ -f "${SRC}/ucode_gen.py" ]       && echo "build.sh: gen   OK ${SRC}/ucode_gen.py"
[ -f "${SRC}/ucode_fuzz_gen.py" ]  && echo "build.sh: fgen  OK ${SRC}/ucode_fuzz_gen.py"
exit ${ok}
