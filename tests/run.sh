#!/bin/sh
# Builds and runs the host checks with the host compiler. Run from anywhere.
set -e
here=$(dirname "$0")
src="$here/../backend/source"
out=${TMPDIR:-/tmp}/dockperf-host-test
cc -std=gnu11 -Wall -Wextra -Wformat=2 -Werror -fsanitize=address,undefined -g \
  -I"$here/../common" "$here/test.c" "$src/config.c" "$src/hold.c" "$src/apm_boost.c" "$src/policy.c" \
  "$src/logsink.c" "$src/seen.c" -o "$out"
"$out"
ui="$here/../ui/source"
cc -std=gnu11 -Wall -Wextra -Wformat=2 -Werror -fsanitize=address,undefined -g \
  -I"$here/../common" "$here/ui_test.c" "$ui/kaihen_ini.c" "$ui/module.c" "$ui/games.c" "$ui/rates.c" "$ui/ui_strings.c" "$ui/ui_bars.c" \
  "$src/seen.c" -o "$out-ui"
"$out-ui"

# An unsafe version must be rejected before the release script removes any build output.
release_tmp=$(mktemp -d "${TMPDIR:-/tmp}/dockperf-release-test-XXXXXX")
trap 'rm -rf "$release_tmp"' EXIT HUP INT TERM
mkdir -p "$release_tmp/tools" "$release_tmp/bin"
cp "$here/../tools/release.sh" "$release_tmp/tools/release.sh"
for d in backend hook ui; do
  mkdir -p "$release_tmp/$d/build"
  : > "$release_tmp/$d/build/keep"
done
printf '#!/bin/sh\nexit 1\n' > "$release_tmp/bin/docker"
chmod +x "$release_tmp/bin/docker"
if PATH="$release_tmp/bin:$PATH" sh "$release_tmp/tools/release.sh" '../..' >/dev/null 2>&1; then
  echo "release script accepted an unsafe version" >&2
  exit 1
fi
for d in backend hook ui; do
  test -f "$release_tmp/$d/build/keep" || {
    echo "release script removed build output before rejecting the version" >&2
    exit 1
  }
done
echo "release version safety check passed."
