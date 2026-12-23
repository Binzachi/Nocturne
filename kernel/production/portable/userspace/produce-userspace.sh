#!/bin/bash
set -Eeuo pipefail
umask 077
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
phase=mount-contract
trap 'rc=$?; printf "phase\t%s\nexit_status\t%s\n" "$phase" "$rc" > /evidence/namespace-status.tsv; exit "$rc"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
for p in /usr /opt/nocturne/compiler /etc /userspace-source /kernel-source /kernel-build /font.ttf /initial-module.ko.zst /contracts /produce.sh; do
    awk -v p="$p" '$5==p{n++;if($6!~/(^|,)ro(,|$)/)bad=1}END{exit(n!=1||bad)}' /proc/self/mountinfo || fail "Expected read-only input mount: $p"
done
for p in /work /evidence /tmp; do
    awk -v p="$p" '$5==p{n++;if($6!~/(^|,)rw(,|$)/)bad=1}END{exit(n!=1||bad)}' /proc/self/mountinfo || fail "Expected writable operation mount: $p"
done
readonly prefix=/opt/nocturne/compiler cc=/opt/nocturne/compiler/bin/xgcc
readonly frontend="$prefix/libexec/gcc/x86_64-pc-linux-gnu/16.2.1" runtime="$prefix/lib/gcc/x86_64-pc-linux-gnu/16.2.1"
[[ $PATH == "$prefix/bin:/usr/bin:/bin" && ! -e /home && ! -e /root ]] || fail 'Unexpected build environment exposure.'
phase=compiler-contract
[[ "$cc" -ef "$prefix/bin/gcc" && $("$cc" -dumpfullversion) == 16.2.1 && $("$cc" -dumpmachine) == x86_64-pc-linux-gnu ]] || fail 'Selected compiler differs.'
"$cc" --version > /evidence/compiler-version.txt
"$cc" -std=c23 -fasm -fms-extensions -dM -E -x c /dev/null > /evidence/compiler-macros.txt
grep -Fxq '#define __STDC_VERSION__ 202311L' /evidence/compiler-macros.txt || fail 'Finalized C23 macro missing.'
for tool in cc1 as ld; do
    path=$("$cc" "-B$frontend/" "-B$runtime/" "-print-prog-name=$tool")
    [[ $path == /* ]] || path=$(command -v "$path") || fail "Unresolved compiler program: $tool"
    case $tool in cc1) expected="$frontend/cc1";; *) expected="/usr/bin/$tool";; esac
    [[ $(realpath -e -- "$path") == "$expected" ]] || fail "Incorrect compiler program: $tool"
    printf '%s\t%s\n' "$tool" "$expected" >> /evidence/compiler-programs.tsv
done
[[ $(realpath -e -- "$("$cc" "-B$frontend/" "-B$runtime/" -print-libgcc-file-name)") == "$runtime/libgcc.a" ]] || fail 'Unexpected compiler runtime selection.'
(cd "$runtime/include" && sha256sum --check --strict --quiet /contracts/compiler-headers.sha256) || fail 'Private compiler headers differ.'
/usr/bin/readelf -W -h -l -d /usr/lib/libfreetype.so.6.20.7 /usr/lib/libpng16.so.16.59.0 /kernel-build/usr/gen_init_cpio > /evidence/build-input-elf.txt
for pair in 'libfreetype.so.6:libfreetype.so.6.20.7' 'libpng16.so.16:libpng16.so.16.59.0'; do
    alias=${pair%%:*}; member=${pair#*:}
    [[ $(realpath -e -- "/usr/lib/$alias") == "/usr/lib/$member" ]] || fail 'Unexpected runtime library alias.'
    /usr/bin/readelf -W -d "/usr/lib/$member" | grep -F "Library soname: [$alias]" > /dev/null || fail 'Library SONAME differs.'
done
phase=configure
/usr/bin/cmake -S /userspace-source -B /work/build -G Ninja -DCMAKE_MAKE_PROGRAM=/usr/bin/ninja \
    -DN_CC="$cc" -DN_CC_DIR="$frontend" -DN_RUNTIME_DIR="$runtime" -DN_COMPILER_INCLUDE="$runtime/include" \
    -DN_AS=/usr/bin/as -DN_LD=/usr/bin/ld -DN_CPIO=/kernel-build/usr/gen_init_cpio -DN_ZSTD=/usr/bin/zstd \
    -DN_KERNEL_SOURCE=/kernel-source -DN_KERNEL_BUILD=/kernel-build -DN_FONT_SOURCE=/font.ttf \
    -DN_FT_INCLUDE=/usr/include/freetype2 -DN_FT_LIBRARY=/usr/lib/libfreetype.so.6.20.7 \
    -DN_MODULE_FILE=/initial-module.ko.zst -DN_RELEASE=7.3.9-nocturne-r28-c23-i01 > /evidence/configure.log 2>&1 || { cat /evidence/configure.log >&2; fail 'Userspace configuration failed.'; }
cat /evidence/configure.log
/usr/bin/ninja -C /work/build -t commands initial_userspace > /evidence/commands.txt
# Examine the real graph; no native or bootstrap compiler paths may participate.
if grep -nE '/home/|/usr/bin/(gcc|g\+\+)([[:space:]]|$)|/usr/lib/gcc/|(^|[[:space:]"])-std=(gnu[^[:space:]"]*|c2x)([[:space:]"]|$)' /evidence/commands.txt > /evidence/rejected-commands.txt; then fail 'Unexpected compiler, path or language binding.'; else [[ $? == 1 ]] || fail 'Command audit failed.'; fi
[[ ${N_LOAD_LIMIT:-0} =~ ^(0|[1-9][0-9]{0,5})$ ]] || fail 'Invalid load-average limit.'
load_args=()
if (( ${N_LOAD_LIMIT:-0}>0 )); then load_args=(-l "$N_LOAD_LIMIT"); fi
phase=production
/usr/bin/ninja -C /work/build -j "$N_JOBS" "${load_args[@]}" -v initial_userspace 2>&1 | tee /evidence/build.log || { tail -n 100 /evidence/build.log >&2; fail 'Native userspace production failed.'; }
if grep -inE '(^|[[:space:]])(warning:|error:|fatal error:)|^CMake (Warning|Error)' /evidence/configure.log /evidence/build.log > /evidence/diagnostics.txt; then fail 'Unreconciled production diagnostic.'; else [[ $? == 1 ]] || fail 'Diagnostic audit failed.'; fi
phase=artifact-reconciliation
cd /work/build
/usr/bin/ninja -t deps > /evidence/dependencies.txt
/usr/bin/ninja -n initial_userspace > /evidence/no-op.log
grep -Fxq 'ninja: no work to do.' /evidence/no-op.log || fail 'Incremental no-op failed.'
sha256sum -- init nsh version cat initramfs.cpio.zst > /evidence/actual-artifacts.sha256
sha256sum -- console-bitmap.h console-font-generator scripts/unifdef abi-check.o console-font-abi.o nsh-terminal-abi.o nsh-view-abi.o nsh-pipeline-abi.o > /evidence/actual-generated-inputs.sha256
(cd abi-export && find -P . -type f -print0 | sort -z | xargs -0 -r sha256sum --) > /evidence/actual-abi-export.sha256
for program in init nsh version cat; do
    /usr/bin/readelf -W -h -l -d "$program" > "/evidence/$program.elf.txt"
    grep -Eq 'Class:[[:space:]]*ELF64' "/evidence/$program.elf.txt" && grep -Eq 'Machine:[[:space:]]*Advanced Micro Devices X86-64' "/evidence/$program.elf.txt" || fail "Unexpected native executable ABI: $program"
    if grep -Eq '^[[:space:]]+INTERP[[:space:]]|\(NEEDED\)' "/evidence/$program.elf.txt"; then fail "Unexpected native runtime dependency: $program"; fi
done
/usr/lib/ld-linux-x86-64.so.2 --inhibit-cache --list /work/build/console-font-generator > /evidence/font-generator-loader.txt 2>&1 || fail 'Hosted font producer loader unresolved.'
# Exact expected key-independent outputs; the signed module and initramfs are selected at production time.
(cd abi-export && sha256sum --check --strict --quiet /contracts/abi-export.sha256)
cmp -- /contracts/abi-export.sha256 /evidence/actual-abi-export.sha256 || fail 'Exported ABI header membership differs.'
sha256sum --check --strict --quiet /contracts/userspace-products.sha256
cmp -- /contracts/initramfs.list initramfs.list || fail 'Unexpected initial-filesystem membership.'
/usr/bin/bash /contracts/verify-initramfs.sh
phase=module-enabled-native-userspace-produced
printf 'Native userspace and selected signed module packaged; no guest executed.\n'
