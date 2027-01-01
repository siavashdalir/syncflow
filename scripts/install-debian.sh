#!/usr/bin/env bash
set -euo pipefail

if [[ "${EUID}" -eq 0 ]]; then
  APT=(apt-get)
else
  APT=(sudo apt-get)
fi

"${APT[@]}" update
"${APT[@]}" install -y \
  build-essential cmake ninja-build pkg-config git \
  libx11-dev libcairo2-dev libpango1.0-dev \
  libsqlite3-dev libcurl4-openssl-dev libjson-c-dev \
  bubblewrap

if [[ ! -f third_party/xlive/ui.hpp ]]; then
  git submodule update --init --recursive
fi

printf '\nSyncFlow native dependencies installed.\n'
printf 'Next: cmake --preset linux-release && cmake --build --preset linux-release\n'
