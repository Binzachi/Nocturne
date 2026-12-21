#!/usr/bin/env bash
# Extend the fresh compiler root using only authenticated selected package files.
set -Eeuo pipefail
umask 077
export LC_ALL=C PATH=/usr/bin:/bin
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
[[ $# == 5 && $1 == --authorize-fresh-root-supplements && $EUID != 0 ]] || fail 'Usage: prepare-supplements.sh --authorize-fresh-root-supplements FRESH_COMPILER_ROOT PACKAGE_LOCATIONS PUBLIC_TRUST NEW_OUTPUT'
readonly portable=$(realpath -e -- "$(dirname -- "${BASH_SOURCE[0]}")/..")
readonly root=$2 locations=$3 trust=$4 run=$5 contracts="$portable/contracts" projection="$portable/external/projection"
canonical_dir() { [[ $1 == /* && -d $1 && ! -L $1 && -O $1 && $(realpath -e -- "$1") == "$1" ]]; }
for p in "$root" "$trust" "$portable" "${run%/*}"; do canonical_dir "$p" || fail "Unexpected directory: $p"; done
[[ $run == /* && $run != */ && ! -e $run && ! -L $run && ${run##*/} =~ ^[A-Za-z0-9_.+-]+$ ]] || fail 'Expected fresh output directory.'
[[ -f $locations && ! -L $locations && -O $locations && $(realpath -e -- "$locations") == "$locations" ]] || fail 'Unexpected package locations input.'
for p in "$root" "$trust" "$portable" "$locations"; do [[ $run != "$p" && $run != "$p/"* && $p != "$run/"* ]] || fail 'Overlapping input/output.'; done
[[ $(stat -c %a -- "$trust") == 700 && ! -e "$trust/private-keys-v1.d" && ! -L "$trust/private-keys-v1.d" && ! -e "$trust/secring.gpg" ]] || fail 'Expected public package verification material only.'
keyring=; for name in pubring.gpg pubring.kbx; do if [[ -e "$trust/$name" ]]; then [[ -z $keyring ]] || fail 'Ambiguous keyring.'; keyring=$name; fi; done
[[ -n $keyring ]] || fail 'Public verification keyring missing.'
for f in "$trust/$keyring" "$trust/trustdb.gpg"; do [[ -f $f && ! -L $f && -O $f && $(stat -c %a -- "$f") == 600 ]] || fail 'Unexpected trust file.'; done
mkdir -m 700 -- "$run" "$run/evidence" "$run/inputs"
readonly evidence="$run/evidence"
phase=preflight
trap 'rc=$?; printf "phase\t%s\nexit_status\t%s\n" "$phase" "$rc" > "$evidence/status.tsv"; exit "$rc"' EXIT
trap 'exit 130' INT; trap 'exit 143' TERM
# Derive the base contract from the same projection/compilation definitions.
# Do not duplicate thousands of unchanged identity records in the source tree.
{
    awk -F '\t' 'BEGIN{OFS="\t"} NR>1{print $2,$3,$4,$5,$6,$7}' "$projection/projection.tsv"
    awk -F '\t' 'BEGIN{OFS="\t"} NR>1{p=$4;sub(/^\.\//,"",p);h=$7;sub(/^\.\//,"",h);print $2,$3,p,($5==""?"-":$5),($6==""?"-":$6),(h==""?"-":h)}' "$projection/compiler-contract.tsv"
} > "$evidence/base.tsv"
{
    cat "$evidence/base.tsv"
    for d in usr/include/freetype2 usr/include/freetype2/freetype usr/include/freetype2/freetype/config; do printf 'd\t700\t%s\t-\t-\t-\n' "$d"; done
    awk 'BEGIN{OFS="\t"}{p=$2;sub(/^\.\//,"",p);print "f","600",p,$1,"-","-"}' "$contracts/freetype.sha256" "$contracts/libpng.sha256"
    printf 'l\t777\tusr/lib/libfreetype.so.6\t-\tlibfreetype.so.6.20.7\t-\nl\t777\tusr/lib/libpng16.so.16\t-\tlibpng16.so.16.59.0\t-\n'
    awk -F '\t' 'BEGIN{OFS="\t"}{print "f",$4,$2,$3,"-","-"}' "$contracts/optical-members.tsv"
    awk -F '\t' 'BEGIN{OFS="\t"}{print "l","777",$1,"-",$2,"-"}' "$contracts/optical-aliases.tsv"
} > "$evidence/complete.tsv"
normalize_groups() { sort -t $'\t' -k3,3 -- "$1" | awk -F '\t' 'BEGIN{OFS="\t"} NF!=3||seen[$3]++||$2!~/^[0-9]+$/{bad=1;next}{if(!($1 in first))first[$1]=$3;if(($1 in links)&&links[$1]!=$2)bad=1;links[$1]=$2;count[$1]++;print $3,first[$1],$2}END{for(i in count)if(count[i]!=links[i])bad=1;exit bad}'; }
make_expected() {
    local label=$1 spec="$evidence/$1.tsv"
    awk -F '\t' 'NF!=6||seen[$3]++{bad=1}END{exit bad}' "$spec" || fail 'Duplicate root contract entry.'
    awk -F '\t' '$1=="f"{print $4 "  ./" $3}' "$spec" | sort -k2,2 > "$evidence/$label-files.sha256"
    awk -F '\t' 'BEGIN{OFS="\t"}{print $1,$2,($3=="."?".":"./"$3),($5=="-"?"":$5)}' "$spec" | sort > "$evidence/$label-layout.tsv"
    awk -F '\t' 'BEGIN{OFS="\t"}$1=="f"{g[$3]=($6=="-"?$3:$6);count[g[$3]]++}END{for(p in g)print g[p],count[g[p]],p}' "$spec" | sort -t $'\t' -k3,3 > "$evidence/$label-group-input.tsv"
    normalize_groups "$evidence/$label-group-input.tsv" > "$evidence/$label-groups.tsv"
}
make_expected base; make_expected complete
# Independent contract equality: complete reconstructed expected bytes match the
# prior qualified 8745-file, 9509-entry optical toolchain projection exactly.
(cd -- "$evidence" && sha256sum --check --strict --quiet <<'EXPECTED'
aeb2f28d949597f0a8cd19afbc9ae56049fcc6efbc1ff5fdae72eea5e1c842e7  complete-files.sha256
c88bad858d03301c96bcebdb5797b718a941601e7795cbc58f67805e0f2971b3  complete-layout.tsv
e0d393d46514ec5026abf572f5f700a25eb14d1bfbfa4502b1ec3211a8b09757  complete-groups.tsv
EXPECTED
) || fail 'Derived complete projection differs from established contract.'
check_tree() {
    local label=$1
    (cd -- "$root" && find -P . -printf '%y\t%m\t%p\t%l\n' | sort) > "$evidence/$label-actual-layout.tsv"
    cmp -- "$evidence/$label-layout.tsv" "$evidence/$label-actual-layout.tsv" || fail 'Tree topology differs.'
    [[ -z $(find -P "$root" ! -uid "$EUID" -print -quit) ]] || fail 'Tree owner differs.'
    (cd -- "$root" && sha256sum --check --strict --quiet "$evidence/$label-files.sha256") || fail 'Tree content differs.'
    (cd -- "$root" && find -P . -type f -printf '%i\t%n\t%P\n') > "$evidence/$label-inodes.tsv"
    normalize_groups "$evidence/$label-inodes.tsv" > "$evidence/$label-actual-groups.tsv"
    cmp -- "$evidence/$label-groups.tsv" "$evidence/$label-actual-groups.tsv" || fail 'Tree hardlinks differ.'
}
exec {lock}<"$root"; flock -n "$lock" || fail 'Root is in use.'
check_tree base
phase=authenticate
# Authenticate every archive before modifying the fresh compiler root.
declare -A files=() sigs=() seen=()
while IFS=$'\t' read -r pkg archive sig extra; do
    [[ $pkg =~ ^[A-Za-z0-9_.+-]+$ && -z $extra && -z ${seen[$pkg]+yes} ]] || fail 'Invalid package-location record.'
    seen[$pkg]=1; files[$pkg]=$archive; sigs[$pkg]=$sig
done < "$locations"
while IFS=$'\t' read -r pkg filename digest sigdigest url extra; do
    [[ -z $extra && -n ${files[$pkg]+yes} ]] || fail 'Missing selected package.'
    archive=${files[$pkg]}; sig=${sigs[$pkg]}
    [[ ${archive##*/} == "$filename" && $sig == "$archive.sig" ]] || fail 'Package name differs.'
    for f in "$archive" "$sig"; do [[ $f == /* && -f $f && ! -L $f && $(realpath -e -- "$f") == "$f" && $f != "$root/"* && $f != "$run/"* ]] || fail 'Unexpected archive location.'; done
    printf '%s  %s\n' "$digest" "$archive" "$sigdigest" "$sig" | sha256sum --check --strict --quiet
    status="$evidence/$pkg.signature.tsv"
    gpg --no-options --homedir "$trust" --no-default-keyring --keyring "$trust/$keyring" --batch --no-autostart --no-auto-key-retrieve --no-auto-check-trustdb --trust-model pgp --status-fd 1 --verify "$sig" "$archive" > "$status" 2> "$evidence/$pkg.signature.log" || fail "Package authentication failed: $pkg"
    if grep -Eq '^\[GNUPG:\] (BADSIG|ERRSIG|EXPSIG|EXPKEYSIG|REVKEYSIG|KEYREVOKED|KEYEXPIRED|SIGEXPIRED|NO_PUBKEY|TRUST_UNDEFINED|TRUST_NEVER|TRUST_MARGINAL)( |$)' "$status"; then fail "Unacceptable signature: $pkg"; else [[ $? == 1 ]] || fail 'Signature status inspection failed.'; fi
    [[ $(grep -c '^\[GNUPG:\] GOODSIG ' "$status") == 1 && $(grep -c '^\[GNUPG:\] VALIDSIG ' "$status") == 1 && $(grep -Ec '^\[GNUPG:\] TRUST_(FULLY|ULTIMATE)( |$)' "$status") == 1 ]] || fail 'Trusted package signature absent.'
    tar --zstd --force-local --numeric-owner --quoting-style=literal -tvf "$archive" > "$evidence/$pkg.members"
    metadata_member=$(awk '{v=$6;sub(/^\.\//,"",v);if(v==".PKGINFO"){n++;if(substr($1,1,1)!="-"||NF!=6)bad=1;print $6}}END{exit(n!=1||bad)}' "$evidence/$pkg.members") || fail 'Package metadata missing or ambiguous.'
    tar --zstd --force-local --extract --to-stdout --file "$archive" --no-recursion --no-wildcards -- "$metadata_member" > "$evidence/$pkg.PKGINFO"
    case $pkg in edk2-shell) arch=any;; *) arch=x86_64;; esac
    version=${filename#"$pkg-"}; version=${version%-$arch.pkg.tar.zst}
    awk -F ' = ' -v n="$pkg" -v v="$version" -v a="$arch" '$1=="pkgname"{nc++;if($2!=n)bad=1}$1=="pkgver"{vc++;if($2!=v)bad=1}$1=="arch"{ac++;if($2!=a)bad=1}END{exit(bad||nc!=1||vc!=1||ac!=1)}' "$evidence/$pkg.PKGINFO" || fail "Signed package metadata differs: $pkg"
    printf '%s\t%s\tauthenticated\n' "$pkg" "$filename" >> "$evidence/package-verification.tsv"
done < "$contracts/supplement-packages.tsv"
[[ $(wc -l < "$evidence/package-verification.tsv") == 8 ]] || fail 'Supplement inventory differs.'
phase=projection
for d in usr/include/freetype2 usr/include/freetype2/freetype usr/include/freetype2/freetype/config; do
    [[ ! -e "$root/$d" && ! -L "$root/$d" && $(realpath -e -- "$root/${d%/*}") == "$root/${d%/*}" ]] || fail 'Directory collision.'
    mkdir -m 700 -- "$root/$d"
done
extract_member() {
    local pkg=$1 path=$2 dest=$3 hash=$4 mode=$5 member
    [[ ! -e $dest && ! -L $dest && $(realpath -e -- "${dest%/*}") == "${dest%/*}" ]] || fail 'Selected destination collision.'
    member=$(awk -v p="$path" '{v=$6;sub(/^\.\//,"",v);if(v==p){n++;if(substr($1,1,1)!="-"||NF!=6)bad=1;print $6}}END{exit(n!=1||bad)}' "$evidence/$pkg.members") || fail "Expected unique regular member: $path"
    tar --zstd --force-local --extract --to-stdout --file "${files[$pkg]}" --no-recursion --no-wildcards -- "$member" > "$dest"
    printf '%s  %s\n' "$hash" "$dest" | sha256sum --check --strict --quiet
    chmod "$mode" -- "$dest"
}
for pkg in freetype2 libpng; do
    manifest="$contracts/freetype.sha256"; [[ $pkg != libpng ]] || manifest="$contracts/libpng.sha256"
    while read -r hash path; do path=${path#./}; extract_member "$pkg" "$path" "$root/$path" "$hash" 600; done < "$manifest"
done
while IFS=$'\t' read -r pkg path hash mode; do extract_member "$pkg" "$path" "$root/$path" "$hash" "$mode"; done < "$contracts/optical-members.tsv"
extract_member edk2-shell usr/share/edk2-shell/x64/Shell_Full.efi "$run/inputs/Shell_Full.efi" f6f0b79435470243b6b3d2aab10f0e7c0d56d37c71906787e785163a6b7e6728 600
{
    printf 'usr/lib/libfreetype.so.6\tlibfreetype.so.6.20.7\nusr/lib/libpng16.so.16\tlibpng16.so.16.59.0\n'
    cat "$contracts/optical-aliases.tsv"
} | while IFS=$'\t' read -r path target; do
    [[ ! -e "$root/$path" && ! -L "$root/$path" && -f "$root/${path%/*}/$target" && ! -L "$root/${path%/*}/$target" ]] || fail 'Alias collision.'
    ln -s -- "$target" "$root/$path"
done
# Recheck archive identities after extraction; retain all verification records.
while IFS=$'\t' read -r pkg filename digest sigdigest url extra; do printf '%s  %s\n' "$digest" "${files[$pkg]}" "$sigdigest" "${sigs[$pkg]}" | sha256sum --check --strict --quiet; done < "$contracts/supplement-packages.tsv"
check_tree complete
phase=fresh-extended-root-complete
printf 'Extended fresh root and separately authenticated external EFI shell produced.\n'
