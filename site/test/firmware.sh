#!/bin/sh
# Builds firmware.cpp and runs it. Needs only g++ or another C++ compiler.
set -e
cd "$(dirname "$0")/../.."
mkdir -p .pio
"${CXX:-g++}" -std=gnu++17 -O1 -o .pio/firmware-on-a-port site/test/firmware.cpp \
    lib/adapter_core/src/*.cpp \
    -Ilib/adapter_core/src -Isrc -Itest/test_can/fake -Itest/test_main/fake
exec .pio/firmware-on-a-port
