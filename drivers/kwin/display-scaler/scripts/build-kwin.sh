#!/bin/bash
# R-0670: build KWin 6.6.2 + Command patches 0001-0006 for the Pi 5 (Command OS r26, aarch64),
# in a chroot made from the Pi's own /usr (its gcc 15, Qt 6.10.2, KF6 6.23, Plasma 6.6.2),
# inside the M5's aarch64 builder VM. Nothing is installed anywhere: the result is a DESTDIR tree.
#   build-kwin.sh WORK PATCHDIR KWIN_SRC ECM_SRC [stage]
#   stages: root ecm configure build test release package (default: all, in order)
#   configure/build/test: a BUILD_TESTING=ON tree (/build/kwin-build) used only for the tests.
#   release/package: the artifact, built like the Pi's package (makepkg flags with lto, debug split,
#   BUILD_TESTING=OFF, Arch install dirs), staged with DESTDIR and stripped like makepkg strips.
set -euo pipefail
W=$1 P=$2 KSRC=$3 ESRC=$4; shift 4
# The chroot must be on a case-sensitive Linux filesystem: the VM's /mnt/command-os share is
# the Mac's case-insensitive disk. ROOT defaults to an ext4 image file kept in WORK, loop-mounted.
R=${ROOT:-/mnt/claude-kwin/root}
if ! mountpoint -q "$(dirname "$R")"; then
  [ -f "$W/kwin-build.ext4" ] || { truncate -s 60G "$W/kwin-build.ext4"; mkfs.ext4 -q -F "$W/kwin-build.ext4"; }
  sudo mkdir -p "$(dirname "$R")" && sudo mount -o loop "$W/kwin-build.ext4" "$(dirname "$R")"
fi
stages=${*:-root ecm configure build test release package}
in_root() { sudo chroot "$R" /usr/bin/env -i HOME=/build PATH=/usr/bin:/usr/sbin LANG=C.UTF-8 /bin/bash -lc "$1"; }
mounts() {
  for m in proc sys dev dev/pts; do mountpoint -q "$R/$m" || sudo mount --bind /$m "$R/$m"; done
}
for s in $stages; do case $s in
root)
  sudo rm -rf "$R"; sudo mkdir -p "$R"
  zstd -dc "$W/pi-root.tar.zst" | sudo tar -C "$R" -xf -
  sudo mkdir -p "$R"/{proc,sys,dev,tmp,build,run} && sudo chmod 1777 "$R/tmp"
  for l in bin:usr/bin sbin:usr/bin lib:usr/lib lib64:usr/lib; do [ -e "$R/${l%%:*}" ] || sudo ln -s "${l#*:}" "$R/${l%%:*}"; done
  sudo cp /etc/resolv.conf "$R/etc/" 2>/dev/null || true
  # KDEInstallDirs picks lib (not lib64) on Arch by finding /etc/arch-release
  [ -e "$R/etc/arch-release" ] || sudo touch "$R/etc/arch-release"
  sudo chown -R "$(id -u):$(id -g)" "$R/build"
  ;;
ecm)
  rm -rf "$R/build/ecm-src" && cp -a "$ESRC" "$R/build/ecm-src"
  mounts
  in_root 'cmake -S /build/ecm-src -B /build/ecm-build -G Ninja -DCMAKE_INSTALL_PREFIX=/opt/ecm -DBUILD_TESTING=OFF -DBUILD_HTML_DOCS=OFF -DBUILD_MAN_DOCS=OFF -DBUILD_QTHELP_DOCS=OFF >/build/ecm.log && cmake --build /build/ecm-build >>/build/ecm.log && DESTDIR=/build/ecm-root cmake --install /build/ecm-build >>/build/ecm.log && echo ECM_OK'
  ;;
configure)
  rm -rf "$R/build/kwin-src" && cp -a "$KSRC" "$R/build/kwin-src"
  rm -rf "$R/build/kwin-src/.git"
  # Only use the tested 1.2 series. Later experiments share this directory.
  P=$(cd "$P" && pwd)
  (cd "$P" && sha256sum -c 1.2.sha256)
  (
    cd "$R/build/kwin-src"
    while read -r digest patch; do
      git apply --check "$P/$patch"
      git apply "$P/$patch"
      echo "applied $patch"
    done < "$P/1.2.sha256"
  )
  mounts
  # Arch's kwin PKGBUILD: cmake -B build -S kwin-$pkgver -DCMAKE_INSTALL_LIBEXECDIR=lib -DBUILD_TESTING=OFF,
  # with makepkg's CFLAGS/CXXFLAGS/LDFLAGS and no build type (the Pi ships KWinTargets-noconfig.cmake). Tests are on here so they can run;
  # they add test binaries only and change no installed file.
  in_root '. /etc/makepkg.conf; export CFLAGS CXXFLAGS LDFLAGS; cmake -S /build/kwin-src -B /build/kwin-build -G Ninja \
    -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBEXECDIR=lib \
    -DCMAKE_PREFIX_PATH=/build/ecm-root/opt/ecm -DBUILD_TESTING=ON > /build/configure.log 2>&1; rc=$?; grep -E "^-- The following (OPTIONAL |RECOMMENDED |REQUIRED )?packages have not been found" -A40 /build/configure.log | head -60; exit $rc' && echo CONFIGURE_OK
  ;;
