#!/bin/sh
set -eu

cd "$(dirname "$0")"
: "${WINCE_TOOLCHAIN:?Set WINCE_TOOLCHAIN to the extracted wince-toolchain directory}"
sysroot="$WINCE_TOOLCHAIN/sysroot/armv5te-unknown-wince"
mkdir -p build

if [ -n "${WINCE_EMULATOR:-}" ]; then
    : "${WINCE_EMULATOR_ROOT:?Set WINCE_EMULATOR_ROOT to the Linux library overlay}"
    "$WINCE_EMULATOR" -m -C ":$WINCE_EMULATOR_ROOT" \
        "$WINCE_TOOLCHAIN/bin/llvm-objcopy" --remove-section=.exidx --remove-section=.ARM.exidx \
        --strip-symbol=__aeabi_unwind_cpp_pr0 --strip-symbol=__aeabi_unwind_cpp_pr1 \
        "$sysroot/lib/armv5te-unknown-wince/libclang_rt.builtins.a" build/ce-builtins.a
    set -- "$WINCE_EMULATOR" -m -C ":$WINCE_EMULATOR_ROOT" "$WINCE_TOOLCHAIN/bin/clang"
else
    "$WINCE_TOOLCHAIN/bin/llvm-objcopy" --remove-section=.exidx --remove-section=.ARM.exidx \
        --strip-symbol=__aeabi_unwind_cpp_pr0 --strip-symbol=__aeabi_unwind_cpp_pr1 \
        "$sysroot/lib/armv5te-unknown-wince/libclang_rt.builtins.a" build/ce-builtins.a
    set -- "$WINCE_TOOLCHAIN/bin/clang"
fi

"$@" --target=armv5te-unknown-wince -fuse-ld=lld --sysroot="$sysroot" \
    -I"$sysroot/w32api/include" -Iinclude -Ivendor/zcarlink \
    -D_WIN32_WCE=0x0600 -DUNICODE -D_UNICODE -DJOVI_PROBE_IPHLPAPI \
    -O2 -Wall -Wextra -std=gnu99 -fno-stack-protector -fno-builtin \
    -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables \
    -ffunction-sections -fdata-sections \
    src/startup.c src/main.c src/wince_http.c src/carmode_address.c src/carmode_client.c \
    src/network_probe.c src/wince_wifi.c src/image_scale.c src/display_layout.c vendor/zcarlink/ce_jpeg.c \
    -nostdlib -L"$sysroot/w32api/lib" -lcoredll \
    build/ce-builtins.a \
    -Wl,/entry:WinMainCRTStartup,/subsystem:windowsce,--gc-sections \
    -o build/JoviWinCE.exe

if [ -n "${WINCE_EMULATOR:-}" ]; then
    "$WINCE_EMULATOR" -m -C ":$WINCE_EMULATOR_ROOT" \
        "$WINCE_TOOLCHAIN/bin/llvm-readobj" --file-headers --coff-imports \
        build/JoviWinCE.exe > build/imports.txt
else
    "$WINCE_TOOLCHAIN/bin/llvm-readobj" --file-headers --coff-imports \
        build/JoviWinCE.exe > build/imports.txt
fi
