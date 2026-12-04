#!/bin/sh
set -eu
export DEBIAN_FRONTEND=noninteractive
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
  build-essential cmake pkg-config git python3 \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev \
  libxfixes-dev libxss-dev libfontconfig1-dev libfreetype6-dev \
  libjson-c-dev libsqlite3-dev libarchive-dev libvterm-dev clangd \
  libcurl4-openssl-dev libsecret-1-dev libwebsockets-dev libsodium-dev
