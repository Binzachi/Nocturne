#!/usr/bin/env bash
# Operational finalization, using the established CMake/Ninja module recipe.
set -Eeuo pipefail
umask 077
export LC_ALL=C PATH=/usr/bin:/bin
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
[[ $# == 4 && $1 == --authorize-signed-production ]] || fail 'Usage: finalize-signed.sh --authorize-signed-production CLEAN_UNSIGNED_RUN EXISTING_MATCHING_KEY NEW_OUTPUT'
((EUID != 0)) || fail 'Use an unprivileged native account, without sudo.'
bundle=$(realpath -e -- "$(dirname -- "${BASH_SOURCE[0]}")")
readonly bundle
unsigned_run=$(realpath -e -- "$2")
readonly unsigned_run
readonly unsigned="$unsigned_run/work/build"
key=$(realpath -e -- "$3")
readonly key
[[ -f $3 && ! -L $3 && -O $key && $(stat -c %a -- "$key") == 600 && $key != "$bundle/"* && $key != "$unsigned_run/"* ]] || fail 'Unexpected key ownership, path or mode.'
[[ $4 == /* ]] || fail 'Use an absolute output path.'
parent=$(realpath -e -- "$(dirname -- "$4")"); leaf=$(basename -- "$4")
[[ $leaf =~ ^[A-Za-z0-9_.+-]+$ && $leaf != . && $leaf != .. ]] || fail 'Invalid output name.'
readonly run="$parent/$leaf"
[[ -O $parent && ! -e $run && ! -L $run && $run != "$bundle" && $run != "$bundle/"* && $run != "$unsigned_run" && $run != "$unsigned_run/"* ]] || fail 'Expected a separate new output directory.'
# Verify the package without mounting it wholesale and require the completed fresh unsigned receipt.
(cd -- "$bundle" && sha256sum --check --strict --quiet meta/files.sha256 && find -P . -path './meta/files.sha256' -prune -o -path './meta/layout.tsv' -prune -o -printf '%y\t%m\t%p\t%l\n' | sort | cmp -- - meta/layout.tsv) || fail 'Bundle changed.'
# This manifest is inside the verified distribution and binds the selected public input.
mapfile -t selected_trust < "$bundle/meta/selected-trust.tsv"
[[ ${#selected_trust[@]} == 2 && ${selected_trust[0]} =~ ^[0-9a-f]{64}$ && ${selected_trust[1]} =~ ^[0-9a-f]{64}$ ]] || fail 'Invalid selected trust contract.'
readonly pem_hash=${selected_trust[0]} der_hash=${selected_trust[1]}
printf '%s  %s\n' "$pem_hash" "$bundle/trust/kernel-signing-public.pem" | sha256sum --check --strict --quiet
cmp -- "$bundle/meta/selected-trust.tsv" "$unsigned_run/evidence/selected-trust.tsv" || fail 'Unsigned trust contract differs.'
grep -Fxq $'phase\tclean-unsigned-production-complete' "$unsigned_run/evidence/launcher-status.tsv" && grep -Fxq $'exit_status\t0' "$unsigned_run/evidence/launcher-status.tsv" || fail 'Unsigned production receipt incomplete.'
(cd -- "$unsigned" && sha256sum --check --strict --quiet "$unsigned_run/evidence/modules.sha256" "$unsigned_run/evidence/metadata-objects.sha256" "$unsigned_run/evidence/kernel-products.sha256") || fail 'Unsigned production contents differ.'
(cd -- "$unsigned" && find -P . -type f -name '*.ko' -printf '%P\n' | sort | cmp -- - "$bundle/finalization/modules.txt") || fail 'Unsigned module membership differs.'
[[ ! -e "$unsigned/certs/signing_key.pem" ]] || fail 'Unexpected key in unsigned build.'
isolator=$(command -v bwrap)
readonly isolator
[[ -x $isolator && ! -u $isolator && ! -g $isolator && $(stat -Lc %u -- "$isolator") == 0 ]] || fail 'Expected non-setuid root-owned Bubblewrap.'
readonly release=7.3.9-nocturne-r28-c23-i01
available=$(df -B1 --output=avail "$parent" | tail -n1 | tr -d ' '); [[ $available =~ ^[0-9]+$ ]] && ((available>=12*1024*1024*1024)) || fail 'Insufficient finalization storage headroom.'
mkdir -m 700 -- "$run" "$run/evidence" "$run/work" "$run/work/tmp" "$run/work/home" "$run/work/empty-depmod.d" "$run/work/finalization" "$run/work/payload"
readonly evidence="$run/evidence" work="$run/work" payload="$run/work/payload" module_root="$run/work/payload/lib/modules/$release"
mkdir -p -- "$payload/boot" "$payload/development" "$payload/trust" "$module_root/kernel"
cp --reflink=auto -- "$unsigned/arch/x86/boot/bzImage" "$payload/boot/vmlinuz-$release"
cp --reflink=auto -- "$unsigned/.config" "$payload/boot/config-$release"
cp --reflink=auto -- "$unsigned/System.map" "$payload/boot/System.map-$release"
cp --reflink=auto -- "$unsigned/vmlinux" "$payload/development/vmlinux"
cp --reflink=auto -- "$unsigned/Module.symvers" "$payload/development/Module.symvers"
cp -- "$bundle/trust/kernel-signing-public.pem" "$payload/trust/kernel-signing-public.pem"
cp -- "$unsigned/modules.builtin" "$unsigned/modules.builtin.modinfo" "$module_root/"
sed 's:^\(.*\)\.o$:kernel/\1.ko:' "$unsigned/modules.order" > "$module_root/modules.order"
sed 's:^:kernel/:;s:$:.zst:' "$bundle/finalization/modules.txt" > "$evidence/expected-staged-modules.txt"
[[ ${NOCTURNE_STAGE_JOBS:-0} =~ ^(0|[1-9][0-9]{0,5})$ && ${NOCTURNE_STAGE_RAM_KIB:-0} =~ ^(0|[1-9][0-9]{0,11})$ && ${NOCTURNE_LOAD_LIMIT:-0} =~ ^(0|[1-9][0-9]{0,5})$ ]] || fail 'Invalid explicit resource policy.'
mem=$(awk '$1=="MemAvailable:" {print $2;n++} END{exit(n!=1)}' /proc/meminfo); cpus=$(env -u OMP_NUM_THREADS -u OMP_THREAD_LIMIT nproc)
[[ $mem =~ ^[1-9][0-9]{0,11}$ && $cpus =~ ^[1-9][0-9]{0,5}$ ]] || fail 'Cannot establish current resource availability.'
if (( ${NOCTURNE_STAGE_RAM_KIB:-0}>0 && NOCTURNE_STAGE_RAM_KIB<mem )); then mem=$NOCTURNE_STAGE_RAM_KIB; fi
if (( ${NOCTURNE_STAGE_JOBS:-0}>0 && NOCTURNE_STAGE_JOBS<cpus )); then cpus=$NOCTURNE_STAGE_JOBS; fi
[[ ${NOCTURNE_MANUAL_JOBS:-0} =~ ^(0|[1-9][0-9]{0,5})$ ]] || fail 'Invalid manual job selection.'
auto_jobs=$((mem/1048576)); ((auto_jobs<=cpus)) || auto_jobs=$cpus
((auto_jobs>=1)) || fail 'Insufficient memory.'
jobs=$auto_jobs
if (( ${NOCTURNE_MANUAL_JOBS:-0}>0 )); then
    jobs=$NOCTURNE_MANUAL_JOBS
    if ((jobs>auto_jobs)); then printf 'WARNING: Manual jobs %s exceed current automatic recommendation %s; scheduling estimates are not hard resource limits.\n' "$jobs" "$auto_jobs" >&2; fi
fi
printf 'parallel_jobs\t%s\nautomatic_jobs\t%s\nmanual_jobs\t%s\neffective_stage_memory_kib\t%s\n' "$jobs" "$auto_jobs" "${NOCTURNE_MANUAL_JOBS:-0}" "$mem" | tee "$evidence/resources.tsv"
common=("$isolator" --unshare-all --unshare-user --unshare-net --disable-userns --cap-drop ALL --die-with-parent --new-session --clearenv
    --ro-bind "$bundle/root/usr" /usr --symlink usr/bin /bin --symlink usr/lib /lib --symlink usr/lib /lib64 --ro-bind "$bundle/root/etc" /etc
    --ro-bind "$bundle/finalization" /recipe --ro-bind "$bundle/finalization-driver.sh" /finalize.sh --ro-bind "$unsigned" /unsigned --ro-bind "$bundle/trust/kernel-signing-public.pem" /public-module-certificate.pem
    --bind "$work" /work --bind "$evidence" /evidence --bind "$work/tmp" /tmp --dir /var --symlink ../tmp /var/tmp --proc /proc --dev /dev
    --setenv PATH /usr/bin:/bin --setenv HOME /work/home --setenv TMPDIR /tmp --setenv LC_ALL C --setenv TZ UTC --setenv N_JOBS "$jobs" --setenv N_LOAD_LIMIT "${NOCTURNE_LOAD_LIMIT:-0}" --chdir /work)
phase=sign
trap 'rc=$?; printf "phase\t%s\nexit_status\t%s\n" "$phase" "$rc" > "$evidence/launcher-status.tsv"; exit "$rc"' EXIT
"${common[@]}" --ro-bind "$key" /signing-key.pem -- /bin/bash /finalize.sh sign "$pem_hash" "$der_hash"
phase=index
"${common[@]}" -- /bin/bash /finalize.sh index "$pem_hash" "$der_hash"
{ sed "s:^:lib/modules/$release/:" "$evidence/expected-staged-modules.txt"; printf '%s\n' "boot/vmlinuz-$release" "boot/config-$release" "boot/System.map-$release" development/vmlinux development/Module.symvers trust/kernel-signing-public.pem; for f in modules.alias modules.alias.bin modules.builtin modules.builtin.alias.bin modules.builtin.bin modules.builtin.modinfo modules.dep modules.dep.bin modules.devname modules.order modules.softdep modules.symbols modules.symbols.bin modules.weakdep; do printf 'lib/modules/%s/%s\n' "$release" "$f"; done; } | sort > "$evidence/expected-payload-files.txt"
(cd -- "$payload" && find -P . -type f -printf '%P\n' | sort | cmp -- - "$evidence/expected-payload-files.txt" && [[ -z $(find -P . ! -type f ! -type d -print -quit) ]] && find -P . -type f -print0 | sort -z | xargs -0 -r sha256sum -- > "$run/SHA256SUMS" && sha256sum --check --strict --quiet "$run/SHA256SUMS") || fail 'Final payload membership or identity differs.'
(cd -- "$unsigned" && sha256sum --check --strict --quiet "$unsigned_run/evidence/modules.sha256" "$unsigned_run/evidence/metadata-objects.sha256" "$unsigned_run/evidence/kernel-products.sha256") || fail 'Unsigned artifacts changed.'
(cd -- "$bundle" && sha256sum --check --strict --quiet meta/files.sha256 && find -P . -path './meta/files.sha256' -prune -o -path './meta/layout.tsv' -prune -o -printf '%y\t%m\t%p\t%l\n' | sort | cmp -- - meta/layout.tsv) || fail 'Bundle changed.'
phase=signed-production-complete
printf 'Retained signed payload: %s\n' "$payload"
