#!/bin/sh
set -eu
export DEBIAN_FRONTEND=noninteractive
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
  build-essential cmake pkg-config git \
  libsdl2-dev libgl1-mesa-dev libjson-c-dev clangd \
  libfontconfig1-dev libfreetype6-dev libsqlite3-dev \
  libarchive-dev libvterm-dev libcurl4-openssl-dev libsecret-1-dev libwebsockets-dev libsodium-dev
