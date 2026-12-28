#!/bin/sh
# Build one of Mesa's Vulkan drivers as an Android driver.
#   tools/radv-android/build.sh [OUT_FOLDER]                     RADV, for AMD:   build/radv/vulkan.radv.so
#   VK=intel_hasvk tools/radv-android/build.sh [OUT_FOLDER]      hasvk, for Intel of the 4th and 5th generation (Haswell, Broadwell), which
#                                                                Google's own driver does not know:  build/hasvk/vulkan.hasvk.so
#   VK=amd_video tools/radv-android/build.sh [OUT_FOLDER]        not Vulkan: video decoding on AMD (radeonsi, VA-API), for Google's video
#                                                                service:  build/amdvideo/radeonsi_drv_video.so
#
# hook.sh puts it in the place of Google's vulkan.intel.so. patch_mesa*.py change Mesa for Android 17. Nothing from
# Google's image is needed: Mesa brings stand-ins for Android's libraries to link against. KEEP_BUILD=1 goes on with the last build.
# Sources (Mesa 400 MB) and the NDK (740 MB) stay in the docker volume dessert-swsr. Test: tools/vulkan-test/run.py --load-only.
set -eu
TOOLS=$(cd "$(dirname "$0")/.." && pwd)
case ${VK:=amd} in
  amd) NAME=radv LIBRARY=libvulkan_radeon.so;;
  intel_hasvk) NAME=hasvk LIBRARY=libvulkan_intel_hasvk.so;;
  amd_video) NAME=amdvideo LIBRARY=libgallium_drv_video.so;;
  *) echo "VK is amd, intel_hasvk or amd_video" >&2; exit 2;;
esac
OUT=${1:-$TOOLS/../build/$NAME}
mkdir -p "$OUT"
# LLVM and what follows is for hasvk: a part of Intel's drivers is written in OpenCL and compiled while Mesa is built
docker build -q --platform linux/amd64 -t dessert-radvbuild - > /dev/null <<'IMAGE'
FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends binutils bison build-essential ca-certificates cmake curl flex git glslang-tools \
      meson ninja-build pkgconf python3 python3-mako python3-packaging python3-ply python3-yaml unzip \
      libclang-19-dev libclang-cpp19-dev libclc-19-dev libdrm-dev libexpat1-dev libllvmspirvlib-19-dev libzstd-dev llvm-19-dev spirv-tools zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*
IMAGE
docker run --rm -i --platform linux/amd64 -e KEEP_BUILD="${KEEP_BUILD:-0}" -e VK="$VK" -e NAME=$NAME -e LIBRARY=$LIBRARY -v dessert-swsr:/w \
  -v "$TOOLS:/tools:ro" -v "$(cd "$OUT" && pwd):/out" dessert-radvbuild bash -eu <<'IN_CONTAINER'
. /tools/android_sources.sh
# hasvk stays where it was tested. RADV: 26.3.3, for fixed random GPU hangs and memory errors on Android; 26.2.5 crashes in radv_BindImageMemory2
case $VK in
  amd|amd_video) MESA=fdf425f62482414d8de33b623f2519819b5cb6a0;;
  *) MESA=b888682cba909c477f405e377cee881ca68e289d;;
esac
NDK=/w/android-ndk-r30 SDK=34 DRM=/w/drm-android
get_ndk r30
get_git /w/mesa https://gitlab.freedesktop.org/mesa/mesa.git $MESA
get_git /w/drm https://gitlab.freedesktop.org/mesa/drm.git refs/tags/libdrm-2.4.133
cd /w/mesa

# off SWITCH...: -D options that turn something off
off() { for switch; do printf -- '-D%s=disabled ' "$switch"; done; }
no() { for switch; do printf -- '-D%s=false ' "$switch"; done; }
none() { for switch; do printf -- '-D%s= ' "$switch"; done; }
DRIVERS="-Dvulkan-drivers=$VK $(off gallium-va) $(none gallium-drivers video-codecs)"
# only decoding: what is encoded here nobody could check
[ "$VK" != amd_video ] || DRIVERS="-Dvulkan-drivers= -Dgallium-drivers=radeonsi -Dgallium-va=enabled -Dvideo-codecs=h264dec,h265dec,vp9dec,av1dec"
COMMON="--buildtype=release $DRIVERS $(off egl gbm gles1 gles2 glx intel-rt libunwind lmsensors valgrind zstd)
  $(no build-tests gallium-rusticl opengl perfetto teflon) $(none tools vulkan-layers)"

