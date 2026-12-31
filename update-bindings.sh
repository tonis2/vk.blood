#!/usr/bin/env bash
set -euo pipefail

mkdir -p ./assets
curl -fsSL https://raw.githubusercontent.com/KhronosGroup/Vulkan-Docs/main/xml/vk.xml -o ./assets/vk.xml
blood run vk_gen.main -- ./assets/vk.xml "$@"