build)
  mounts
  in_root 'nice -n 10 cmake --build /build/kwin-build -j6 > /build/build.log 2>&1; rc=$?; tail -5 /build/build.log; exit $rc' && echo BUILD_OK
  ;;
test)
  mounts
  in_root 'cd /build/kwin-build && export QT_QPA_PLATFORM=offscreen XDG_RUNTIME_DIR=/tmp/xdg KWIN_COMPOSE=O2ES LIBGL_ALWAYS_SOFTWARE=1; mkdir -p -m 700 /tmp/xdg; \
    ctest --output-on-failure --timeout 300 -R "${TESTS:-kwin-testP030Formats|kwin-testColorspaces|kwin-testColorManagement|kwin-testDrm|kwin-testSceneOpenGL}" > /build/test.log 2>&1; rc=$?; grep -E "tests passed|Test +#|\\*\\*\\*" /build/test.log; exit 0'
  ;;
baseline)
  # unpatched KWin 6.6.2 with the same flags and tests, to tell environment failures from patch failures
  rm -rf "$R/build/kwin-base-src" && cp -a "$KSRC" "$R/build/kwin-base-src" && rm -rf "$R/build/kwin-base-src/.git"
  mounts
  in_root '. /etc/makepkg.conf; export CFLAGS CXXFLAGS LDFLAGS; cmake -S /build/kwin-base-src -B /build/kwin-base-build -G Ninja \
    -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBEXECDIR=lib \
    -DCMAKE_PREFIX_PATH=/build/ecm-root/opt/ecm -DBUILD_TESTING=ON > /build/base-configure.log 2>&1 && \
    nice -n 10 cmake --build /build/kwin-base-build -j6 > /build/base-build.log 2>&1 && echo BASELINE_BUILD_OK && \
    mkdir -p /build/test-home /tmp/xdg && chmod 700 /tmp/xdg && cd /build/kwin-base-build && \
    HOME=/build/test-home XDG_RUNTIME_DIR=/tmp/xdg QT_QPA_PLATFORM=offscreen ctest -j6 --timeout 180 --output-on-failure > /build/base-test-all.log 2>&1; grep -E "tests passed" /build/base-test-all.log'
  ;;
all-tests)
  mounts
  in_root 'mkdir -p /build/test-home /tmp/xdg && chmod 700 /tmp/xdg && cd /build/kwin-build && \
    HOME=/build/test-home XDG_RUNTIME_DIR=/tmp/xdg QT_QPA_PLATFORM=offscreen ctest -j6 --timeout 180 --output-on-failure > /build/test-all.log 2>&1; grep -E "tests passed" /build/test-all.log'
  ;;
release)
  [ -e "$R/etc/arch-release" ] || sudo touch "$R/etc/arch-release"
  mounts
  in_root '. /etc/makepkg.conf; CFLAGS+=" $LTOFLAGS $DEBUG_CFLAGS -ffile-prefix-map=/build/kwin-src=/usr/src/debug/kwin"; CXXFLAGS+=" $LTOFLAGS $DEBUG_CXXFLAGS -ffile-prefix-map=/build/kwin-src=/usr/src/debug/kwin"; LDFLAGS+=" $LTOFLAGS"; export CFLAGS CXXFLAGS LDFLAGS;     rm -rf /build/kwin-release; cmake -S /build/kwin-src -B /build/kwin-release -G Ninja -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBEXECDIR=lib       -DCMAKE_PREFIX_PATH=/build/ecm-root/opt/ecm -DBUILD_TESTING=OFF > /build/release-configure.log 2>&1 &&     nice -n 10 cmake --build /build/kwin-release -j6 > /build/release-build.log 2>&1; rc=$?; tail -3 /build/release-build.log; exit $rc' && echo RELEASE_BUILD_OK
  ;;
package)
  # DESTDIR install of the release tree, then a pacman package made by the Pi's own makepkg
  cp "$(dirname "$0")/PKGBUILD" "$R/build/PKGBUILD"
  # KF6DocTools is not on the Pi, so the HTML handbook cannot be built here; the package carries the
  # Pi's own unchanged kwin 6.6.2-1 handbook files (pi-kwin-docs.tar.zst, from pacman -Qlq kwin) so
  # the file list matches the installed package exactly.
  [ -f "$W/pi-kwin-docs.tar.zst" ] && cp "$W/pi-kwin-docs.tar.zst" "$R/build/"
  mounts
  in_root 'set -e; rm -rf /build/pkg-raw /build/makepkg; DESTDIR=/build/pkg-raw cmake --install /build/kwin-release > /build/install.log 2>&1; \
    [ -f /build/pi-kwin-docs.tar.zst ] && zstd -dc /build/pi-kwin-docs.tar.zst | tar -C /build/pkg-raw -xf -; \
    mkdir -p /build/makepkg && cp /build/PKGBUILD /build/makepkg/ && chown -R nobody /build/makepkg && chmod -R a+rX /build/pkg-raw; \
    cd /build/makepkg && setpriv --reuid=nobody --regid=nobody --clear-groups env HOME=/build/makepkg PACKAGER="Command OS build (R-0670)" \
      SOURCE_DATE_EPOCH=$(date +%s) makepkg --nodeps --noconfirm --skipinteg > /build/makepkg.log 2>&1; ls /build/makepkg/*.pkg.tar.zst; echo PACKAGE_OK'
  ;;
esac; done
