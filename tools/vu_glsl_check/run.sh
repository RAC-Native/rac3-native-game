#!/bin/bash
# run.sh [output dir]: needs glslc, g++ and the Vulkan loader; VK_DRIVER_FILES picks the device
set -e
here=$(cd "$(dirname "$0")" && pwd); d=${1:-$(mktemp -d)}; mkdir -p "$d"
python3 "$here/gen.py" "$d/t.comp"
glslc --target-env=vulkan1.3 "$d/t.comp" -o "$d/t.spv"
g++ -O1 -frounding-math "$here/check.cpp" -o "$d/check" -lvulkan
"$d/check" "$d/t.spv"
