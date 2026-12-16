#!/usr/bin/env bash
# mayhem/build.sh — builds the tiny386 fuzz harnesses (ASan+UBSan, libFuzzer) and the
# normal-flags tiny386_headless that mayhem/test.sh runs. Re-runnable, no network.
set -euo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH

: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}" ; : "${LIB_FUZZING_ENGINE:=-fsanitize=fuzzer}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
: "${SRC:=/mayhem}"
export SANITIZER_FLAGS DEBUG_FLAGS CC CXX LIB_FUZZING_ENGINE MAYHEM_JOBS COVERAGE_FLAGS

cd "$SRC"

# 1) The test oracle: upstream's own headless emulator, upstream Makefile, NORMAL flags
#    (no slirp/tuntap: no extra libraries, the NE2000 uses its null backend).
make prepare CC="$CC" HOSTCC="$CC" Q=@
make -j"$MAYHEM_JOBS" CC="$CC" HOSTCC="$CC" USE_SLIRP=n USE_TUNTAP=n \
     CFLAGS_="-I . -Wall -O2 -g $COVERAGE_FLAGS" LDFLAGS_="$COVERAGE_FLAGS" tiny386_headless

# 2) The emulator objects again, instrumented, once per CPU-core variant (the core is a
#    compile-time switch). Every object force-includes mayhem/fuzz_alloc.h (see there).
OUT="$SRC/mayhem/build"
mkdir -p "$OUT"
BASE_CFLAGS="-I $SRC -I $SRC/mayhem -O1 -DI386_ENABLE_FPU -DI386_ENABLE_MMX -DI386_ENABLE_SSE \
 -DI386_ENABLE_SSE2 -DI386_ENABLE_SSE3 -DI386_ENABLE_SSSE3 -DUSE_FMOPL -w"
FUZZ_CFLAGS="$SANITIZER_FLAGS $DEBUG_FLAGS -fsanitize=fuzzer-no-link"
DEV_SRCS="ini.c i8259.c i8254.c ide.c vga.c vgafont.c i8042.c misc.c adlib.c ne2000.c i8257.c sb16.c pcspk.c fmopl.c pc.c pci.c"

compile() { # <variant> <extra cflags> <sources...>
  local v="$1" extra="$2"; shift 2
  mkdir -p "$OUT/$v"
  local pids=() s o
  for s in "$@"; do
    o="$OUT/$v/$(echo "$s" | tr / _).o"
    local relax=""
    # The CPU cores define CR0_PG and friends as (1 << 31), and load guest memory with
    # unaligned u16/u32 accesses by design: UBSan's shift-base and alignment checks fire
    # on those on every input, so they are relaxed on the three CPU-core files only.
    case "$s" in i386.c|amd64.c|fast/fast.c) relax="-fno-sanitize=shift-base,alignment" ;; esac
    # amd64.c and fast/fast.c are single huge interpreter functions: with ASan+UBSan, -O1 takes
    # 3 and 15 minutes to compile (vs ~10-20 s at -O0), so they are built at -O0.
    case "$s" in amd64.c|fast/fast.c) relax="$relax -O0" ;; esac
    # Re-runs skip objects newer than their source and every header (idempotent and quick).
    if [ -f "$o" ] && [ -z "$(find "$SRC/$s" "$SRC" "$SRC/fast" "$SRC/mayhem" -maxdepth 1 \( -name '*.h' -o -name '*.inc' -o -name '*.def' -o -path "$SRC/$s" -o -name build.sh \) -newer "$o" -print -quit)" ]; then
      continue
    fi
    $CC $BASE_CFLAGS $extra $FUZZ_CFLAGS $relax -include "$SRC/mayhem/fuzz_alloc.h" -c "$SRC/$s" -o "$o" &
    pids+=($!)
  done
  for p in "${pids[@]}"; do wait "$p"; done
  $CC $BASE_CFLAGS $extra $FUZZ_CFLAGS -c "$SRC/mayhem/fuzz_hal.c" -o "$OUT/$v/fuzz_hal.o"
}

