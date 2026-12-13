#!/usr/bin/env bash
# Package a Release build made with FAST_LD_STATIC_RUNTIME=ON and -march=x86-64[-v3].
set -euo pipefail
if [[ $# != 2 ]]; then
    echo "Usage: $0 BUILD_DIRECTORY OUTPUT_DIRECTORY" >&2
    exit 2
fi

source_dir=$(realpath "$(dirname "$0")/..")
build=$(realpath "$1")
mkdir -p "$2"
out=$(realpath "$2")
cache="$build/CMakeCache.txt"
grep -qx 'CMAKE_BUILD_TYPE:STRING=Release' "$cache"
grep -qx 'FAST_LD_NATIVE_ARCH:BOOL=OFF' "$cache"
grep -qx 'FAST_LD_STATIC_RUNTIME:BOOL=ON' "$cache"
flags=$(sed -n 's/^CMAKE_CXX_FLAGS_RELEASE:STRING=//p' "$cache")
case " $flags " in
    *" -march=x86-64 "*) arch=x86_64 ;;
    *" -march=x86-64-v3 "*) arch=x86_64-v3 ;;
    *) echo "Missing x86-64 or x86-64-v3 release target" >&2; exit 1 ;;
esac
version=$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=//p' "$cache")
[[ -n "$version" && $("$build/fld" --version) == "fld $version "* ]]
name="fast_ld-$version-$arch-linux-gnu"
stage=$(mktemp -d "$out/.stage.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT
root="$stage/$name"
mkdir -p "$root"/{bin,lib/fld,libexec/fld,replace_fld/bin,replace_lld/bin}
cp -a --reflink=auto "$source_dir"/{include,LICENSE,readme.md} "$root/"
cp -a --reflink=auto "$build/fld" "$root/bin/"
cp -a --reflink=auto "$build/fld-wrapper.so" "$root/lib/fld/"
cp -a --reflink=auto "$build/libfast_ld_lib.a" "$root/lib/"

# Keep the three entry point trees relocatable and share one binary.
for alias in fast_ld ld ld.fld ld64.fld fld-link lld ld.lld ld64.lld lld-link wasm-ld ld.aout; do
    ln -s fld "$root/bin/$alias"
done
ln -s ../../bin/fld "$root/libexec/fld/ld"
ln -s ../lib "$root/replace_fld/lib"
ln -s ../libexec "$root/replace_fld/libexec"
for alias in fld fast_ld ld ld.fld ld64.fld fld-link wasm-ld ld.aout; do
    ln -s ../../bin/fld "$root/replace_fld/bin/$alias"
done
for alias in lld ld.lld ld64.lld lld-link wasm-ld ld.aout; do
    ln -s ../../bin/fld "$root/replace_lld/bin/$alias"
done
ln -s lld "$root/replace_lld/bin/ld"
epoch=${SOURCE_DATE_EPOCH:-$(git -C "$source_dir" log -1 --format=%ct)}
tar --sort=name --mtime="@$epoch" --owner=0 --group=0 --numeric-owner \
    --mode='u+rwX,go+rX,go-w' -C "$stage" -cJf "$stage/$name.tar.xz" "$name"
mv "$stage/$name.tar.xz" "$out/"
(cd "$out" && sha256sum "$name.tar.xz")
