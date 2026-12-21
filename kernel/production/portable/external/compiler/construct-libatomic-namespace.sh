#!/bin/bash
set -Eeuo pipefail
umask 077
phase=mount-contract
finish_guest() { local rc=$?; trap - EXIT ERR INT TERM; printf 'phase\t%s\nexit_status\t%s\n' "$phase" "$rc" > /evidence/namespace-status.tsv; exit "$rc"; }
trap finish_guest EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'rc=$?; printf "ERROR: private_phase=%s line=%s exit=%s\n" "$phase" "$LINENO" "$rc" >&2; exit "$rc"' ERR
awk '$5=="/usr" || $5=="/source" || $5=="/construct.sh" || $5=="/work" || $5=="/work/build" || $5=="/evidence" || $5=="/tmp" {print $5 "\t" $6}' /proc/self/mountinfo > /evidence/namespace-mount-options.tsv
awk -F '\t' 'BEGIN{w["/usr"]="ro";w["/source"]="ro";w["/construct.sh"]="ro";w["/work"]="rw";w["/work/build"]="rw";w["/evidence"]="rw";w["/tmp"]="rw"}{split($2,o,",");if(!($1 in w)||s[$1]++||o[1]!=w[$1])b=1}END{for(p in w)if(s[p]!=1)b=1;exit b}' /evidence/namespace-mount-options.tsv
cd /work/build
for target in all-target-libatomic install-target-libatomic; do
    phase=$target
    printf '\n=== INCREMENTAL EXTERNAL GCC TARGET: %s ===\n' "$target"
    args=(/usr/bin/make "-j$NOCTURNE_BUILD_JOBS" "$target")
    if [[ $target == install-target-libatomic ]]; then args=(/usr/bin/make -j1 DESTDIR=/work/atomic-stage "$target"); fi
    printf '%q ' "${args[@]}" >> /evidence/build-commands.txt; printf '\n' >> /evidence/build-commands.txt
    if ! "${args[@]}" > "/evidence/$target.log" 2>&1; then tail -n 100 "/evidence/$target.log" >&2; exit 1; fi
    printf 'Completed: %s\n' "$target"
done
phase=matching-libatomic-staged
