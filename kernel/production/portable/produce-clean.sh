#!/usr/bin/env bash
# Acquired portable production interface. The historical raw-input producer is
# preserved at signed checkpoint 355bc29799e75abaf28c5f7d242d001a0a1d1069.
# No toolchain construction, VM launch, host installation, trust-store update,
# package acquisition or Git operation.
set -Eeuo pipefail
umask 077
export LC_ALL=C PATH=/usr/bin:/bin TZ=UTC
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
((EUID != 0)) || fail 'Use an unprivileged native account, without sudo.'
[[ $(uname -m) == x86_64 && $(uname -s) == Linux ]] || fail 'Expected compatible Linux x86-64 build host.'
script_dir=$(dirname -- "${BASH_SOURCE[0]}")
portable=$(realpath -e -- "$script_dir")
source=$(realpath -e -- "$portable/../../..")
readonly portable source contracts="$portable/contracts"
# The extended archive carries the byte-identical qualified kernel-production
# root plus the established userspace and optical-production supplements.
readonly archive_hash=25e066c28c41355ba46fe53579a10e82be4ff0c7af26914502cec01bf170645f
readonly files_hash=e57021b220f1bd48953eff87330358f0adf420cc8b208a71ab9c25e6e2227ab6
readonly layout_hash=e70a602658b60ae276b9de947fb162d31e2195b3d53c62df4170e36efcd8e039
# Exact permitted operational recipe changes. Root files never change.
recipe_changes=$(cat <<'RECIPE_CHANGES'
produce-unsigned.sh	0a7a0e64eb15feb9fe6dbb6b324ef2332ae51dc539564afc62e8b6fc1645698b	567020b72bc30826e8aa462ba9be9103a7ad82c88087deb759db511bee9fe983
finalize-signed.sh	c9b1f98f42a1e081fe9f64e79a24c1eee75516ff3d4f185cbd59c9b509584497	863c961ab616225ae8d253010a1fe4b186ae75b6ad44f7103a6f710ff6094a2a
production-driver.sh	6ad0ca2820b06cd1730d70f6340ea02cd15778674738c612fde85b52604f766d	808525b477cde110a966de6968a064cbc9fe78a27a729d9c17bb0700493fbae3
finalization-driver.sh	16210a54798dcb1fd7b164cde23b03a9a0a9bd1e5b40c8188046c7185710a6f8	4b3fb78e037f2eb822779a2e708c4adc7f6bf63437bf23e10e9cca673cf4bed6
RECIPE_CHANGES
)
readonly recipe_changes
readonly old_trust=028223ac9b52db020787c60348c8057d0e73bb35ad2869b47473693757427690
readonly old_pem=6fe9a99f1fd518da7e61f16442d763d11926586097ad1472015d27c96b01ae10
canonical_dir() {
    local resolved
    [[ $1 == /* && -d $1 && ! -L $1 && -O $1 ]] || return 1
    resolved=$(realpath -e -- "$1") || return 1
    [[ $resolved == "$1" ]]
}
canonical_file() {
    local resolved
    [[ $1 == /* && -f $1 && ! -L $1 ]] || return 1
    resolved=$(realpath -e -- "$1") || return 1
    [[ $resolved == "$1" ]]
}
disjoint() {
    [[ $1 != "$2" && $1 != "$2/"* && $2 != "$1/"* ]]
}
verify_original_metadata() {
    local p
    for p in "$run/delivery" "$dist" "$dist/meta" "$run/supplements" "$run/supplements/inputs"; do canonical_dir "$p" || fail "Unexpected delivery directory: $p"; done
    for p in "$dist/meta/files.sha256" "$dist/meta/layout.tsv" "$run/supplements/inputs/Shell_Full.efi"; do canonical_file "$p" || fail "Unexpected delivery file: $p"; done
    printf '%s  %s\n' "$files_hash" "$dist/meta/files.sha256" \
        "$layout_hash" "$dist/meta/layout.tsv" \
        f6f0b79435470243b6b3d2aab10f0e7c0d56d37c71906787e785163a6b7e6728 "$run/supplements/inputs/Shell_Full.efi" |
        sha256sum --check --strict --quiet
}
verify_original_delivery() {
    local unexpected
    verify_original_metadata
    # Delivery metadata belongs to the pinned archive, but is not a build input.
    unexpected=$(find -P "$run/delivery" ! -type f ! -type d -print -quit)
    [[ -z $unexpected ]] || fail 'Unexpected delivery metadata type.'
    unexpected=$(find -P "$run/delivery" \( -perm /6000 -o ! -uid "$EUID" \) -print -quit)
    [[ -z $unexpected ]] || fail 'Unexpected delivery metadata ownership or set-ID permissions.'
    unexpected=$(find -P "$run/supplements" -mindepth 1 -printf '%y\t%P\n' | sort)
    [[ $unexpected == $'d\tinputs\nf\tinputs/Shell_Full.efi' ]] || fail 'Unexpected supplemental input membership.'
    (cd -- "$dist" && find -P . -path './meta/files.sha256' -prune -o -path './meta/layout.tsv' -prune -o -type f -print | sort) > "$run/tmp/distribution-paths"
    cut -c67- "$dist/meta/files.sha256" | sort > "$run/tmp/distribution-expected-paths"
    cmp -- "$run/tmp/distribution-paths" "$run/tmp/distribution-expected-paths"
    (cd -- "$dist" && find -P . -path './meta/files.sha256' -prune -o -path './meta/layout.tsv' -prune -o -printf '%y\t%m\t%p\t%l\n' | sort) > "$run/tmp/distribution-layout"
    cmp -- "$run/tmp/distribution-layout" "$dist/meta/layout.tsv"
    unexpected=$(find -P "$dist" ! -type f ! -type d ! -type l -print -quit)
    [[ -z $unexpected ]] || fail 'Unexpected distribution member type.'
    unexpected=$(find -P "$dist" \( -type f -o -type d \) \( -perm /6000 -o ! -uid "$EUID" \) -print -quit)
    [[ -z $unexpected ]] || fail 'Unexpected distribution ownership or set-ID permissions.'
    (cd -- "$dist" && sha256sum --check --strict --quiet meta/files.sha256)
    # The complete established root hardlink contract, from prepare-supplements.sh.
    (cd -- "$dist/root" && find -P . -type f -printf '%i\t%n\t%P\n' | sort -t $'\t' -k3,3) |
        awk -F '\t' 'BEGIN{OFS="\t"} NF!=3||seen[$3]++||$2!~/^[0-9]+$/{bad=1;next}{if(!($1 in first))first[$1]=$3;if(($1 in links)&&links[$1]!=$2)bad=1;links[$1]=$2;count[$1]++;print $3,first[$1],$2}END{for(i in count)if(count[i]!=links[i])bad=1;exit bad}' > "$run/tmp/root-groups.tsv"
    printf '%s  %s\n' e0d393d46514ec5026abf572f5f700a25eb14d1bfbfa4502b1ec3211a8b09757 "$run/tmp/root-groups.tsv" | sha256sum --check --strict --quiet
    rm -- "$run/tmp/distribution-paths" "$run/tmp/distribution-expected-paths" "$run/tmp/distribution-layout" "$run/tmp/root-groups.tsv"
}
[[ $# == 3 && $1 == --prepare-portable-distribution || $# == 9 && $1 == --authorize-portable-integrated-production && $2 == --authorize-module-signing ]] ||
    fail 'Usage: produce-clean.sh --prepare-portable-distribution PRODUCTION_ARCHIVE NEW_OUTPUT OR --authorize-portable-integrated-production --authorize-module-signing SOURCE_MANIFEST PRISTINE_LINUX_TREE PUBLIC_PEM PEM_SHA256 DER_SHA256 PRIVATE_KEY PREPARED_OUTPUT'
readonly mode=$1 run=${!#}
readonly evidence="$run/evidence" dist="$run/distribution"
[[ $run == /* && $run != */ && ${run##*/} =~ ^[A-Za-z0-9_.+-]+$ && ${run##*/} != . && ${run##*/} != .. ]] || fail 'Expected absolute operation directory.'
canonical_dir "${run%/*}" || fail 'Unexpected output parent.'
canonical_dir "$source" || fail 'Unexpected source directory.'
disjoint "$run" "$source" || fail 'Output overlaps source.'
if [[ $mode == --prepare-portable-distribution ]]; then
    readonly archive=$2
    canonical_file "$archive" || fail 'Unexpected production archive.'
    disjoint "$run" "$archive" || fail 'Output overlaps archive.'
    [[ ! -e $run && ! -L $run ]] || fail 'Expected a new acquisition directory.'
    for tool in stat realpath sha256sum tar zstd mkdir flock find sort cmp awk cut rm; do command -v "$tool" >/dev/null || fail "Missing host acquisition tool: $tool"; done
    printf '%s  %s\n' "$archive_hash" "$archive" | sha256sum --check --strict --quiet
    mkdir -m 700 -- "$run" "$evidence" "$run/tmp"
    export TMPDIR="$run/tmp"
    exec {lock}<"$run"; flock -n "$lock" || fail 'Acquisition output locked.'
    phase=archive-extraction
    trap 'rc=$?; printf "phase\t%s\nexit_status\t%s\narchive_sha256\t%s\ncompilation\tnot-executed\nsigning\tnot-executed\n" "$phase" "$rc" "$archive_hash" > "$evidence/acquisition-status.tsv"; printf "Retained operation: %s\n" "$run"; exit "$rc"' EXIT
    trap 'exit 130' INT; trap 'exit 143' TERM
    tar --zstd --extract --file "$archive" --directory "$run" --no-same-owner --same-permissions --keep-old-files --no-acls --no-xattrs --no-selinux
    actual=$(find -P "$run" -mindepth 1 -maxdepth 1 -printf '%y\t%f\n' | sort)
    [[ $actual == $'d\tdelivery\nd\tdistribution\nd\tevidence\nd\tsupplements\nd\ttmp' ]] || fail 'Unexpected acquisition output membership.'
    phase=delivery-integrity
    verify_original_delivery
    phase=portable-distribution-prepared
    printf 'Acquired distribution: %s\nActual production requires separate authorization.\n' "$dist"
    exit 0
fi
# Production continues the same operation-owned extraction, not a second copy.
readonly manifest=$3 pristine=$4 pem=$5 pem_hash=$6 der_hash=$7 key=$8
readonly media_work=${NOCTURNE_MEDIA_WORK:-$run/media-work}
for tool in bash bwrap stat realpath sha256sum find sort cmp awk sed grep wc mktemp mkdir cp mv chmod flock df nproc tail cut tr ln dd uname rm; do command -v "$tool" >/dev/null || fail "Missing host production tool: $tool"; done
for p in "$run" "$evidence" "$run/tmp" "$dist" "$pristine"; do canonical_dir "$p" || fail "Unexpected directory: $p"; done
for p in "$run" "$evidence" "$run/tmp"; do
    permissions=$(stat -c %a -- "$p")
    [[ $permissions == 700 ]] || fail "Expected private operation directory: $p"
done
for p in "$manifest" "$pem" "$key"; do canonical_file "$p" || fail "Unexpected input file: $p"; done
for p in "$manifest" "$pristine" "$pem" "$key"; do disjoint "$run" "$p" || fail 'Production output overlaps an input.'; done
for p in "$manifest" "$pem" "$key"; do disjoint "$source" "$p" && disjoint "$pristine" "$p" || fail 'Expected external manifest and trust inputs.'; done
disjoint "$source" "$pristine" || fail 'Pristine and repository sources overlap.'
[[ $media_work == /* && ${media_work##*/} == media-work && ! -e $media_work && ! -L $media_work ]] || fail 'Expected a new optical output location.'
canonical_dir "${media_work%/*}" || fail 'Unexpected optical output parent.'
if [[ $media_work != "$run/media-work" ]]; then
    for p in "$run" "$source" "$manifest" "$pristine" "$pem" "$key"; do disjoint "$media_work" "$p" || fail 'Optical output overlaps another input or production directory.'; done
    [[ $(stat -c %a -- "${media_work%/*}") == 700 ]] || fail 'Expected private optical output parent.'
fi
[[ $pem != "$key" && ! $pem -ef $key && -O $key && $pem_hash =~ ^[0-9a-f]{64}$ && $der_hash =~ ^[0-9a-f]{64}$ ]] || fail 'Explicit independent public certificate and private key required.'
key_mode=$(stat -c '%a:%h' -- "$key")
[[ $key_mode == 600:1 ]] || fail 'Key must be a separate owner-controlled 0600 single-link file.'
pristine_device=$(stat -c %d -- "$pristine")
run_device=$(stat -c %d -- "$run")
[[ $pristine_device == "$run_device" ]] || fail 'Pristine Linux and output must support established same-filesystem source reflinks.'
isolator=$(command -v bwrap)
readonly isolator
isolator_owner=$(stat -Lc %u -- "$isolator")
[[ -x $isolator && ! -u $isolator && ! -g $isolator && $isolator_owner == 0 ]] || fail 'Expected non-setuid root-owned Bubblewrap.'
exec {lock}<"$run"; flock -n "$lock" || fail 'Production output locked.'
actual=$(find -P "$run" -mindepth 1 -maxdepth 1 -printf '%y\t%f\n' | sort)
[[ $actual == $'d\tdelivery\nd\tdistribution\nd\tevidence\nd\tsupplements\nd\ttmp' ]] || fail 'Expected a prepared distribution without previous production outputs.'
actual=$(find -P "$evidence" -mindepth 1 -maxdepth 1 -printf '%y\t%f\n')
[[ $actual == $'f\tacquisition-status.tsv' ]] || fail 'Unexpected acquisition evidence membership.'
actual=$(find -P "$run/tmp" -mindepth 1 -print -quit)
[[ -z $actual ]] || fail 'Unexpected retained temporary resources.'
grep -Fxq $'phase\tportable-distribution-prepared' "$evidence/acquisition-status.tsv"
grep -Fxq $'exit_status\t0' "$evidence/acquisition-status.tsv"
grep -Fxq $'archive_sha256\t'"$archive_hash" "$evidence/acquisition-status.tsv"
export TMPDIR="$run/tmp"
phase=preflight
trap 'rc=$?; printf "phase\t%s\nexit_status\t%s\nVM_execution\tnot-executed\nformal_acceptance\tnot-established\n" "$phase" "$rc" > "$evidence/integrated-status.tsv"; printf "Retained operation: %s\n" "$run"; exit "$rc"' EXIT
trap 'exit 130' INT; trap 'exit 143' TERM
# Verify the exact independently authenticated production-input snapshot. The
# browsable maintained source tree is not copied: the established source stage
# independently produces it from the verified pristine upstream tree.
verify_source() {
    local unexpected
    [[ ! -e "$source/.git" && ! -L "$source/.git" ]] || fail 'Use a tracked-source snapshot, not a Git working checkout.'
    unexpected=$(find -P "$source" ! -type f ! -type d -print -quit)
    [[ -z $unexpected ]] || fail 'Unexpected source member type.'
    (cd -- "$source" && find -P . -type f -print | sort) > "$run/tmp/source-paths"
    cut -c67- "$manifest" | sort > "$run/tmp/manifest-paths"
    cmp -- "$run/tmp/source-paths" "$run/tmp/manifest-paths" || fail 'Source membership differs.'
    {
        awk -F '\t' 'NF!=2{bad=1;next}{print "./"$2}END{exit(bad||NR!=159)}' "$contracts/distribution-layout.tsv"
        awk '{print "./userspace/"substr($0,67)}END{exit(NR!=22)}' "$contracts/userspace-source.sha256"
        sed 's|^|./|' "$contracts/portable-source-extra.txt"
    } > "$run/tmp/required-unsorted"
    sort "$run/tmp/required-unsorted" > "$run/tmp/required-paths"
    cmp -- "$run/tmp/source-paths" "$run/tmp/required-paths" || fail 'Production-input membership differs.'
    (cd -- "$source" && sha256sum --check --strict --quiet "$manifest") || fail 'Source identity differs.'
    rm -- "$run/tmp/source-paths" "$run/tmp/manifest-paths" "$run/tmp/required-unsorted" "$run/tmp/required-paths"
}
verify_source
phase=delivery-integrity
verify_original_delivery
# Compare all 159 mapping rows against the original archive. Only the
# four exact operational interfaces declared above may differ.
awk -F '\t' -v changes="$recipe_changes" '
    BEGIN {nrows=split(changes,rows,"\n");for(i=1;i<=nrows;i++){if(split(rows[i],r,"\t")!=3||r[1] in prior)bad=1;prior[r[1]]=r[2];next_hash[r[1]]=r[3]}}
    FILENAME==ARGV[1] {p=substr($0,67); if(p in src) bad=1; src[p]=substr($0,1,64); next}
    FILENAME==ARGV[2] {p=substr($0,67); if(p in dst) bad=1; dst[p]=substr($0,1,64); next}
    {a="./"$1;b="./"$2;if(NF!=2||seen[a]++||!(a in dst)||!(b in src)){bad=1;next}
     if($1 in prior){if(dst[a]!=prior[$1]||src[b]!=next_hash[$1])bad=1;changed++}
     else if(dst[a]!=src[b])bad=1;n++}
    END{exit(bad||n!=159||changed!=4||nrows!=4)}' "$manifest" "$dist/meta/files.sha256" "$contracts/distribution-layout.tsv" || fail 'Repository and acquired production recipe identities differ.'
# Validate the selected certificate and matching key with the verified portable
# OpenSSL and established certificate verifier before committing build resources.
phase=selected-trust-preflight
printf '%s  %s\n' "$pem_hash" "$pem" | sha256sum --check --strict --quiet
"$isolator" --unshare-all --unshare-user --unshare-net --disable-userns --cap-drop ALL --die-with-parent --new-session --clearenv \
    --ro-bind "$dist/root/usr" /usr --symlink usr/bin /bin --symlink usr/lib /lib --symlink usr/lib /lib64 --ro-bind "$dist/root/etc" /etc \
    --proc /proc --dev /dev --bind "$run/tmp" /tmp --ro-bind "$dist/finalization" /trust-verifier \
    --ro-bind "$pem" /public-module-certificate.pem --ro-bind "$key" /signing-key.pem \
    --setenv PATH /usr/bin:/bin --setenv HOME /tmp --setenv TMPDIR /tmp --setenv LC_ALL C --setenv TZ UTC --chdir /tmp -- \
    /bin/bash -c '
        set -Eeuo pipefail
        /bin/bash /trust-verifier/verify-module-certificate.sh /public-module-certificate.pem "$1" "$2" /tmp
        keypub=$(openssl pkey -in /signing-key.pem -passin pass: -pubout -outform DER | sha256sum)
        certpub=$(openssl x509 -in /public-module-certificate.pem -pubkey -noout | openssl pkey -pubin -outform DER | sha256sum)
        [[ $keypub == "$certpub" ]] || { printf "STOP: Selected key and certificate differ.\n" >&2; exit 1; }
    ' -- "$pem_hash" "$der_hash"
# Rebind only the four exact reviewed operational interfaces and selected
# trust. Derive the manifest from authenticated original rows.
phase=distribution-binding
replacement_members=()
while IFS=$'\t' read -r member before after; do
    [[ $member == produce-unsigned.sh || $member == finalize-signed.sh || $member == production-driver.sh || $member == finalization-driver.sh ]] || fail 'Unexpected operational replacement.'
    cp -- "$portable/$member" "$run/tmp/$member"
    printf '%s  %s\n' "$after" "$run/tmp/$member" | sha256sum --check --strict --quiet
    replacement_members+=("$member")
done <<< "$recipe_changes"
[[ ${#replacement_members[@]} == 4 ]] || fail 'Operational replacement membership differs.'
cp -- "$pem" "$run/tmp/kernel-signing-public.pem"
printf '%s  %s\n' "$pem_hash" "$run/tmp/kernel-signing-public.pem" | sha256sum --check --strict --quiet
printf '%s\n%s\n' "$pem_hash" "$der_hash" > "$run/tmp/selected-trust.tsv"
trust_hash=$(sha256sum < "$run/tmp/selected-trust.tsv"); trust_hash=${trust_hash%% *}
awk -v changes="$recipe_changes" -v p0="$old_pem" -v p1="$pem_hash" -v t0="$old_trust" -v t1="$trust_hash" '
    BEGIN {nrows=split(changes,rows,"\n");for(i=1;i<=nrows;i++){if(split(rows[i],r,"\t")!=3||("./"r[1]) in prior)bad=1;prior["./"r[1]]=r[2];next_hash["./"r[1]]=r[3]}}
    {p=substr($0,67); h=substr($0,1,64);
     if(p in prior){if(h!=prior[p]||seen[p]++)bad=1;print next_hash[p] "  " p;d++}
     else if(p=="./trust/kernel-signing-public.pem"){if(h!=p0||seen[p]++)bad=1;print p1 "  " p;c++}
     else if(p=="./meta/selected-trust.tsv"){if(h!=t0||seen[p]++)bad=1;print t1 "  " p;t++}
     else print}
    END{exit(bad||d!=4||c!=1||t!=1||nrows!=4)}' "$dist/meta/files.sha256" > "$run/tmp/files.sha256"
for member in "${replacement_members[@]}" trust/kernel-signing-public.pem meta/selected-trust.tsv meta/files.sha256; do
    temporary="$run/tmp/${member##*/}"
    canonical_file "$dist/$member" || fail 'Unexpected replacement member.'
    links=$(stat -c %h -- "$dist/$member")
    [[ $links == 1 ]] || fail 'Replacement member is unexpectedly hardlinked.'
    chmod --reference="$dist/$member" -- "$temporary"
    mv -fT -- "$temporary" "$dist/$member"
done
printf '%s  %s\n' "$layout_hash" "$dist/meta/layout.tsv" | sha256sum --check --strict --quiet
printf 'original_archive_sha256\t%s\noriginal_manifest_sha256\t%s\nselected_public_pem_sha256\t%s\nselected_public_der_sha256\t%s\n' "$archive_hash" "$files_hash" "$pem_hash" "$der_hash" > "$evidence/acquired-production-bindings.tsv"
printf '%s\n' "$recipe_changes" > "$evidence/selected-operational-replacements.tsv"
sha256sum -- "$dist/meta/files.sha256" > "$evidence/acquired-production-manifest.sha256"
phase=clean-kernel-production
printf '\n=== CLEAN KERNEL PRODUCTION ===\n'
bash "$dist/produce-unsigned.sh" --authorize-clean-unsigned-production "$pristine" "$run/unsigned"
# Verify signed payload only with the selected kernel's actual embedded trust.
phase=module-finalization
printf '\n=== MODULE FINALIZATION ===\n'
bash "$dist/finalize-signed.sh" --authorize-signed-production "$run/unsigned" "$key" "$run/signed"
readonly release=7.3.9-nocturne-r28-c23-i01 payload="$run/signed/work/payload" kb="$run/unsigned/work/build" ks="$run/unsigned/source-work/inputs/source"
readonly module="$payload/lib/modules/$release/kernel/drivers/block/loop.ko.zst" font="$source/assets/typography/NocturneHybridMono-Regular.ttf"
(cd -- "$payload" && sha256sum --check --strict --quiet "$run/signed/SHA256SUMS") || fail 'New signed payload differs.'
# Only required, identity-verified kernel headers and hosted cpio generator are
# presented to userspace production. No historical inputs are mounted.
phase=userspace-inputs
printf '\n=== VERIFY NATIVE USERSPACE INPUTS ===\n'
for kind in source build; do
    from=$ks; [[ $kind != build ]] || from=$kb
    to="$run/kernel-$kind"; mkdir -m 700 -- "$to"
    while read -r hash path; do
        [[ $path =~ ^\./[A-Za-z0-9_./+-]+$ && ! ${path#./} =~ (^|/)\.\.?(/|$) && -f "$from/$path" && ! -L "$from/$path" ]] || fail 'Unexpected kernel ABI input.'
        mkdir -p -- "$(dirname -- "$to/$path")"
        cp --reflink=always --preserve=mode,timestamps -- "$from/$path" "$to/$path"
    done < "$contracts/kernel-$kind.sha256"
    (cd -- "$to" && sha256sum --check --strict --quiet "$contracts/kernel-$kind.sha256")
    (cd -- "$to" && find -P . -type f -print | sort) > "$run/tmp/abi-actual-paths"
    cut -c67- "$contracts/kernel-$kind.sha256" | sort > "$run/tmp/abi-expected-paths"
    cmp -- "$run/tmp/abi-actual-paths" "$run/tmp/abi-expected-paths"
    rm -- "$run/tmp/abi-actual-paths" "$run/tmp/abi-expected-paths"
done
(cd -- "$source/userspace" && sha256sum --check --strict --quiet "$contracts/userspace-source.sha256")
printf '%s  %s\n' 85d5cd011213921f73b7fc5a57b889c751c18351688b5e5ed74bbb52ce469581 "$font" | sha256sum --check --strict --quiet
[[ ${NOCTURNE_STAGE_JOBS:-0} =~ ^(0|[1-9][0-9]{0,5})$ && ${NOCTURNE_STAGE_RAM_KIB:-0} =~ ^(0|[1-9][0-9]{0,11})$ && ${NOCTURNE_LOAD_LIMIT:-0} =~ ^(0|[1-9][0-9]{0,5})$ ]] || fail 'Invalid explicit userspace resource policy.'
mem=$(awk '$1=="MemAvailable:" {print $2;n++} END{exit(n!=1)}' /proc/meminfo); cpus=$(env -u OMP_NUM_THREADS -u OMP_THREAD_LIMIT nproc)
[[ $mem =~ ^[1-9][0-9]{0,11}$ && $cpus =~ ^[1-9][0-9]{0,5}$ ]] || fail 'Cannot establish current userspace resources.'
if (( ${NOCTURNE_STAGE_RAM_KIB:-0}>0 && NOCTURNE_STAGE_RAM_KIB<mem )); then mem=$NOCTURNE_STAGE_RAM_KIB; fi
if (( ${NOCTURNE_STAGE_JOBS:-0}>0 && NOCTURNE_STAGE_JOBS<cpus )); then cpus=$NOCTURNE_STAGE_JOBS; fi
((mem>=2097152)) || fail 'Insufficient memory for established userspace production admission.'
[[ ${NOCTURNE_MANUAL_JOBS:-0} =~ ^(0|[1-9][0-9]{0,5})$ ]] || fail 'Invalid manual job selection.'
auto_jobs=$((mem/1048576)); ((auto_jobs<=cpus)) || auto_jobs=$cpus
((auto_jobs>=1)) || fail 'Insufficient memory.'
jobs=$auto_jobs
if (( ${NOCTURNE_MANUAL_JOBS:-0}>0 )); then
    jobs=$NOCTURNE_MANUAL_JOBS
    if ((jobs>auto_jobs)); then printf 'WARNING: Manual jobs %s exceed current automatic recommendation %s; scheduling estimates are not hard resource limits.\n' "$jobs" "$auto_jobs" >&2; fi
fi
common=("$isolator" --unshare-all --unshare-user --unshare-net --disable-userns --cap-drop ALL --die-with-parent --new-session --clearenv
    --ro-bind "$dist/root/usr" /usr --symlink usr/bin /bin --symlink usr/lib /lib --symlink usr/lib /lib64 --ro-bind "$dist/root/etc" /etc --proc /proc --dev /dev --dir /var --symlink ../tmp /var/tmp --setenv LC_ALL C --setenv TZ UTC --setenv TMPDIR /tmp)
phase=userspace-production
printf '\n=== NATIVE USERSPACE PRODUCTION ===\n'
mkdir -m 700 -- "$run/userspace-work" "$run/userspace-work/build" "$run/userspace-work/tmp" "$run/userspace-work/home" "$run/userspace-evidence"
printf 'parallel_jobs\t%s\nautomatic_jobs\t%s\nmanual_jobs\t%s\neffective_stage_memory_kib\t%s\n' "$jobs" "$auto_jobs" "${NOCTURNE_MANUAL_JOBS:-0}" "$mem" | tee "$run/userspace-evidence/resources.tsv"
"${common[@]}" --dir /opt --dir /opt/nocturne --ro-bind "$dist/root/opt/nocturne/compiler" /opt/nocturne/compiler \
    --ro-bind "$source/userspace" /userspace-source --ro-bind "$run/kernel-source" /kernel-source --ro-bind "$run/kernel-build" /kernel-build --ro-bind "$font" /font.ttf \
    --ro-bind "$module" /initial-module.ko.zst --ro-bind "$contracts" /contracts --ro-bind "$portable/userspace/produce-userspace.sh" /produce.sh \
    --bind "$run/userspace-work" /work --bind "$run/userspace-work/tmp" /tmp --bind "$run/userspace-evidence" /evidence \
    --setenv PATH /opt/nocturne/compiler/bin:/usr/bin:/bin --setenv HOME /work/home --setenv N_JOBS "$jobs" --setenv N_LOAD_LIMIT "${NOCTURNE_LOAD_LIMIT:-0}" --chdir /work/build -- /bin/bash /produce.sh
phase=optical-production
printf '\n=== OPTICAL PRODUCTION ===\n'
mkdir -m 700 -- "$media_work" "$media_work/tmp" "$media_work/home" "$run/media-evidence" "$run/media-contracts"
readonly kernel="$kb/arch/x86/boot/bzImage" initrd="$run/userspace-work/build/initramfs.cpio.zst" shell="$run/supplements/inputs/Shell_Full.efi"
cp -- "$portable/media/startup.nsh" "$run/media-contracts/startup.nsh"
kernel_hash=$(sha256sum < "$kernel"); kernel_hash=${kernel_hash%% *}
initrd_hash=$(sha256sum < "$initrd"); initrd_hash=${initrd_hash%% *}
shell_hash=$(sha256sum < "$shell"); shell_hash=${shell_hash%% *}
startup_hash=$(sha256sum < "$run/media-contracts/startup.nsh"); startup_hash=${startup_hash%% *}
printf '%s  /kernel.efi\n%s  /initramfs.zst\n%s  /shell.efi\n%s  /contracts/startup.nsh\n' "$kernel_hash" "$initrd_hash" "$shell_hash" "$startup_hash" > "$run/media-contracts/media-inputs.sha256"
awk 'NR==1{kernel=$1}NR==2{initrd=$1}NR==3{shell=$1}NR==4{print shell "  EFI/BOOT/BOOTX64.EFI\n" kernel "  NOCTURNE.EFI\n" initrd "  INITRAMFS.ZST\n" $1 "  EFI/BOOT/startup.nsh"}' "$run/media-contracts/media-inputs.sha256" > "$run/media-contracts/media-readback.sha256"
"${common[@]}" --ro-bind "$kernel" /kernel.efi --ro-bind "$initrd" /initramfs.zst --ro-bind "$shell" /shell.efi \
    --ro-bind "$run/media-contracts" /contracts --ro-bind "$portable/media/produce-uefi-optical.sh" /produce.sh \
    --bind "$media_work" /work --bind "$media_work/tmp" /tmp --bind "$run/media-evidence" /evidence \
    --setenv PATH /usr/bin:/bin --setenv HOME /work/home --chdir /work -- /bin/bash /produce.sh
verify_source
(cd -- "$dist" && sha256sum --check --strict --quiet meta/files.sha256 && find -P . -path './meta/files.sha256' -prune -o -path './meta/layout.tsv' -prune -o -printf '%y\t%m\t%p\t%l\n' | sort | cmp -- - meta/layout.tsv)
phase=integrated-optical-production-complete
printf 'New optical medium: %s\n' "$media_work/media/boot.iso"
sha256sum -- "$media_work/media/boot.iso"
printf 'Actual VM boot remains a separate authorized operation.\n'
