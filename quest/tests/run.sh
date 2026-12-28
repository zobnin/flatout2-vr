#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
flags=(-std=c++17 -Wall -Wextra -Iquest/native -Iwork/openxr/prefab/modules/headers/include)
c++ "${flags[@]}" quest/tests/online.cpp -o work/test-online
work/test-online
c++ "${flags[@]}" quest/tests/touch.cpp -o work/test-touch
work/test-touch
c++ "${flags[@]}" quest/tests/haptics.cpp -o work/test-haptics
work/test-haptics
c++ "${flags[@]}" quest/tests/stereo.cpp -o work/test-stereo
work/test-stereo
c++ "${flags[@]}" quest/tests/display.cpp -o work/test-display
work/test-display
c++ "${flags[@]}" quest/tests/scene_swapchains.cpp -o work/test-scene-swapchains
work/test-scene-swapchains
c++ "${flags[@]}" quest/tests/visibility.cpp -o work/test-visibility
work/test-visibility
c++ "${flags[@]}" quest/tests/stadium.cpp -o work/test-stadium
work/test-stadium
c++ "${flags[@]}" quest/tests/motion.cpp -o work/test-motion
work/test-motion
c++ "${flags[@]}" quest/tests/cockpit.cpp -o work/test-cockpit
work/test-cockpit
c++ "${flags[@]}" -Iruntime/guest -DFO2_RACE_TEST quest/tests/race.cpp -o work/test-race
work/test-race
python3 -B quest/tests/test_race.py
c++ "${flags[@]}" quest/tests/render.cpp -pthread -lEGL -lGLESv2 -o work/test-render
EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 work/test-render
