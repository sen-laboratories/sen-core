#!/bin/sh
# SPDX-License-Identifier: MIT
# SPDX-FileCopyrightText: 2026 SEN Labs e.U.
#
# Builds and runs the tests of SEN Flow (src/flow, plain C++, no Haiku needed).
set -e
cd "$(dirname "$0")/../.."
out=${TMPDIR:-/tmp}/sen-flow-test
# (the headers of sento as <sen/...>, from the sibling repository)
headers=$(mktemp -d)
trap 'rm -rf "$headers"' EXIT
ln -s "$(cd ../sento/src/cpp/include && pwd)" "$headers/sen"
${CXX:-c++} -std=c++17 -Wall -Wextra -Isrc/flow -I"$headers" -o "$out" tests/flow/FlowSceneTest.cpp src/flow/FlowScene.cpp
"$out"
${CXX:-c++} -std=c++17 -Wall -Wextra -Isrc/flow -I"$headers" -o "$out-music" tests/flow/FlowMusicTest.cpp src/flow/FlowMusic.cpp src/flow/FlowScene.cpp
"$out-music"
${CXX:-c++} -std=c++17 -Wall -Wextra -Isrc/flow -o "$out-wave" tests/flow/FlowWaveTest.cpp src/flow/FlowWave.cpp
"$out-wave"
${CXX:-c++} -std=c++17 -Wall -Wextra -I"$headers" -o "$out-frame" tests/flow/TimeFrameTest.cpp
"$out-frame"
${CXX:-c++} -std=c++17 -Wall -Wextra -Isrc/flow -o "$out-credits" tests/flow/FlowCreditsTest.cpp src/flow/FlowCredits.cpp
"$out-credits"
