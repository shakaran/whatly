#!/usr/bin/env bash
# Build the unit tests instrumented for coverage, run them headless, and print a
# gcov/gcovr report (plus an HTML report). Requires gcovr (pip install gcovr)
# and xvfb.
#
#   tools/coverage.sh            # uses ./build-coverage
#   tools/coverage.sh mybuilddir
set -euo pipefail
cd "$(dirname "$0")/.."

BUILD=${1:-build-coverage}
CMAKE=$(command -v /usr/bin/cmake || command -v cmake)
GCOVR=$(command -v gcovr || echo "$HOME/.local/bin/gcovr")

"$CMAKE" -S . -B "$BUILD" -DWHATLY_TESTS=ON -DWHATLY_COVERAGE=ON -DCMAKE_BUILD_TYPE=Debug
"$CMAKE" --build "$BUILD" --target tst_logic tst_ui_assets tst_settings
find "$BUILD" -name '*.gcda' -delete 2>/dev/null || true
xvfb-run -a ctest --test-dir "$BUILD" --parallel 3 --output-on-failure

"$GCOVR" --root . --filter 'src/' --print-summary \
         --exclude 'src/monocypher/' --exclude 'src/whisper/' --exclude 'src/singleapplication/' \
         --html-details "$BUILD/coverage.html" "$BUILD"
echo
echo "HTML report: $BUILD/coverage.html"
