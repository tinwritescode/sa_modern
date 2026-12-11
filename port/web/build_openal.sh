#!/usr/bin/env bash
# Reproducible Emscripten (wasm32, single-threaded, SDL2 WebAudio backend) build of openal-soft 1.24.3.
# Usage: ./port/web/build_openal.sh [build-deps-dir]
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
DEPS_DIR="${1:-$ROOT/build/web-deps}"
SRC_DIR="$DEPS_DIR/openal-soft"
BUILD_DIR="$DEPS_DIR/openal-build"
INSTALL_DIR="$DEPS_DIR/openal-install"

mkdir -p "$DEPS_DIR"
if [ ! -d "$SRC_DIR" ]; then
  git clone --depth 1 --branch 1.24.3 https://github.com/kcat/openal-soft.git "$SRC_DIR"
fi

# Patch openal-soft for single-threaded Emscripten (no pthreads / SharedArrayBuffer):
# 1. Skip spawning the async event std::thread in al/event.cpp.
# 2. Replace POSIX sem_init (ENOSYS without pthreads) with a counter in common/alsem.cpp.
python3 - "$SRC_DIR" <<'PY'
import pathlib, sys

src = pathlib.Path(sys.argv[1])

event_cpp = src / "al/event.cpp"
text = event_cpp.read_text()
if "#if defined(__EMSCRIPTEN__)" not in text:
    text = text.replace(
        "void StartEventThrd(ALCcontext *ctx)\n{\n",
        "void StartEventThrd(ALCcontext *ctx)\n{\n#if defined(__EMSCRIPTEN__)\n    (void)ctx;\n    return;\n#endif\n",
        1,
    )
    text = text.replace(
        "void StopEventThrd(ALCcontext *ctx)\n{\n",
        "void StopEventThrd(ALCcontext *ctx)\n{\n#if defined(__EMSCRIPTEN__)\n    (void)ctx;\n    return;\n#endif\n",
        1,
    )
    event_cpp.write_text(text)

alsem_cpp = src / "common/alsem.cpp"
text = alsem_cpp.read_text()
if "#elif defined(__EMSCRIPTEN__)" not in text:
    patch = """#elif defined(__EMSCRIPTEN__)

namespace al {

semaphore::semaphore(unsigned int initial) { *reinterpret_cast<unsigned int*>(&mSem) = initial; }
semaphore::~semaphore() = default;
void semaphore::post() { ++(*reinterpret_cast<unsigned int*>(&mSem)); }
void semaphore::wait() noexcept
{
    auto &c = *reinterpret_cast<unsigned int*>(&mSem);
    if(c > 0) --c;
}
bool semaphore::try_wait() noexcept
{
    auto &c = *reinterpret_cast<unsigned int*>(&mSem);
    if(c == 0) return false;
    --c;
    return true;
}

} // namespace al

#else /* !__APPLE__ */"""
    text = text.replace("#else /* !__APPLE__ */", patch, 1)
    alsem_cpp.write_text(text)
PY

emcmake cmake -S "$SRC_DIR" -B "$BUILD_DIR" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$INSTALL_DIR" \
  -DCMAKE_C_FLAGS="-sUSE_SDL=2 -O2" \
  -DCMAKE_CXX_FLAGS="-sUSE_SDL=2 -O2 -include stdlib.h" \
  -DLIBTYPE=STATIC \
  -DHAVE_PTHREAD=0 \
  -DALSOFT_UTILS=OFF \
  -DALSOFT_EXAMPLES=OFF \
  -DALSOFT_INSTALL_EXAMPLES=OFF \
  -DALSOFT_BACKEND_SDL2=ON \
  -DALSOFT_REQUIRE_SDL2=ON \
  -DALSOFT_BACKEND_WAVE=OFF \
  -DALSOFT_BACKEND_NULL=OFF

ninja -C "$BUILD_DIR" install
echo "Installed OpenAL Soft static wasm32 library to $INSTALL_DIR"
