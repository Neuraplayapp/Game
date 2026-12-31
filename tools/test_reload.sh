#!/usr/bin/env bash
set -e
cat > build/reload_test.cfg <<'EOF'
pomEnabled = true
pomDeriveHeightFallback = true
pomScale = 0.035
rainOcclusionSoftness = 2.0
rainNearFade = 2.5
lensDropsEnabled = true
lensDropsStrength = 0.75
lensDropsScale = 1.0
lensDropsRefraction = 0.035
lensDropsBlurStrength = 0.25
lensDropsShakeLean = 0.015
lensDropsShakeStretch = 0.35
lensDropsMaxLeanCol = 0.12
lensDropsMicroSlide = 1.0
lensDropsDrainSpeed = 0.45
lensDropsShakeStiffness = 18.0
lensDropsShakeDamping = 6.5
lensDropsShakeGain = 1.0
lensDropsShakeMouseGain = 1.0
lensDropsShakeMaxOffset = 0.12
lensDropsShakeMaxVel = 1.5
lensDropsBeadSupply = 1.0
lensDropsDrainMax = 1.6
EOF
rm -f run_reload.log
./build/windows-x64-debug/vk_triangle.exe --frames 420 --reload-at 160 --width 1920 --height 1080 --weather rain --rain 0.8 --wetness 1.0 --puddle-amount 0.65 --pom on --pom-derive-height on --lens-drops on --eye 3.0,1.65,0 --look -8.5,1.65,0 --render-config build/reload_test.cfg > run_reload.log 2>&1 &
pid=$!
for i in $(seq 1 500); do
    if grep -q "parallax\] loaded" run_reload.log 2>/dev/null; then break; fi
    sleep 0.005
done
cat > build/reload_test.cfg <<'EOF'
pomEnabled = true
pomDeriveHeightFallback = true
pomScale = 0.12
rainOcclusionSoftness = 0.25
rainNearFade = 0.8
lensDropsEnabled = true
lensDropsStrength = 0.95
lensDropsScale = 1.8
lensDropsRefraction = 0.07
lensDropsBlurStrength = 0.85
lensDropsShakeLean = 0.03
lensDropsShakeStretch = 0.60
lensDropsMaxLeanCol = 0.20
lensDropsMicroSlide = 1.25
lensDropsDrainSpeed = 0.80
lensDropsShakeStiffness = 24.0
lensDropsShakeDamping = 8.0
lensDropsShakeGain = 1.25
lensDropsShakeMouseGain = 1.5
lensDropsShakeMaxOffset = 0.16
lensDropsShakeMaxVel = 2.0
lensDropsBeadSupply = 1.15
lensDropsDrainMax = 1.9
EOF
wait $pid
grep -E "\[parallax\] (loaded|reloaded)|GPU profile|lens\] frame" run_reload.log | tail -n 8