compile i386  ""                                   $DEV_SRCS i386.c fpu.c
# amd64 as upstream's USE_AMD64=full builds it (Makefile: amd64-comb.o + i386-comb.o): the
# long-mode core boots the real-mode BIOS through the i386 legacy core (AMD64_ENABLE_LEG32),
# and switches to amd64.c on entering long mode. Without LEG32, amd64.c resets to linear
# 0xfff0 and never runs the ROM. COMP32 (32-bit compat mode in long mode) is kept on as well.
AMD64_FLAGS="-DUSE_AMD64 -DAMD64_ENABLE_LEG32 -DAMD64_ENABLE_COMP32"
compile amd64 "$AMD64_FLAGS"                       $DEV_SRCS amd64.c fpu.c
compile leg32 "-DAMD64_ENABLE_LEG32"               i386.c fpu.c
: "${LD:=ld}"
OBJCOPY="$(command -v objcopy || command -v llvm-objcopy)"
comb() { # <out.o> <symbol list> <objects...>: the upstream Makefile's ld -r + objcopy step
  local o="$1" syms="$2"; shift 2
  "$LD" -r -o "$o" "$@"
  "$OBJCOPY" --localize-hidden --keep-global-symbols="$SRC/$syms" "$o"
}
mkdir -p "$OUT/amd64comb"
comb "$OUT/amd64comb/amd64-comb.o" amd64_syms.txt "$OUT/amd64/amd64.c.o" "$OUT/amd64/fpu.c.o"
comb "$OUT/amd64comb/i386-comb.o"  i386_syms.txt  "$OUT/leg32/i386.c.o" "$OUT/leg32/fpu.c.o"
compile fast  "-DUSE_FAST -DFAST_PD"               $DEV_SRCS fast/fast.c fpu.c
# IDE with compressed-ISO (CISO) CD support, as upstream's ENABLE_CISO=zlib builds it
compile ciso  "-DIDE_ENABLE_CISO -include zlib.h"  ide.c

$CXX $SANITIZER_FLAGS $DEBUG_FLAGS -c "$SRC/mayhem/lsan_off.cc" -o "$OUT/lsan_off.o"
$CC $SANITIZER_FLAGS $DEBUG_FLAGS -c "$STANDALONE_FUZZ_MAIN" -o "$OUT/standalone_main.o"

link() { # <name> <variant> <harness cflags> <harness.c> <objects...> -- <libs>
  local name="$1" v="$2" hflags="$3" harness="$4"; shift 4
  $CC $BASE_CFLAGS $hflags $FUZZ_CFLAGS -c "$SRC/mayhem/$harness" -o "$OUT/$v/$name.o"
  $CC $SANITIZER_FLAGS $DEBUG_FLAGS $LIB_FUZZING_ENGINE "$OUT/$v/$name.o" "$@" "$OUT/lsan_off.o" -lm -lz -o "$SRC/$name"
  $CC $SANITIZER_FLAGS $DEBUG_FLAGS "$OUT/standalone_main.o" "$OUT/$v/$name.o" "$@" "$OUT/lsan_off.o" -lm -lz -o "$SRC/$name-standalone"
}

objs() { ls "$OUT/$1"/*.o | grep -v '/fuzz_[^/]*\.o$' ; echo "$OUT/$1/fuzz_hal.o"; }

link fuzz_rom_i386  i386  ""                                  fuzz_pc.c  $(objs i386)
link fuzz_rom_amd64 amd64 "$AMD64_FLAGS"                     fuzz_pc.c  $(objs amd64 | grep -v -e /amd64.c.o -e /fpu.c.o) "$OUT"/amd64comb/*.o
link fuzz_rom_fast  fast  "-DUSE_FAST -DFAST_PD"              fuzz_pc.c  $(objs fast)
link fuzz_ports     i386  "-DFUZZ_PORTS"                      fuzz_pc.c  $(objs i386)
link fuzz_vga       i386  ""                                  fuzz_vga.c "$OUT/i386/vga.c.o" "$OUT/i386/vgafont.c.o" "$OUT/i386/pci.c.o" "$OUT/i386/fuzz_hal.o"
link fuzz_ini       i386  ""                                  fuzz_ini.c $(objs i386)
link fuzz_ide       ciso  "-DIDE_ENABLE_CISO"                 fuzz_ide.c "$OUT/ciso/ide.c.o" "$OUT/i386/pci.c.o" "$OUT/i386/fuzz_hal.o"

ls -l "$SRC"/fuzz_* "$SRC/tiny386_headless"
