#!/usr/bin/env bash
# mayhem/test.sh — functional oracle. tiny386 ships no test suite, so this boots
# upstream's own headless emulator (tiny386_headless, built by build.sh with normal
# flags) on small hand-assembled real-mode BIOS images. Each guest computes values
# (a summation loop, a 16x16 MUL), prints them as hex through the debug port 0x402,
# then writes "Shutdown" to port 0x8900 so the emulator exits. The guest's output must
# match the known answer exactly: this checks the .ini parser, ROM loading, the reset
# vector, the CPU's arithmetic/stack/string instructions and the port dispatch.
set -uo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${SRC:=/mayhem}"
cd "$SRC"

emit_ctrf() {
  local tool="$1" passed="$2" failed="$3" skipped="${4:-0}" pending="${5:-0}" other="${6:-0}"
  local tests=$(( passed + failed + skipped + pending + other ))
  cat > "${CTRF_REPORT:-$SRC/ctrf-report.json}" <<JSON
{
  "results": {
    "tool": { "name": "$tool" },
    "summary": {
      "tests": $tests,
      "passed": $passed,
      "failed": $failed,
      "pending": $pending,
      "skipped": $skipped,
      "other": $other
    }
  }
}
JSON
  printf 'CTRF {"results":{"tool":{"name":"%s"},"summary":{"tests":%d,"passed":%d,"failed":%d,"pending":%d,"skipped":%d,"other":%d}}}\n' \
    "$tool" "$tests" "$passed" "$failed" "$pending" "$skipped" "$other"
  [ "$failed" -eq 0 ]
}

EMU="$SRC/tiny386_headless"
if [ ! -x "$EMU" ]; then
  echo "test.sh: $EMU missing (mayhem/build.sh builds it)" >&2
  emit_ctrf "tiny386-guest-rom" 0 1
  exit 1
fi

WORK="$(mktemp -d "${TMPDIR:-/tmp}/tiny386-test.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

hexbytes() { local h; for h in "$@"; do printf "\\x$h"; done; }

# make_rom <file> <cx lo> <cx hi> <ax lo> <ax hi> <bx lo> <bx hi>
# 64 KiB image loaded at f0000-fffff; code at f000:0000, reset vector jumps there.
make_rom() {
  local f="$1"
  head -c 65536 /dev/zero > "$f"
  {
    hexbytes fa 31 c0 8e d0 bc 00 7c          # cli; xor ax,ax; mov ss,ax; mov sp,7c00
    hexbytes b9 "$2" "$3"                     # mov cx,N
    hexbytes 01 c8 e2 fc                      # l: add ax,cx; loop l
    hexbytes e8 2e 00                         # call printhex
    hexbytes b8 "$4" "$5" bb "$6" "$7"        # mov ax,A; mov bx,B
    hexbytes f7 e3 50 89 d0 e8 20 00          # mul bx; push ax; mov ax,dx; call printhex
    hexbytes 58 e8 1c 00                      # pop ax; call printhex
    hexbytes ba 00 89 8c c8 8e d8 be 80 00    # mov dx,8900; mov ax,cs; mov ds,ax; mov si,80
    hexbytes ac 84 c0 74 03 ee eb f8          # s: lodsb; test al,al; jz h; out dx,al; jmp s
    hexbytes f4 eb fd                         # h: hlt; jmp h
    hexbytes 90 90 90 90 90 90 90             # pad to 0x40
    # printhex (0x40): print AX as 4 hex digits + newline to port 0x402
    hexbytes 89 c3 b9 04 00 ba 02 04          # mov bx,ax; mov cx,4; mov dx,402
    hexbytes c1 c3 04 88 d8 24 0f 04 30       # d: rol bx,4; mov al,bl; and al,f; add al,30
    hexbytes 3c 39 76 02 04 07 ee e2 ee       # cmp al,39; jbe o; add al,7; o: out dx,al; loop d
    hexbytes b0 0a ee c3                      # mov al,0a; out dx,al; ret
  } | dd of="$f" conv=notrunc status=none
  printf 'Shutdown\0' | dd of="$f" bs=1 seek=$((0x80)) conv=notrunc status=none
  hexbytes ea 00 00 00 f0 | dd of="$f" bs=1 seek=$((0xfff0)) conv=notrunc status=none
}

passed=0; failed=0
run_case() { # <name> <expected output> <rom args...>
  local name="$1" want="$2"; shift 2
  local rom="$WORK/$name.bin" ini="$WORK/$name.ini" got
  make_rom "$rom" "$@"
  printf '[pc]\nbios = %s\nvga_bios =\nmem_size = 4M\n[cpu]\ngen = 5\nfpu = 0\n' "$rom" > "$ini"
  got="$(cd "$WORK" && timeout 20 "$EMU" "$ini" 2>/dev/null)"
  if [ "$got" == "$(printf "$want")" ]; then
    echo "PASS $name"; passed=$((passed + 1))
  else
    echo "FAIL $name: expected $(printf "$want" | od -c | head -3) got $(printf '%s' "$got" | od -c | head -3)"
    failed=$((failed + 1))
  fi
}

# sum(1..100)=0x13BA, 1234*5678=0x006AE9BC
run_case sum100_mul      '13BA\n006A\nE9BC'  64 00 d2 04 2e 16
# sum(1..65535) mod 2^16=0x8000, 0xFFFF*0xFFFF=0xFFFE0001
run_case sum65535_mulmax '8000\nFFFE\n0001'  ff ff ff ff ff ff
# sum(1..1)=1, 0*7=0
run_case sum1_mulzero    '0001\n0000\n0000'  01 00 00 00 07 00
# sum(1..10)=0x37, 0x100*0x100=0x00010000
run_case sum10_mul256    '0037\n0001\n0000'  0a 00 00 01 00 01

emit_ctrf "tiny386-guest-rom" "$passed" "$failed"
