#!/usr/bin/env bash
# Operational launcher. No workstation path, package manager, or prior build is required.
set -Eeuo pipefail
umask 077
export LC_ALL=C PATH=/usr/bin:/bin
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
((EUID != 0)) || fail 'Use an unprivileged native account, without sudo.'
bundle=$(realpath -e -- "$(dirname -- "${BASH_SOURCE[0]}")")
readonly bundle
[[ $(uname -m) == x86_64 ]] || fail 'Expected x86-64 Linux.'
for tool in bwrap sha256sum find sort cmp awk xargs stat realpath flock mkdir mktemp grep cp df nproc tail tr cut dirname basename uname; do command -v "$tool" >/dev/null || fail "Missing host launcher utility: $tool"; done
isolator=$(command -v bwrap)
readonly isolator
[[ -x $isolator && ! -u $isolator && ! -g $isolator && $(stat -Lc %u -- "$isolator") == 0 ]] || fail 'Expected non-setuid root-owned Bubblewrap.'
# Count distinct kernel-reported core sibling groups in this process's CPU
# affinity, rather than dividing logical CPUs by a requested encoder count.
# Quotas and memory budgets are applied separately by the caller.
resolve_btf_schedule() {
    local cpu_budget=$1 auto_budget=$2 ordinary_jobs=$3 requested=$4 cores
    if cores=$(awk -v minimum="$cpu_budget" '
        function valid_list(s) { return s ~ /^[0-9]+(-[0-9]+)?(,[0-9]+(-[0-9]+)?)*$/ }
        function contains(s,id,    a,b,n,i,lo,hi) {
            if(!valid_list(s)) return 0
            n=split(s,a,",")
            for(i=1;i<=n;i++) {
                split(a[i],b,"-"); lo=b[1]+0; hi=(index(a[i],"-")?b[2]+0:lo)
                if(hi<lo) return 0
                if(id>=lo&&id<=hi) return 1
            }
            return 0
        }
        $1=="Cpus_allowed_list:" {if(++records!=1||NF!=2) bad=1; affinity=$2}
        END {
            if(bad||records!=1||!valid_list(affinity)) exit 1
            n=split(affinity,ranges,",")
            for(i=1;i<=n;i++) {
                split(ranges[i],r,"-"); first=r[1]+0; last=(index(ranges[i],"-")?r[2]+0:first)
                if(last<first||last>2147483647) exit 1
                for(cpu=first;cpu<=last;cpu++) {
                    if(allowed[cpu]++) exit 1
                    path=sprintf("/sys/devices/system/cpu/cpu%d/topology/core_cpus_list",cpu)
                    if((getline group < path)!=1) {close(path);exit 1}
                    if((getline extra < path)!=0) {close(path);exit 1}
                    if(close(path)!=0||!contains(group,cpu)) exit 1
                    if(!groups[group]++) count++
                    logical++
                }
            }
            if(logical<minimum||count<1||count>logical) exit 1
            printf "%d\n",count
        }' /proc/self/status 2>/dev/null) && [[ $cores =~ ^[1-9][0-9]{0,5}$ ]]; then
        detected_cores=$cores; btf_topology=physical-cores
        btf_recommended=$cores
    else
        # A host that does not expose reliable topology can still use its
        # discovered logical scheduling budget. Report the fallback explicitly.
        detected_cores=0; btf_topology=logical-budget-fallback
        btf_recommended=$cpu_budget
    fi
    ((btf_recommended<=cpu_budget)) || btf_recommended=$cpu_budget
    ((btf_recommended<=auto_budget)) || btf_recommended=$auto_budget
    ((btf_recommended<=ordinary_jobs)) || btf_recommended=$ordinary_jobs
    ((btf_recommended>=1)) || fail 'Insufficient resources for BTF scheduling.'
    btf_jobs=$btf_recommended
    if ((requested>0)); then
        ((requested<=ordinary_jobs)) || fail 'Explicit BTF jobs exceed the actual ordinary Ninja job count.'
        btf_jobs=$requested
    fi
}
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
[[ ${NOCTURNE_STAGE_JOBS:-0} =~ ^(0|[1-9][0-9]{0,5})$ && ${NOCTURNE_STAGE_RAM_KIB:-0} =~ ^(0|[1-9][0-9]{0,11})$ && ${NOCTURNE_LOAD_LIMIT:-0} =~ ^(0|[1-9][0-9]{0,5})$ ]] || fail 'Invalid explicit resource policy.'
mem=$(awk '$1=="MemAvailable:" {print $2;n++} END{exit(n!=1)}' /proc/meminfo); cpus=$(env -u OMP_NUM_THREADS -u OMP_THREAD_LIMIT nproc)
[[ $mem =~ ^[1-9][0-9]{0,11}$ && $cpus =~ ^[1-9][0-9]{0,5}$ ]] || fail 'Cannot establish current resource availability.'
if (( ${NOCTURNE_STAGE_RAM_KIB:-0}>0 && NOCTURNE_STAGE_RAM_KIB<mem )); then mem=$NOCTURNE_STAGE_RAM_KIB; fi
if (( ${NOCTURNE_STAGE_JOBS:-0}>0 && NOCTURNE_STAGE_JOBS<cpus )); then cpus=$NOCTURNE_STAGE_JOBS; fi
((mem>=2097152)) || fail 'Insufficient memory for established unsigned production admission.'
[[ ${NOCTURNE_MANUAL_JOBS:-0} =~ ^(0|[1-9][0-9]{0,5})$ ]] || fail 'Invalid manual job selection.'
auto_jobs=$((mem/1048576)); ((auto_jobs<=cpus)) || auto_jobs=$cpus
((auto_jobs>=1)) || fail 'Insufficient memory.'
jobs=$auto_jobs
if (( ${NOCTURNE_MANUAL_JOBS:-0}>0 )); then
    jobs=$NOCTURNE_MANUAL_JOBS
    if ((jobs>auto_jobs)); then printf 'WARNING: Manual jobs %s exceed current automatic recommendation %s; scheduling estimates are not hard resource limits.\n' "$jobs" "$auto_jobs" >&2; fi
fi
[[ ${NOCTURNE_BTF_LIMIT:-0} =~ ^(0|[1-9][0-9]{0,5})$ ]] || fail 'Invalid explicit BTF job selection.'
resolve_btf_schedule "$cpus" "$auto_jobs" "$jobs" "${NOCTURNE_BTF_LIMIT:-0}"
if [[ $btf_topology == logical-budget-fallback ]]; then printf 'WARNING: Physical core topology unavailable; automatic BTF recommendation uses the logical scheduling budget.\n' >&2; fi
if ((btf_jobs>btf_recommended)); then printf 'WARNING: Explicit BTF jobs %s exceed current automatic recommendation %s; hard resource limits, if selected, still apply.\n' "$btf_jobs" "$btf_recommended" >&2; fi
printf 'parallel_jobs\t%s\nBTF_concurrent_links\t%s\nautomatic_jobs\t%s\nmanual_jobs\t%s\neffective_stage_memory_kib\t%s\nBTF_detected_cores\t%s\nBTF_topology_policy\t%s\nBTF_automatic_recommendation\t%s\nBTF_manual_jobs\t%s\n' "$jobs" "$btf_jobs" "$auto_jobs" "${NOCTURNE_MANUAL_JOBS:-0}" "$mem" "$detected_cores" "$btf_topology" "$btf_recommended" "${NOCTURNE_BTF_LIMIT:-0}" | tee "$run/evidence/resources.tsv"
common=("$isolator" --unshare-all --unshare-user --unshare-net --disable-userns --cap-drop ALL --die-with-parent --new-session --clearenv
    --ro-bind "$bundle/root/usr" /usr --symlink usr/bin /bin --symlink usr/lib /lib --symlink usr/lib /lib64
    --dir /opt --dir /opt/nocturne --ro-bind "$bundle/root/opt/nocturne/compiler" /opt/nocturne/compiler --ro-bind "$bundle/root/etc" /etc
    --ro-bind "$bundle/recipe" /recipe --ro-bind "$bundle/finalization" /trust-verifier --ro-bind "$bundle/production-driver.sh" /produce.sh --ro-bind "$bundle/trust/kernel-signing-public.pem" /public-module-certificate.pem
    --bind "$run/evidence" /evidence --dir /var --symlink ../tmp /var/tmp --proc /proc --dev /dev
    --setenv PATH /opt/nocturne/compiler/bin:/usr/bin:/bin --setenv HOME /work/home --setenv TMPDIR /tmp --setenv LC_ALL C --setenv TZ UTC --setenv N_JOBS "$jobs" --setenv N_BTF_JOBS "$btf_jobs" --setenv N_LOAD_LIMIT "${NOCTURNE_LOAD_LIMIT:-0}")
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
