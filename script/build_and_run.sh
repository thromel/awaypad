#!/bin/bash
# Reproduce the local Apple Silicon build. Never replace an installed app.
set -euo pipefail
cd "$(dirname "$0")/.."
# Keep the previous cross-platform package available for comparison.
if [[ "${1:-}" != "--classic" ]]; then
    exec ./script/build_native.sh "$@"
fi
shift
case "${1:-}" in
    --build-only|--verify|"") ;;
    *) echo "Usage: $0 [--build-only | --verify]" >&2; exit 2 ;;
esac
if [[ "${1:-}" != "--build-only" ]] && pgrep -x chiaki >/dev/null; then
    echo "An AwayPad or Chiaki session is running. Close it or use --build-only." >&2
    exit 1
fi
if [[ "$(uname -s)" != Darwin || "$(uname -m)" != arm64 ]]; then
    echo "Use a native Apple Silicon macOS shell." >&2
    exit 1
fi
for tool in brew cmake ninja pkg-config python3; do
    command -v "$tool" >/dev/null || { echo "Missing $tool. See docs/macos-packaging.md." >&2; exit 1; }
done
for source in test/munit/munit.c third-party/{nanopb/pb.h,gf-complete/src/gf.c,jerasure/src/jerasure.c,curl/CMakeLists.txt,cpp-steam-tools/CMakeLists.txt}; do
    if [[ ! -f "$source" ]]; then
        echo "Missing $source. Run git submodule update --init --recursive." >&2
        exit 1
    fi
done
prefix="$(brew --prefix)"
for tool in qt@6/bin/macdeployqt qt@6/bin/qtpaths protobuf@29/bin/protoc; do
    [[ -x "$prefix/opt/$tool" ]] || { echo "Missing $tool. See docs/macos-packaging.md." >&2; exit 1; }
done
W="$PWD/build/local"
mkdir -p "$W"
if [[ ! -x "$W/py/bin/python" ]]; then
    python3 -m venv "$W/py"
fi
if ! "$W/py/bin/python" -c 'from importlib.metadata import version; assert version("protobuf") == "5.29.6" and version("setuptools") == "84.2.1"' 2>/dev/null; then
    "$W/py/bin/python" -m pip install 'protobuf==5.29.6' 'setuptools==84.2.1'
fi
ssl="$prefix/opt/openssl@3"
export PATH="$W/py/bin:$prefix/opt/protobuf@29/bin:$prefix/opt/qt@6/bin:$PATH"
export PKG_CONFIG_PATH="$ssl/lib/pkgconfig:$prefix/opt/protobuf@29/lib/pkgconfig"
export CPATH="$ssl/include:$prefix/opt/ffmpeg/include"
cmake -S . -B build -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES=arm64 \
    -DCHIAKI_ENABLE_CLI=OFF \
    -DCHIAKI_ENABLE_STEAMDECK_NATIVE=OFF \
    -DCHIAKI_ENABLE_TESTS=ON \
    -DCHIAKI_ENABLE_RUDP=ON \
    -DOPENSSL_ROOT_DIR="$ssl" \
    -DOPENSSL_INCLUDE_DIR="$ssl/include" \
    -DOPENSSL_CRYPTO_LIBRARY="$ssl/lib/libcrypto.dylib" \
    -DOPENSSL_SSL_LIBRARY="$ssl/lib/libssl.dylib" \
    -DCMAKE_PREFIX_PATH="$ssl;$prefix/opt/qt@6;$prefix/opt/protobuf@29" \
    -DCMAKE_C_FLAGS="-I$ssl/include -DCHIAKI_DISABLE_UPNP" \
    -DCMAKE_CXX_FLAGS="-I$ssl/include" \
    -DCURL_CA_BUNDLE=/etc/ssl/cert.pem \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DPython3_EXECUTABLE="$W/py/bin/python" \
    -DPYTHON_EXECUTABLE="$W/py/bin/python" >"$W/configure.log" 2>&1 || { tail -50 "$W/configure.log"; exit 1; }
tail -12 "$W/configure.log"
cmake --build build --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-10}" --config Release >"$W/build.log" 2>&1 || { grep -E 'error:|FAILED:|Undefined symbols|CMake Error|fatal:|Error:' "$W/build.log" | head -35; tail -10 "$W/build.log"; exit 1; }
tail -5 "$W/build.log"
ctest --test-dir build --output-on-failure
./script/package_macos.sh
[[ "${1:-}" != "--build-only" ]] || exit 0
app="$(cat build/packaged-path)"
/usr/bin/open -n --env CHIAKI_NO_FILE_LOG=1 "$app"
if [[ "${1:-}" == "--verify" ]]; then
    for _ in {1..25}; do
        for pid in $(pgrep -x chiaki || true); do
            if [[ "$(ps -p "$pid" -o comm=)" == "$app/Contents/MacOS/chiaki" ]]; then
                echo "Development build is running."
                exit 0
            fi
        done
        sleep 0.2
    done
    exit 1
fi
