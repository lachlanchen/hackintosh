#!/bin/bash
# A userspace-only IPTS build. No Homebrew dylibs and no system changes.
set -euo pipefail
cd "$(dirname "$0")/.."
root=$PWD
work="$root/build/touch"
mkdir -p "$work"
pin() {
  local dest=$1 url=$2 tag=$3 commit=$4
  if [[ ! -d "$work/$dest/.git" ]]; then
    git clone -q --depth 1 --branch "$tag" "$url" "$work/$dest"
  fi
  test "$(git -C "$work/$dest" rev-parse "refs/tags/$tag")" = "$commit"
  test "$(git -C "$work/$dest" rev-parse HEAD)" = "$(git -C "$work/$dest" rev-parse "$commit^{commit}")"
}
pin upstream https://github.com/Xiashangning/IPTSDaemon.git v1.4 0adb19b9354539c89056b899dce2647c626630b2
pin gsl https://github.com/microsoft/GSL.git v4.0.0 1fcf53a2f64c72c76f5d84adb50d41e6c4467d23
pin spdlog https://github.com/gabime/spdlog.git v1.11.0 ad0e89cbfb4d0c1ce4d097e134eb7be67baebb36
pin inih https://github.com/benhoyt/inih.git r56 5e1d9e2625842dddb3f9c086a50f22e4f45dfc2b
out=$(mktemp -d "$work/build.XXXXXX")
for dep in upstream gsl spdlog inih; do
  mkdir "$out/$dep"
  git -C "$work/$dep" archive HEAD | tar -x -C "$out/$dep"
done
cd "$out/upstream"
/usr/bin/patch -p1 < "$root/touch/sb2-contact.patch"
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
xcrun clang -O2 -c "$out/inih/ini.c" -o "$out/ini.o"
xcrun clang++ -std=gnu++20 -O2 -I IPTSDaemon -I "$out/gsl/include" -I "$out/spdlog/include" \
  -I "$out/inih" IPTSDaemon/{config,contacts,contacts/{basic,advanced},ipts,daemon}/*.cpp \
  "$out/ini.o" -framework IOKit -framework CoreFoundation -o "$out/OrchardTouch"
/usr/bin/codesign --force -s - "$out/OrchardTouch"
/usr/bin/codesign --verify --strict "$out/OrchardTouch"
if /usr/bin/otool -L "$out/OrchardTouch" | tail -n +2 | awk '{print $1}' | grep -Ev '^(/System/Library/|/usr/lib/)'; then
  echo "Non-system runtime dependency; not installing" >&2
  exit 1
fi
printf 'Touch build: %s/OrchardTouch\n' "$out"