CLC=
if [ "$VK" = intel_hasvk ]; then
  # the OpenCL compilers, for this computer; the patches do not matter for them
  if [ "$(cat /w/mesa-host/version 2> /dev/null)" != $MESA ]; then
    rm -rf /w/mesa-host /w/mesa-host-build
    quietly mesa-host-setup meson setup /w/mesa-host-build . --prefix=/w/mesa-host $COMMON -Dplatforms= -Dllvm=enabled -Dshared-llvm=enabled \
      -Dmesa-clc=enabled -Dinstall-mesa-clc=true -Dprecomp-compiler=enabled -Dinstall-precomp-compiler=true
    quietly mesa-host-build ninja -C /w/mesa-host-build install
    echo $MESA > /w/mesa-host/version
  fi
  export PATH=/w/mesa-host/bin:$PATH
  CLC="-Dmesa-clc=system -Dprecomp-compiler=system"
  python3 /tools/radv-android/patch_mesa_hasvk.py
elif [ "$VK" = amd ]; then
  python3 /tools/radv-android/patch_mesa.py
else
  python3 /tools/radv-android/patch_mesa_video.py
fi

get_android_headers
BIN=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
cat > /w/android.ini <<INI
[constants]
bin = '$BIN/'
flags = ['-fno-exceptions', '-fno-unwind-tables', '-fno-asynchronous-unwind-tables']
[binaries]
c = [bin + 'x86_64-linux-android$SDK-clang'] + flags
cpp = [bin + 'x86_64-linux-android$SDK-clang++'] + flags + ['-static-libstdc++']
ar = bin + 'llvm-ar'
strip = bin + 'llvm-strip'
c_ld = 'lld'
cpp_ld = 'lld'
pkg-config = 'pkgconf'
[host_machine]
system = 'android'
cpu_family = 'x86_64'
cpu = 'x86_64'
endian = 'little'
[properties]
needs_exe_wrapper = true
INI

# libdrm inside of the driver, so there is only one file to ship
rm -rf $DRM $DRM-build
quietly drm-setup meson setup $DRM-build /w/drm --cross-file /w/android.ini --prefix=$DRM --libdir=lib --default-library=static -Damdgpu=enabled \
  $(off cairo-tests etnaviv exynos freedreno intel man-pages nouveau omap radeon tegra valgrind vc4 vmwgfx) $(no install-test-programs tests udev)
quietly drm-build ninja -C $DRM-build install
export PKG_CONFIG_LIBDIR=$DRM/lib/pkgconfig PKG_CONFIG_PATH=$DRM/lib/pkgconfig
if [ "$VK" = amd_video ]; then
  # libdrm and Mesa both have functions of this name, and here both end up in one file
  "$BIN/llvm-objcopy" $(for f in init fini insert remove lookup; do echo "--redefine-sym handle_table_$f=drm_handle_table_$f"; done) $DRM/lib/libdrm_amdgpu.a
  # the headers of the version Google's libva.so has (1.22); the driver is opened by it and does not link against it
  get_git /w/libva https://github.com/intel/libva.git refs/tags/2.22.0
  sed 's/@VA_API_MAJOR_VERSION@/1/; s/@VA_API_MINOR_VERSION@/22/; s/@VA_API_MICRO_VERSION@/0/; s/@VA_API_VERSION@/1.22.0/' /w/libva/va/va_version.h.in > /w/libva/va/va_version.h
  printf 'Name: libva\nDescription: headers\nVersion: 1.22.0\nCflags: -I/w/libva\ndriverdir=/vendor/lib64\n' > $DRM/lib/pkgconfig/libva.pc
fi

BUILD=/w/mesa-build-$NAME
[ "$KEEP_BUILD" = 1 ] || rm -rf $BUILD
[ -d $BUILD ] || quietly mesa-setup meson setup $BUILD . --cross-file /w/android.ini --prefix=/w/mesa-out $COMMON $CLC \
  -Dplatforms=android -Dplatform-sdk-version=$SDK -Dandroid-stub=true -Db_ndebug=true -Dstrip=true -Dcpp_rtti=false -Dshader-cache=enabled \
  "-Dc_args=-I$DRM/include -I$DRM/include/libdrm" "-Dcpp_args=-I$DRM/include -I$DRM/include/libdrm" \
  $(off android-libbacktrace glvnd llvm microsoft-clc xlib-lease)
quietly mesa-build ninja -C $BUILD
FILE=vulkan.$NAME.so; [ "$VK" != amd_video ] || FILE=radeonsi_drv_video.so
$BIN/llvm-strip --strip-unneeded -o /out/$FILE "$(find $BUILD -name $LIBRARY)"
sha256sum /out/$FILE
$BIN/llvm-readelf -d /out/$FILE | grep NEEDED
IN_CONTAINER
