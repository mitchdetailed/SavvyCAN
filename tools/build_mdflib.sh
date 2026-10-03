#!/usr/bin/env bash
#
# Checks out and builds the mdflib submodule so SavvyCAN can load and save ASAM
# MDF4 (.mf4) logs. This is the Linux / macOS counterpart of build_mdflib.ps1.
#
# mdflib is built as a static library into third_party/mdflib/build/mdflib/libmdf.a,
# which is exactly where mdf4.pri looks for it. Once it is there every qmake run
# turns MDF4 support on by itself - no extra CONFIG flag needed. Re-run qmake and
# rebuild from clean after this.
#
# Needs CMake 3.15 or newer and the same C++ compiler that builds SavvyCAN (set
# CXX to pick a different one), plus the zlib and expat development files:
#   Linux:  sudo apt install zlib1g-dev libexpat1-dev   (or your distro's equivalent)
#   macOS:  both come with the macOS SDK (Xcode or the Command Line Tools)
#
# Usage: tools/build_mdflib.sh [--clean] [extra cmake configure arguments...]
#   --clean   delete the existing mdflib build directory first
#   anything else is passed straight to the cmake configure step

set -euo pipefail

clean=0
if [ "${1:-}" = "--clean" ]; then
    clean=1
    shift
fi

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
mdf_source="$repo_root/third_party/mdflib"
mdf_build="$mdf_source/build"
mdf_lib="$mdf_build/mdflib/libmdf.a"

die() { echo "ERROR: $*" >&2; exit 1; }

command -v cmake >/dev/null 2>&1 || die "cmake is not on PATH (CMake 3.15 or newer is needed)."

# an empty submodule directory is what a plain clone leaves behind
if [ ! -f "$mdf_source/CMakeLists.txt" ]; then
    echo "==> Checking out the mdflib submodule"
    git -C "$repo_root" submodule update --init third_party/mdflib \
        || die "git submodule update failed."
fi

if [ "$clean" -eq 1 ] && [ -d "$mdf_build" ]; then
    rm -rf -- "$mdf_build"
fi

os="$(uname -s)"
config_args=()

# Qt's linux-g++ kit builds with g++, so default to the same compiler. On macOS
# CMake already picks the Xcode clang that Qt's macx-clang kit uses.
if [ "$os" = "Linux" ] && [ -z "${CXX:-}" ] && command -v g++ >/dev/null 2>&1; then
    config_args+=("-DCMAKE_CXX_COMPILER=g++")
fi

# The output path mdf4.pri expects only exists with a single-config generator,
# so pick one on the first configure and refuse a multi-config one left over in
# an existing build directory.
if [ -f "$mdf_build/CMakeCache.txt" ]; then
    generator="$(sed -n 's/^CMAKE_GENERATOR:INTERNAL=//p' "$mdf_build/CMakeCache.txt")"
    case "$generator" in
        Xcode|"Ninja Multi-Config"|Visual\ Studio*)
            die "$mdf_build was configured with the multi-config generator '$generator'. Re-run with --clean." ;;
    esac
elif command -v ninja >/dev/null 2>&1; then
    config_args+=(-G Ninja)
else
    config_args+=(-G "Unix Makefiles")
fi

# Best effort: on macOS build mdflib for the same minimum macOS version as Qt, or
# the final link warns about objects built for a newer version than the app.
# Skipped when MACOSX_DEPLOYMENT_TARGET is set (CMake honours that itself) or
# the caller passed CMAKE_OSX_DEPLOYMENT_TARGET.
qt_deployment_target() {
    local qmake_bin="" probe out mkspecs
    if [ -n "${QMAKE:-}" ] && command -v "$QMAKE" >/dev/null 2>&1; then
        qmake_bin="$QMAKE"
    elif [ -n "${QT_ROOT_DIR:-}" ] && [ -x "$QT_ROOT_DIR/bin/qmake" ]; then
        qmake_bin="$QT_ROOT_DIR/bin/qmake"
    elif command -v qmake >/dev/null 2>&1; then
        qmake_bin="qmake"
    elif command -v qmake6 >/dev/null 2>&1; then
        qmake_bin="qmake6"
    else
        return 0
    fi

    # ask qmake itself, so whichever file Qt keeps the value in does not matter
    probe="$(mktemp -d "${TMPDIR:-/tmp}/mdflib-qtprobe.XXXXXX")" || return 0
    printf '%s\n' 'message(SAVVYCAN_QT_DEPLOYMENT_TARGET=$$QMAKE_MACOSX_DEPLOYMENT_TARGET)' > "$probe/probe.pro"
    out="$(cd "$probe" && "$qmake_bin" probe.pro 2>&1)" || true
    rm -rf -- "$probe"
    out="$(printf '%s\n' "$out" | sed -n 's/.*SAVVYCAN_QT_DEPLOYMENT_TARGET=\([0-9][0-9.]*\).*/\1/p' | sed -n 1p)"

    # fall back to reading Qt's mkspecs directly
    if [ -z "$out" ]; then
        mkspecs="$("$qmake_bin" -query QT_HOST_DATA 2>/dev/null || true)/mkspecs"
        if [ -d "$mkspecs" ]; then
            out="$(cat "$mkspecs/qdevice.pri" "$mkspecs/qconfig.pri" "$mkspecs/common/macx.conf" 2>/dev/null \
                   | sed -n 's/^[[:space:]]*QMAKE_MACOSX_DEPLOYMENT_TARGET[[:space:]]*=[[:space:]]*\([0-9][0-9.]*\).*/\1/p' \
                   | sed -n 1p)" || true
        fi
    fi
    printf '%s' "$out"
}

