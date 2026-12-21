#!/usr/bin/env bash
# Candidate integrated native production entry point. No VM launch, host
# installation, trust store update, package acquisition, or Git operation.
# Source consolidation does not authorize executing this unqualified entry point.
set -Eeuo pipefail
umask 077
export LC_ALL=C PATH=/usr/bin:/bin TZ=UTC
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
[[ $# == 11 && $1 == --authorize-clean-integrated-production && $EUID != 0 ]] || fail 'Usage: produce-clean.sh --authorize-clean-integrated-production SOURCE_MANIFEST PACKAGE_LOCATIONS PUBLIC_PACKAGE_TRUST GCC_ARCHIVE PRISTINE_LINUX_TREE PUBLIC_PEM PEM_SHA256 DER_SHA256 PRIVATE_KEY NEW_OUTPUT'
readonly portable=$(realpath -e -- "$(dirname -- "${BASH_SOURCE[0]}")")
readonly source=$(realpath -e -- "$portable/../../..")
readonly manifest=$2 locations=$3 trust=$4 gcc_archive=$5 pristine=$6 pem=$7 pem_hash=$8 der_hash=$9 key=${10} run=${11}
readonly contracts="$portable/contracts" projection="$portable/external/projection" compiler="$portable/external/compiler"
for tool in bash bwrap stat realpath sha256sum find sort cmp awk sed grep wc tar zstd xz gpg mktemp mkdir cp mv chmod flock df nproc tail cut tr ln dd uname; do command -v "$tool" >/dev/null || fail "Missing host tool: $tool"; done
canonical_dir() { [[ $1 == /* && -d $1 && ! -L $1 && -O $1 && $(realpath -e -- "$1") == "$1" ]]; }
canonical_file() { [[ $1 == /* && -f $1 && ! -L $1 && $(realpath -e -- "$1") == "$1" ]]; }
[[ $(uname -m) == x86_64 && $(uname -s) == Linux ]] || fail 'Expected compatible Linux x86-64 build host.'
for p in "$source" "$trust" "$pristine" "${run%/*}"; do canonical_dir "$p" || fail "Unexpected directory: $p"; done
for p in "$manifest" "$locations" "$gcc_archive" "$pem" "$key"; do canonical_file "$p" || fail "Unexpected input file: $p"; done
[[ $run == /* && $run != */ && ! -e $run && ! -L $run && ${run##*/} =~ ^[A-Za-z0-9_.+-]+$ && ${run##*/} != . && ${run##*/} != .. ]] || fail 'Expected a separate new output directory.'
for p in "$source" "$manifest" "$locations" "$trust" "$gcc_archive" "$pristine" "$pem" "$key"; do [[ $run != "$p" && $run != "$p/"* && $p != "$run/"* ]] || fail 'Production output overlaps an input.'; done
[[ $key != "$source/"* && $key != "$trust/"* && $key != "$pristine/"* && -O $key && $(stat -c '%a:%h' -- "$key") == 600:1 ]] || fail 'Key must be a separate owner-controlled 0600 single-link file.'
[[ $pem != "$key" && ! $pem -ef $key && $pem_hash =~ ^[0-9a-f]{64}$ && $der_hash =~ ^[0-9a-f]{64}$ ]] || fail 'Explicit public certificate selection required.'
[[ $(stat -c %d -- "$pristine") == $(stat -c %d -- "${run%/*}") ]] || fail 'Pristine Linux and new output must support established same-filesystem source reflinks.'
# Reject aliases/special files and verify the externally supplied complete source
# manifest. The manifest is an identity binding, not a historical execution log.
verify_source() {
    [[ -z $(find -P "$source" ! -type f ! -type d -print -quit) ]] || fail 'Unexpected source member type.'
    (cd -- "$source" && find -P . -type f -print | sort | cmp -- - <(cut -c67- "$manifest" | sort) && sha256sum --check --strict --quiet "$manifest") || fail 'Source identity or membership differs.'
}
verify_source
printf '%s  %s\n' "$pem_hash" "$pem" | sha256sum --check --strict --quiet
readonly isolator=$(command -v bwrap)
[[ -x $isolator && ! -u $isolator && ! -g $isolator && $(stat -Lc %u -- "$isolator") == 0 ]] || fail 'Expected non-setuid root-owned Bubblewrap.'
# All package archive identities are checked before committing resources to GCC
# or kernel compilation. Each actual projection separately verifies signatures.
mkdir -m 700 -- "$run" "$run/evidence" "$run/tmp"
export TMPDIR="$run/tmp"
readonly evidence="$run/evidence" dist="$run/distribution"
exec {lock}<"$run"; flock -n "$lock" || fail 'Production output locked.'
phase=preflight
trap 'rc=$?; printf "phase\t%s\nexit_status\t%s\nVM_execution\tnot-executed\nformal_acceptance\tnot-established\n" "$phase" "$rc" > "$evidence/integrated-status.tsv"; printf "Retained operation: %s\n" "$run"; exit "$rc"' EXIT
trap 'exit 130' INT; trap 'exit 143' TERM
{
    tail -n +2 "$projection/packages.tsv"
    cat "$contracts/supplement-packages.tsv"
} > "$evidence/required-packages.tsv"
[[ $(wc -l < "$evidence/required-packages.tsv") == 78 ]] || fail 'Expected 78 distinct package records.'
awk -F '\t' 'FNR==NR{if(NF!=5||p[$1]++)bad=1;next}{if(NF!=3||!($1 in p)||seen[$1]++)bad=1}END{for(k in p)if(seen[k]!=1)bad=1;exit bad}' "$evidence/required-packages.tsv" "$locations" || fail 'Package-location membership differs.'
while IFS=$'\t' read -r pkg filename digest sigdigest url; do
    entry=$(awk -F '\t' -v p="$pkg" '$1==p{print $2 "\t" $3}' "$locations")
    IFS=$'\t' read -r archive sig <<< "$entry"
    canonical_file "$archive" && canonical_file "$sig" && [[ ${archive##*/} == "$filename" && $sig == "$archive.sig" && $archive != "$run/"* && $sig != "$run/"* ]] || fail "Invalid package input: $pkg"
    printf '%s  %s\n' "$digest" "$archive" "$sigdigest" "$sig" | sha256sum --check --strict --quiet || fail "Package bytes differ: $pkg"
done < "$evidence/required-packages.tsv"
printf '%s  %s\n' 74c68b3e40e6db58a35e7b595b1814de48aa91fb64225fa50865d344afdb99b3 "$gcc_archive" | sha256sum --check --strict --quiet
awk -F '\t' 'FNR==NR{if(FNR>1)p[$1]=1;next}$1 in p{print}' "$projection/packages.tsv" "$locations" > "$evidence/base-package-locations.tsv"
[[ $(wc -l < "$evidence/base-package-locations.tsv") == 70 ]] || fail 'Base package locations differ.'
phase=external-projection
bash "$projection/project-external-root.sh" --authorize-bootstrap-projection "$evidence/base-package-locations.tsv" "$trust" "$run/bootstrap" "$run/bootstrap-evidence"
cp -a --reflink=always -- "$run/bootstrap" "$run/external"
bash "$projection/project-external-root.sh" --authorize-production-package-extension "$evidence/base-package-locations.tsv" "$trust" "$run/external" "$run/external-evidence"
phase=compiler-construction
bash "$compiler/produce-compiler-root.sh" --authorize-compiler-root-construction "$projection" "$run/bootstrap" "$run/external" "$gcc_archive" "$run/compiler"
phase=supplement-projection
bash "$portable/external/prepare-supplements.sh" --authorize-fresh-root-supplements "$run/compiler/root" "$locations" "$trust" "$run/supplements"
phase=distribution-construction
mkdir -m 700 -- "$dist" "$dist/meta" "$dist/trust"
# No additional root copy: the newly produced operation-owned root moves into
# the private production distribution. The original project is untouched.
mv -T -- "$run/compiler/root" "$dist/root"
printf 'fresh_root\tcompiler/root\nrelocated_root\tdistribution/root\n' > "$evidence/root-relocation.tsv"
# The mapping is generated from the exact reviewed source layout, not from a
# previous build tree. Every mapped source is inside the source snapshot.
while IFS=$'\t' read -r member path extra; do
    [[ -z $extra && $member =~ ^[A-Za-z0-9_./+-]+$ && $path =~ ^[A-Za-z0-9_./+-]+$ && $member != /* && $path != /* && ! $member =~ (^|/)\.\.?(/|$) && ! $path =~ (^|/)\.\.?(/|$) ]] || fail 'Invalid recipe mapping.'
    [[ -f "$source/$path" && ! -L "$source/$path" && ! -e "$dist/$member" && ! -L "$dist/$member" ]] || fail "Recipe source or destination differs: $path"
    mkdir -p -- "$(dirname -- "$dist/$member")"
    cp --preserve=mode -- "$source/$path" "$dist/$member"
done < "$contracts/distribution-layout.tsv"
cp -- "$pem" "$dist/trust/kernel-signing-public.pem"
chmod 400 -- "$dist/trust/kernel-signing-public.pem"
printf '%s\n%s\n' "$pem_hash" "$der_hash" > "$dist/meta/selected-trust.tsv"
(cd -- "$dist" && find -P . -path './meta/files.sha256' -prune -o -path './meta/layout.tsv' -prune -o -type f -print0 | sort -z | xargs -0 -r sha256sum -- > meta/files.sha256 && find -P . -path './meta/files.sha256' -prune -o -path './meta/layout.tsv' -prune -o -printf '%y\t%m\t%p\t%l\n' | sort > meta/layout.tsv && sha256sum --check --strict --quiet meta/files.sha256)
phase=clean-kernel-production
bash "$dist/produce-unsigned.sh" --authorize-clean-unsigned-production "$pristine" "$run/unsigned"
# Verify signed payload only with the selected kernel's actual embedded trust.
phase=module-finalization
bash "$dist/finalize-signed.sh" --authorize-signed-production "$run/unsigned" "$key" "$run/signed"
readonly release=7.3.9-nocturne-r28-c23-i01 payload="$run/signed/work/payload" kb="$run/unsigned/work/build" ks="$run/unsigned/source-work/inputs/source"
readonly module="$payload/lib/modules/$release/kernel/drivers/block/loop.ko.zst" font="$source/assets/typography/NocturneHybridMono-Regular.ttf"
(cd -- "$payload" && sha256sum --check --strict --quiet "$run/signed/SHA256SUMS") || fail 'New signed payload differs.'
# Only required, identity-verified kernel headers and hosted cpio generator are
# presented to userspace production. No historical inputs are mounted.
phase=userspace-inputs
for kind in source build; do
    from=$ks; [[ $kind != build ]] || from=$kb
    to="$run/kernel-$kind"; mkdir -m 700 -- "$to"
    while read -r hash path; do
        [[ $path =~ ^\./[A-Za-z0-9_./+-]+$ && ! ${path#./} =~ (^|/)\.\.?(/|$) && -f "$from/$path" && ! -L "$from/$path" ]] || fail 'Unexpected kernel ABI input.'
        mkdir -p -- "$(dirname -- "$to/$path")"
        cp --reflink=always --preserve=mode,timestamps -- "$from/$path" "$to/$path"
    done < "$contracts/kernel-$kind.sha256"
    (cd -- "$to" && sha256sum --check --strict --quiet "$contracts/kernel-$kind.sha256" && find -P . -type f -print | sort | cmp -- - <(cut -c67- "$contracts/kernel-$kind.sha256" | sort))
done
(cd -- "$source/userspace" && sha256sum --check --strict --quiet "$contracts/userspace-source.sha256")
printf '%s  %s\n' 85d5cd011213921f73b7fc5a57b889c751c18351688b5e5ed74bbb52ce469581 "$font" | sha256sum --check --strict --quiet
mem=$(awk '/^MemAvailable:/ {print $2}' /proc/meminfo); jobs=$((mem/2097152)); cpus=$(nproc); ((jobs>11)) && jobs=11; ((jobs>cpus)) && jobs=$cpus; ((jobs>=1)) || fail 'Insufficient memory.'
common=("$isolator" --unshare-all --unshare-user --unshare-net --disable-userns --cap-drop ALL --die-with-parent --new-session --clearenv
    --ro-bind "$dist/root/usr" /usr --symlink usr/bin /bin --symlink usr/lib /lib --symlink usr/lib /lib64 --ro-bind "$dist/root/etc" /etc --proc /proc --dev /dev --dir /var --symlink ../tmp /var/tmp --setenv LC_ALL C --setenv TZ UTC --setenv TMPDIR /tmp)
phase=userspace-production
mkdir -m 700 -- "$run/userspace-work" "$run/userspace-work/build" "$run/userspace-work/tmp" "$run/userspace-work/home" "$run/userspace-evidence"
"${common[@]}" --dir /opt --dir /opt/nocturne --ro-bind "$dist/root/opt/nocturne/compiler" /opt/nocturne/compiler \
    --ro-bind "$source/userspace" /userspace-source --ro-bind "$run/kernel-source" /kernel-source --ro-bind "$run/kernel-build" /kernel-build --ro-bind "$font" /font.ttf \
    --ro-bind "$module" /initial-module.ko.zst --ro-bind "$contracts" /contracts --ro-bind "$portable/userspace/produce-userspace.sh" /produce.sh \
    --bind "$run/userspace-work" /work --bind "$run/userspace-work/tmp" /tmp --bind "$run/userspace-evidence" /evidence \
    --setenv PATH /opt/nocturne/compiler/bin:/usr/bin:/bin --setenv HOME /work/home --setenv N_JOBS "$jobs" --chdir /work/build -- /bin/bash /produce.sh
phase=optical-production
mkdir -m 700 -- "$run/media-work" "$run/media-work/tmp" "$run/media-work/home" "$run/media-evidence" "$run/media-contracts"
readonly kernel="$kb/arch/x86/boot/bzImage" initrd="$run/userspace-work/build/initramfs.cpio.zst" shell="$run/supplements/inputs/Shell_Full.efi"
cp -- "$portable/media/startup.nsh" "$run/media-contracts/startup.nsh"
{ printf '%s  /kernel.efi\n' "$(sha256sum < "$kernel" | cut -c1-64)"; printf '%s  /initramfs.zst\n' "$(sha256sum < "$initrd" | cut -c1-64)"; printf '%s  /shell.efi\n' "$(sha256sum < "$shell" | cut -c1-64)"; printf '%s  /contracts/startup.nsh\n' "$(sha256sum < "$run/media-contracts/startup.nsh" | cut -c1-64)"; } > "$run/media-contracts/media-inputs.sha256"
awk 'NR==1{kernel=$1}NR==2{initrd=$1}NR==3{shell=$1}NR==4{print shell "  EFI/BOOT/BOOTX64.EFI\n" kernel "  NOCTURNE.EFI\n" initrd "  INITRAMFS.ZST\n" $1 "  EFI/BOOT/startup.nsh"}' "$run/media-contracts/media-inputs.sha256" > "$run/media-contracts/media-readback.sha256"
"${common[@]}" --ro-bind "$kernel" /kernel.efi --ro-bind "$initrd" /initramfs.zst --ro-bind "$shell" /shell.efi \
    --ro-bind "$run/media-contracts" /contracts --ro-bind "$portable/media/produce-uefi-optical.sh" /produce.sh \
    --bind "$run/media-work" /work --bind "$run/media-work/tmp" /tmp --bind "$run/media-evidence" /evidence \
    --setenv PATH /usr/bin:/bin --setenv HOME /work/home --chdir /work -- /bin/bash /produce.sh
verify_source
(cd -- "$dist" && sha256sum --check --strict --quiet meta/files.sha256 && find -P . -path './meta/files.sha256' -prune -o -path './meta/layout.tsv' -prune -o -printf '%y\t%m\t%p\t%l\n' | sort | cmp -- - meta/layout.tsv)
phase=integrated-optical-production-complete
printf 'New optical medium: %s\n' "$run/media-work/media/boot.iso"
sha256sum -- "$run/media-work/media/boot.iso"
printf 'Actual VM boot remains a separate authorized operation.\n'
