#!/usr/bin/env bash
# Operational launcher. No workstation path, package manager, or prior build is required.
set -Eeuo pipefail
umask 077
export LC_ALL=C PATH=/usr/bin:/bin
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
((EUID != 0)) || fail 'Use an unprivileged native account, without sudo.'
readonly bundle=$(realpath -e -- "$(dirname -- "${BASH_SOURCE[0]}")")
[[ $(uname -m) == x86_64 ]] || fail 'Expected x86-64 Linux.'
for tool in bwrap sha256sum find sort cmp awk xargs stat realpath flock mkdir mktemp grep cp df nproc tail tr cut dirname basename uname; do command -v "$tool" >/dev/null || fail "Missing host launcher utility: $tool"; done
readonly isolator=$(command -v bwrap)
[[ -x $isolator && ! -u $isolator && ! -g $isolator && $(stat -Lc %u -- "$isolator") == 0 ]] || fail 'Expected non-setuid root-owned Bubblewrap.'
verify_bundle() {
    (cd -- "$bundle" && sha256sum --check --strict --quiet meta/files.sha256 && find -P . -path './meta/files.sha256' -prune -o -path './meta/layout.tsv' -prune -o -type f -print | sort | cmp -- - <(cut -c67- meta/files.sha256 | sort) && find -P . -path './meta/files.sha256' -prune -o -path './meta/layout.tsv' -prune -o -printf '%y\t%m\t%p\t%l\n' | sort | cmp -- - meta/layout.tsv) || fail 'Distribution content or topology differs.'
    [[ -z $(find -P "$bundle" ! -type f ! -type d ! -type l -print -quit) && -z $(find -P "$bundle" \( -type f -o -type d \) \( -perm /6000 -o ! -uid "$EUID" \) -print -quit) ]] || fail 'Unexpected distribution member type or ownership.'
    [[ "$bundle/root/opt/nocturne/compiler/bin/xgcc" -ef "$bundle/root/opt/nocturne/compiler/bin/gcc" ]] || fail 'Missing verified driver hardlink.'
}
[[ $# == 2 && $1 == --verify-only || $# == 3 && $1 == --authorize-clean-unsigned-production ]] || fail 'Usage: produce-unsigned.sh --verify-only NEW_OUTPUT or --authorize-clean-unsigned-production PRISTINE_LINUX_TREE NEW_OUTPUT'
mode=$1; output=${!#}
[[ $output == /* ]] || fail 'Use an absolute output path.'
parent=$(realpath -e -- "$(dirname -- "$output")"); leaf=$(basename -- "$output")
[[ $leaf != . && $leaf != .. && $leaf =~ ^[A-Za-z0-9_.+-]+$ ]] || fail 'Invalid output directory name.'
readonly run="$parent/$leaf"
[[ -d $parent && -O $parent && ! -e $run && ! -L $run && $run != "$bundle" && $run != "$bundle/"* && $bundle != "$run/"* ]] || fail 'Output must be a new separate owner-controlled directory.'
if [[ $mode != --verify-only ]]; then
    pristine=$(realpath -e -- "$2"); readonly pristine
    [[ -d $pristine && $pristine != "$bundle" && $pristine != "$bundle/"* && $bundle != "$pristine/"* && $run != "$pristine" && $run != "$pristine/"* && $pristine != "$run/"* ]] || fail 'Pristine source must be separate from the distribution and output.'
    [[ $(stat -c %d -- "$pristine") == $(stat -c %d -- "$parent") ]] || fail 'Established source producer requires same-filesystem reflinks.'
    available=$(df -B1 --output=avail "$parent" | tail -n1 | tr -d ' '); ((available>=30*1024*1024*1024)) || fail 'Insufficient build storage headroom.'
fi
verify_bundle
# This manifest is inside the verified distribution and binds the selected public input.
mapfile -t selected_trust < "$bundle/meta/selected-trust.tsv"
[[ ${#selected_trust[@]} == 2 && ${selected_trust[0]} =~ ^[0-9a-f]{64}$ && ${selected_trust[1]} =~ ^[0-9a-f]{64}$ ]] || fail 'Invalid selected trust contract.'
readonly pem_hash=${selected_trust[0]} der_hash=${selected_trust[1]}
printf '%s  %s\n' "$pem_hash" "$bundle/trust/kernel-signing-public.pem" | sha256sum --check --strict --quiet
mkdir -m 700 -- "$run" "$run/evidence" "$run/work" "$run/work/tmp" "$run/work/home" "$run/work/build"
exec {lock}<"$run"; flock -n "$lock" || fail 'Operation locked.'
mem=$(awk '/^MemAvailable:/ {print $2}' /proc/meminfo); cpus=$(nproc)
jobs=$((mem/2097152)); ((jobs>11)) && jobs=11; ((jobs>cpus)) && jobs=$cpus; ((jobs>=1)) || fail 'Insufficient memory.'
btf_jobs=1; if ((cpus>=22 && mem>=16777216 && jobs>=2)); then btf_jobs=2; fi
printf 'parallel_jobs\t%s\nBTF_concurrent_links\t%s\n' "$jobs" "$btf_jobs" > "$run/evidence/resources.tsv"
common=("$isolator" --unshare-all --unshare-user --unshare-net --disable-userns --cap-drop ALL --die-with-parent --new-session --clearenv
    --ro-bind "$bundle/root/usr" /usr --symlink usr/bin /bin --symlink usr/lib /lib --symlink usr/lib /lib64
    --dir /opt --dir /opt/nocturne --ro-bind "$bundle/root/opt/nocturne/compiler" /opt/nocturne/compiler --ro-bind "$bundle/root/etc" /etc
    --ro-bind "$bundle/recipe" /recipe --ro-bind "$bundle/finalization" /trust-verifier --ro-bind "$bundle/production-driver.sh" /produce.sh --ro-bind "$bundle/trust/kernel-signing-public.pem" /public-module-certificate.pem
    --bind "$run/evidence" /evidence --dir /var --symlink ../tmp /var/tmp --proc /proc --dev /dev
    --setenv PATH /opt/nocturne/compiler/bin:/usr/bin:/bin --setenv HOME /work/home --setenv TMPDIR /tmp --setenv LC_ALL C --setenv TZ UTC --setenv N_JOBS "$jobs" --setenv N_BTF_JOBS "$btf_jobs")
phase=verify
trap 'rc=$?; printf "phase\t%s\nexit_status\t%s\n" "$phase" "$rc" > "$run/evidence/launcher-status.tsv"; exit "$rc"' EXIT
if [[ $mode == --verify-only ]]; then
    "${common[@]}" --bind "$run/work" /work --bind "$run/work/tmp" /tmp --chdir /work -- /bin/bash /produce.sh verify "$pem_hash" "$der_hash"
    verify_bundle
    phase=relocated-tools-verified
    exit 0
fi
phase=source
mkdir -m 700 -- "$run/source-work" "$run/source-work/tmp" "$run/source-work/home"
"${common[@]}" --ro-bind "$pristine" /upstream --bind "$run/source-work" /work --bind "$run/source-work/tmp" /tmp --chdir /work -- /bin/bash /produce.sh source "$pem_hash" "$der_hash"
phase=build
"${common[@]}" --ro-bind "$run/source-work/inputs" /inputs --bind "$run/work" /work --bind "$run/work/tmp" /tmp --chdir /work -- /bin/bash /produce.sh build "$pem_hash" "$der_hash"
cmp -- "$run/evidence/actual-modules.txt" "$bundle/finalization/modules.txt" || fail 'Produced module paths differ from recipe.'
verify_bundle
cp -- "$bundle/meta/selected-trust.tsv" "$run/evidence/selected-trust.tsv"
phase=clean-unsigned-production-complete
printf 'Retained fresh unsigned build: %s/work/build\n' "$run"