if [ "$os" = "Darwin" ] && [ -z "${MACOSX_DEPLOYMENT_TARGET:-}" ] \
   && [[ " ${*:-} " != *"CMAKE_OSX_DEPLOYMENT_TARGET"* ]]; then
    target="$(qt_deployment_target)" || target=""
    if [ -n "$target" ]; then
        echo "==> Using Qt's macOS deployment target $target"
        config_args+=("-DCMAKE_OSX_DEPLOYMENT_TARGET=$target")
    else
        echo "    note: could not work out Qt's macOS deployment target, using CMake's default"
    fi
fi

# mdflib's CMake scripts ask for static zlib and expat, which recent CMake honours by looking for .a
# files only. The macOS SDK has them as .tbd stubs and plenty of Linux distributions only ship the
# shared libraries, so point CMake straight at them unless the caller already did. libmdf.a only
# needs their headers, SavvyCAN itself links -lz -lexpat.
if [[ " ${*:-} " != *"ZLIB_LIBRARY"* && " ${*:-} " != *"EXPAT_LIBRARY"* ]]; then
    zlib_inc=""; zlib_lib=""; expat_inc=""; expat_lib=""
    if [ "$os" = "Darwin" ] && command -v xcrun >/dev/null 2>&1; then
        sdk="$(xcrun --show-sdk-path 2>/dev/null || true)"
        if [ -n "$sdk" ] && [ -f "$sdk/usr/lib/libz.tbd" ] && [ -f "$sdk/usr/lib/libexpat.tbd" ]; then
            zlib_inc="$sdk/usr/include"; zlib_lib="$sdk/usr/lib/libz.tbd"
            expat_inc="$sdk/usr/include"; expat_lib="$sdk/usr/lib/libexpat.tbd"
        fi
    elif [ "$os" = "Linux" ] && command -v pkg-config >/dev/null 2>&1; then
        zdir="$(pkg-config --variable=libdir zlib 2>/dev/null || true)"
        edir="$(pkg-config --variable=libdir expat 2>/dev/null || true)"
        if [ -n "$zdir" ] && [ -n "$edir" ] && [ -f "$zdir/libz.so" ] && [ -f "$edir/libexpat.so" ] \
           && { [ ! -f "$zdir/libz.a" ] || [ ! -f "$edir/libexpat.a" ]; }; then
            zlib_inc="$(pkg-config --variable=includedir zlib 2>/dev/null || echo /usr/include)"; zlib_lib="$zdir/libz.so"
            expat_inc="$(pkg-config --variable=includedir expat 2>/dev/null || echo /usr/include)"; expat_lib="$edir/libexpat.so"
        fi
    fi
    if [ -n "$zlib_lib" ]; then
        echo "==> Using zlib $zlib_lib and expat $expat_lib"
        config_args+=("-DZLIB_INCLUDE_DIR=$zlib_inc" "-DZLIB_LIBRARY=$zlib_lib"
                      "-DEXPAT_INCLUDE_DIR=$expat_inc" "-DEXPAT_LIBRARY=$expat_lib")
    fi
fi

if [ -n "${CMAKE_BUILD_PARALLEL_LEVEL:-}" ]; then
    jobs="$CMAKE_BUILD_PARALLEL_LEVEL"
elif [ "$os" = "Darwin" ]; then
    jobs="$(sysctl -n hw.ncpu 2>/dev/null || echo 2)"
else
    jobs="$(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)"
fi

echo "==> Configuring mdflib"
cmake -S "$mdf_source" -B "$mdf_build" \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_SHARED_LIBS=OFF -DMDF_BUILD_SHARED_LIB=OFF \
    -DMDF_BUILD_TOOL=OFF -DMDF_BUILD_TEST=OFF -DMDF_BUILD_DOC=OFF -DMDF_BUILD_PYTHON=OFF \
    ${config_args[@]+"${config_args[@]}"} ${1+"$@"} \
    || die "cmake configure failed. Are the zlib and expat development files installed?"

echo "==> Building mdflib"
cmake --build "$mdf_build" --target mdf --parallel "$jobs" || die "mdflib build failed."

[ -f "$mdf_lib" ] || die "Build finished but $mdf_lib is missing."
echo "==> Done: $mdf_lib"
echo "    Now re-run qmake (it should print \"ASAM MDF4 (.mf4) support: ON\") and rebuild"
echo "    from clean (make clean && make) so framefileio.cpp is recompiled with MDF4 support."
