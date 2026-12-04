#!/bin/sh
# Host tests (no hardware, no ESPHome). Run from the repository root; needs g++. In Docker, with the project mounted read-only:
#   docker run --rm -v "$PWD:/src:ro" --entrypoint sh ghcr.io/esphome/esphome:2026.10.0 -c "cp -r /src /work && cd /work && sh tests/run.sh"
set -e
cd "$(dirname "$0")"
for t in test_stm_protocol test_session; do
  g++ -std=c++17 -Wall -I../components/shelly_ht_gen1 -o "/tmp/$t" "$t.cpp"
  "/tmp/$t"
done
