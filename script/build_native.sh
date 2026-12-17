#!/bin/bash
# Reproduce the local Apple Silicon build. Never replace an installed app.
set -euo pipefail
cd "$(dirname "$0")/.."
case "${1:-}" in
    --build-only|--verify|"") ;;
    *) echo "Usage: $0 [--build-only | --verify]" >&2; exit 2 ;;
esac
if [[ "${1:-}" != "--build-only" ]] && pgrep -x 'AwayPad|chiaki' >/dev/null; then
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
prefix="$(brew --prefix)"
for tool in protobuf@29/bin/protoc; do
    [[ -x "$prefix/opt/$tool" ]] || { echo "Missing $tool. See docs/macos-packaging.md." >&2; exit 1; }
done
out="$PWD/build/standalone"
W="$out/local"
mkdir -p "$W"
if [[ ! -x "$W/py/bin/python" ]]; then
    python3 -m venv "$W/py"
fi
if ! "$W/py/bin/python" -c 'from importlib.metadata import version; assert version("protobuf") == "5.29.6" and version("setuptools") == "84.2.1"' 2>/dev/null; then
    "$W/py/bin/python" -m pip install 'protobuf==5.29.6' 'setuptools==84.2.1'
fi
ssl="$prefix/opt/openssl@3"
export PATH="$W/py/bin:$prefix/opt/protobuf@29/bin:$PATH"
export PKG_CONFIG_PATH="$ssl/lib/pkgconfig:$prefix/opt/protobuf@29/lib/pkgconfig"
export CPATH="$ssl/include"
# Bundled curl rewrites .3 anywhere in man-page paths, including the
# preview.3 archive directory. The app does not ship curl man pages.
cmake -S . -B "$out" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES=arm64 \
    -DCHIAKI_ENABLE_GUI=OFF -DAWAYPAD_MAC=ON -DCHIAKI_ENABLE_FFMPEG_DECODER=OFF \
    -DCHIAKI_ENABLE_SPEEX=OFF -DCHIAKI_ENABLE_STEAM_SHORTCUT=OFF \
    -DCHIAKI_ENABLE_CLI=OFF \
    -DCHIAKI_ENABLE_STEAMDECK_NATIVE=OFF \
    -DCHIAKI_ENABLE_TESTS=ON \
    -DCHIAKI_ENABLE_RUDP=ON \
    -DOPENSSL_ROOT_DIR="$ssl" \
    -DOPENSSL_INCLUDE_DIR="$ssl/include" \
    -DOPENSSL_CRYPTO_LIBRARY="$ssl/lib/libcrypto.dylib" \
    -DOPENSSL_SSL_LIBRARY="$ssl/lib/libssl.dylib" \
    -DCMAKE_PREFIX_PATH="$ssl;$prefix/opt/protobuf@29" \
    -DCMAKE_C_FLAGS="-I$ssl/include -DCHIAKI_DISABLE_UPNP \"-ffile-prefix-map=$PWD=.\"" \
    -DCMAKE_CXX_FLAGS="-I$ssl/include" \
    -DBUILD_LIBCURL_DOCS=OFF -DBUILD_MISC_DOCS=OFF \
    -DCURL_CA_BUNDLE=/etc/ssl/cert.pem \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DPython3_EXECUTABLE="$W/py/bin/python" \
    -DPYTHON_EXECUTABLE="$W/py/bin/python" >"$W/configure.log" 2>&1 || { tail -50 "$W/configure.log"; exit 1; }
tail -12 "$W/configure.log"
cmake --build "$out" --parallel 10
ctest --test-dir "$out" --output-on-failure
python3 script/bundle_native.py
app="$out/AwayPad Native.app"
case "${1:-}" in
    --build-only) ;;
    --verify)
        open -n "$app" --args --native-preview
        for _ in {1..25}; do
            if pgrep -x AwayPad >/dev/null; then exit 0; fi
            sleep 0.2
        done
        exit 1 ;;

    *) open -n "$app" ;;
esac
