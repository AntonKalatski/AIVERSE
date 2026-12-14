set -e
c++ -std=c++20 -Wall -Wextra -Werror -I. tests/build/build-size/settings.cpp engine/data/Json.cpp engine/core/Fixed.cpp -o "${TMPDIR:-/tmp}/bs_settings"
"${TMPDIR:-/tmp}/bs_settings"
for defs in "" "-DAIVERSE_STRIP_FOREIGN_SHADERS=1"; do
  c++ -std=c++20 -Wall -Wextra -Werror -I. $defs tests/build/build-size/msl_gate.cpp -o "${TMPDIR:-/tmp}/bs_msl_gate"
  "${TMPDIR:-/tmp}/bs_msl_gate"
done
python3 tests/build/build-size/msl_skipped_directives.py
