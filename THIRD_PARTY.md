# Third-party components

## ZCarlink JPEG decoder

- Upstream: https://github.com/EVOL-Z/ZCarlink
- Commit: 5d7a6e623a8e8e8c3c8779ce9575251a08eaa18a
- Files: vendor/zcarlink/ce_jpeg.c and vendor/zcarlink/ce_jpeg.h
- License: MIT, full text retained in vendor/zcarlink/LICENSE in the source repository and licenses/ZCarlink-MIT.txt in the device package
- Local changes: five IDCT signed left shifts replaced with equivalent multiplications, allowing ordinary JPEG coefficients to pass undefined-behavior checks.

## Build toolchain

The LLVM build uses samusun343-ai/wince-toolchain v1.100.1-dev.3 and compiler-rt integer builtins. Compiler-rt is licensed under Apache-2.0 WITH LLVM-exception; its license and credits are retained in vendor/compiler-rt. The build removes exception metadata and its now-unused personality references from a private copy of the builtins archive. Toolchain programs and system libraries are not included in the device package.

The device package retains these texts as licenses/Compiler-RT.txt and licenses/Compiler-RT-CREDITS.txt.

Careasy and vivo components are external applications. Their source code, APKs and authentication material are not included in this project or its device package.
