#!/bin/bash
set -Eeuo pipefail
umask 077
phase=private-loader-resolution
finish_guest() {
    local rc=$?
    trap - EXIT ERR INT TERM
    printf 'phase\t%s\nexit_status\t%s\n' "$phase" "$rc" > /evidence/namespace-status.tsv
    exit "$rc"
}
trap finish_guest EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'rc=$?; printf "ERROR: private_phase=%s line=%s exit=%s\n" "$phase" "$LINENO" "$rc" >&2; exit "$rc"' ERR
printf '\n=== VERIFY THE PRIVATE PRODUCTION MOUNT CONTRACT ===\n'
# Inspect actual mount options without recording underlying device identities.
awk '$5=="/usr" || $5=="/source" || $5=="/construct.sh" || $5=="/work" || $5=="/evidence" || $5=="/tmp" {print $5 "\t" $6}' /proc/self/mountinfo > /evidence/namespace-mount-options.tsv
awk -F '\t' '
BEGIN {wanted["/usr"]="ro"; wanted["/source"]="ro"; wanted["/construct.sh"]="ro"; wanted["/work"]="rw"; wanted["/evidence"]="rw"; wanted["/tmp"]="rw"}
{split($2,opt,",");if(!($1 in wanted)||seen[$1]++||opt[1]!=wanted[$1])bad=1}
END{for(p in wanted)if(seen[p]!=1)bad=1;exit bad}
' /evidence/namespace-mount-options.tsv || { printf 'STOP: Actual private mount contract differs.\n' >&2; exit 1; }
printf '\n=== RESOLVE THE ACTUAL BOOTSTRAP CONSTRUCTION TOOLS WITH THE PRIVATE LOADER ===\n' 
for selected in /usr/bin/{bash,gcc,g++,as,ld,ar,nm,ranlib,make,bison,flex,m4} /usr/lib/gcc/x86_64-pc-linux-gnu/16/{cc1,cc1plus,collect2}; do
    printf '\n=== %s ===\n' "$selected"
    /usr/lib/ld-linux-x86-64.so.2 --inhibit-cache --list "$selected"
done > /evidence/bootstrap-loader.log 2>&1
if grep -Fq 'not found' /evidence/bootstrap-loader.log; then printf 'STOP: Unresolved private loader result.\n' >&2; exit 1; fi
printf 'Selected bootstrap loader queries completed.\n'
/usr/bin/gcc --version > /evidence/bootstrap-gcc-version.txt
/usr/bin/g++ --version > /evidence/bootstrap-gxx-version.txt
# Use the actual upstream compiler build system for this external input. This is
# not a change to Nocturne's CMake/Ninja build method or implementation language.
cd /work/build
phase=configure
printf '\n=== CONFIGURE GCC FROM VERIFIED SOURCE IN THE PRIVATE ROOT ===\n'
args=(/source/configure --prefix=/opt/nocturne/compiler --enable-languages=c --disable-bootstrap --disable-multilib --disable-nls --with-as=/usr/bin/as --with-ld=/usr/bin/ld)
printf '%q ' "${args[@]}" > /evidence/configure-command.txt; printf '\n' >> /evidence/configure-command.txt
if ! /bin/bash "${args[@]}" > /evidence/configure.log 2>&1; then tail -n 70 /evidence/configure.log >&2; exit 1; fi
for target in all-gcc all-target-libgcc; do
    phase="$target"
    printf '\n=== BUILD EXTERNAL GCC TARGET: %s ===\n' "$target"
    printf '%q ' /usr/bin/make "-j$NOCTURNE_BUILD_JOBS" "$target" >> /evidence/build-commands.txt; printf '\n' >> /evidence/build-commands.txt
    if ! /usr/bin/make "-j$NOCTURNE_BUILD_JOBS" "$target" > "/evidence/$target.log" 2>&1; then tail -n 70 "/evidence/$target.log" >&2; exit 1; fi
    printf 'Completed: %s\n' "$target"
done
for target in install-gcc install-target-libgcc; do
    phase="$target"
    printf '\n=== STAGE EXTERNAL GCC TARGET: %s ===\n' "$target"
    printf '%q ' /usr/bin/make -j1 DESTDIR=/work/stage "$target" >> /evidence/build-commands.txt; printf '\n' >> /evidence/build-commands.txt
    if ! /usr/bin/make -j1 DESTDIR=/work/stage "$target" > "/evidence/$target.log" 2>&1; then tail -n 70 "/evidence/$target.log" >&2; exit 1; fi
    printf 'Completed: %s\n' "$target"
done
phase=compiler-and-libgcc-staged
