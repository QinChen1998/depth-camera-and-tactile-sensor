#!/usr/bin/env bash
# Build just the temporary Benefit RGB helper. Neither the measurement
# executable nor the frozen benchmark bridge may be replaced in place.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
source_file=/mnt/e/WORK/dToF/tools/dual_snr_fps15/rv_rgb.cpp
rv=/mnt/e/WORK/RV1103-1106
tool=/opt/rv1103-sdk/arm-rockchip830-linux-uclibcgnueabihf/bin/arm-rockchip830-linux-uclibcgnueabihf
root=/mnt/f/Datasets/TMF8829_DualSNR_Split_20261214
export TMPDIR="$root/cache"
out="$root/preview/rgb15tick-live-v1"
echo "ae2311d00badba5dff535ebd9cce3d047354222f73a790a0e2410626e59ae0a1  $source_file" | sha256sum -c -
echo "62d574b5e31347a35769d6fc94d52504812f2e7bc3d75b3e6f24d136af68b619  $rv/canonical_deploy/camera.h" | sha256sum -c -
work=$(mktemp -d "$TMPDIR/benefit-rgb.XXXXXXXX")
patch --batch --fuzz=0 -o "$work/rv_rgb.cpp" "$source_file" < "$here/rgb_lease.patch"
"$tool-g++" -std=c++14 -O3 -Wall -Wextra -DTMF8829_DIAG08 -DTICK_RGB \
    -I"$rv/canonical_deploy" -I"$rv/tools/calibration" -I"$rv/extrinsic_capture_20260920/board_src" \
    "$work/rv_rgb.cpp" -o "$work/rgb" -ldl -lpthread
"$tool-strip" "$work/rgb"
if [[ -e "$out" ]]; then
    cmp "$work/rgb" "$out"
else
    cp -n "$work/rgb" "$out"
fi
sha256sum "$out"
