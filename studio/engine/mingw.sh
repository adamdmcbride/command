#!/bin/bash
# Makes the compiler that kit.sh's windows needs, on a Mac that has no llvm-mingw: a clang and lld of any kind (LLVM: their folder) with
# mingw-w64's headers and libraries and LLVM's C++ library, built here from their sources in some minutes: mingw.sh FOLDER.
# The order is llvm-mingw's (github.com/mstorsjo/llvm-mingw). With an llvm-mingw of your own on the PATH, none of this is needed.
set -euo pipefail
LLVM=${LLVM:-/opt/homebrew/opt/llvm} T=x86_64-w64-mingw32
mkdir -p "$1/src"; cd "$1"; R=$PWD; J=-j${JOBS:-8}
export PATH=$R/bin:$PATH
[[ -d src/mingw-w64 ]] || git clone -q --depth 1 --branch v13.0.0 https://github.com/mingw-w64/mingw-w64.git src/mingw-w64
if [[ ! -d src/llvm/libcxx ]]; then
  V=$("$LLVM/bin/clang" --version | sed -En 's/.*version ([0-9.]+).*/\1/p')
  git clone -q --depth 1 --branch llvmorg-$V --filter=blob:none --sparse https://github.com/llvm/llvm-project.git src/llvm
  git -C src/llvm sparse-checkout set runtimes cmake llvm/cmake llvm/utils/llvm-lit llvm/utils/lit compiler-rt/cmake compiler-rt/lib/builtins compiler-rt/include libunwind libcxxabi libcxx libc
fi
# the compiler, under the names that builds look for
mkdir -p bin $T
RES=$("$LLVM/bin/clang" -print-resource-dir); mkdir -p res; ln -sfn "$RES/include" res/include; mkdir -p res/lib/windows
for C in clang clang++; do
  printf '#!/bin/sh\nexec "%s" --target=%s --sysroot="%s" -resource-dir "%s/res" -B"%s/bin" -rtlib=compiler-rt -unwindlib=libunwind -stdlib=libc++ -fuse-ld=lld -Wno-unused-command-line-argument "$@"\n' "$LLVM/bin/$C" $T "$R" "$R" "$R" > bin/$T-$C
  chmod +x bin/$T-$C
done
for X in ar ranlib dlltool nm objcopy objdump strip; do ln -sf "$LLVM/bin/llvm-$X" bin/$T-$X; done
ln -sf "$(ls "$LLVM/bin/ld.lld" /opt/homebrew/opt/lld/bin/ld.lld 2>/dev/null | head -1)" bin/ld.lld
printf '#!/bin/sh\nexec "%s/bin/llvm-windres" -F pe-x86-64 -I "%s/%s/include" "$@"\n' "$LLVM" "$R" $T > bin/$T-windres.new && chmod +x bin/$T-windres.new && mv bin/$T-windres.new bin/$T-windres
CONF=(--host=$T --prefix="$R/$T" CC=$T-clang CXX=$T-clang++ AR=$T-ar RANLIB=$T-ranlib DLLTOOL=$T-dlltool NM=$T-nm STRIP=$T-strip RC=$T-windres)
if [[ ! -f $T/lib/libkernel32.a ]]; then
  mkdir -p src/headers src/crt
  (cd src/headers && ../mingw-w64/mingw-w64-headers/configure --prefix="$R/$T" --with-default-win32-winnt=0x0A00 --with-default-msvcrt=ucrt && make install)
  (cd src/crt && ../mingw-w64/mingw-w64-crt/configure "${CONF[@]}" --disable-lib32 --enable-lib64 --with-default-msvcrt=ucrt && make $J && make install)
fi
CM=(-G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=x86_64 -DCMAKE_C_COMPILER=$T-clang -DCMAKE_CXX_COMPILER=$T-clang++
  -DCMAKE_ASM_COMPILER=$T-clang -DCMAKE_AR="$R/bin/$T-ar" -DCMAKE_RANLIB="$R/bin/$T-ranlib" -DCMAKE_RC_COMPILER="$R/bin/$T-windres" -DCMAKE_C_COMPILER_WORKS=1 -DCMAKE_CXX_COMPILER_WORKS=1 -DCMAKE_C_COMPILER_TARGET=$T -DCMAKE_CXX_COMPILER_TARGET=$T -DCMAKE_ASM_COMPILER_TARGET=$T)
if [[ ! -f res/lib/windows/libclang_rt.builtins-x86_64.a ]]; then
  cmake -S src/llvm/compiler-rt/lib/builtins -B src/builtins "${CM[@]}" -DCOMPILER_RT_DEFAULT_TARGET_ONLY=ON -DCOMPILER_RT_USE_BUILTINS_LIBRARY=ON -DCOMPILER_RT_EXCLUDE_ATOMIC_BUILTIN=OFF
  cmake --build src/builtins $J
  cp "$(find src/builtins -name 'libclang_rt.builtins*.a' | head -1)" res/lib/windows/libclang_rt.builtins-x86_64.a
fi
if [[ ! -f $T/lib/libpthread.a ]]; then
  mkdir -p src/pthreads
  (cd src/pthreads && ../mingw-w64/mingw-w64-libraries/winpthreads/configure "${CONF[@]}" --disable-shared --enable-static && make $J && make install)
fi
cmake -S src/llvm/runtimes -B src/runtimes "${CM[@]}" -DCMAKE_INSTALL_PREFIX="$R/$T" -DLLVM_ENABLE_RUNTIMES="libunwind;libcxxabi;libcxx" \
  -DLIBUNWIND_USE_COMPILER_RT=ON -DLIBUNWIND_ENABLE_SHARED=OFF -DLIBCXX_USE_COMPILER_RT=ON -DLIBCXXABI_USE_COMPILER_RT=ON -DLIBCXXABI_USE_LLVM_UNWINDER=ON \
  -DLIBCXX_ENABLE_SHARED=OFF -DLIBCXXABI_ENABLE_SHARED=OFF -DLIBCXX_ENABLE_STATIC_ABI_LIBRARY=ON -DLIBCXX_INCLUDE_TESTS=OFF -DLIBCXXABI_INCLUDE_TESTS=OFF -DLIBUNWIND_INCLUDE_TESTS=OFF -DLIBCXX_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_TESTS=OFF -DLIBCXX_HAS_WIN32_THREAD_API=ON -DLIBCXXABI_HAS_WIN32_THREAD_API=ON
cmake --build src/runtimes $J && cmake --install src/runtimes
printf '#include <iostream>\n#include <thread>\nint main() { std::thread([] { std::cout << "here" << std::endl; }).join(); try { throw 1; } catch (int) {} }\n' > src/try.cpp
$T-clang++ -static -O2 src/try.cpp -o src/try.exe && echo "MINGW_PASS $R/bin"
