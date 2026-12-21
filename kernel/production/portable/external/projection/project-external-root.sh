#!/usr/bin/env bash
# External-tool archive projection. CMake/Ninja remain the Nocturne producers.
# No package installation, native file capture, compiler/kernel compilation,
# signing, VM execution, network acquisition, or repository modification.
set -Eeuo pipefail
umask 077
export LC_ALL=C PATH=/usr/bin:/bin
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
[[ $# == 5 && ( $1 == --authorize-bootstrap-projection || $1 == --authorize-production-package-extension ) ]] || fail 'Usage: project-external-root.sh PHASE PACKAGE_LOCATIONS PUBLIC_TRUST_DIR ROOT NEW_EVIDENCE'
(( EUID != 0 )) || fail 'Run unprivileged.'
for tool in realpath stat sha256sum awk sort cmp find tar zstd gpg mkdir ln chmod xargs flock grep wc dirname cut; do
    command -v "$tool" >/dev/null || fail "Missing required external utility: $tool"
done
readonly bundle=$(realpath -e -- "$(dirname -- "${BASH_SOURCE[0]}")")
readonly locations=$(realpath -e -- "$2") trust=$(realpath -e -- "$3")
readonly root=$4 evidence=$5
readonly phase=$([[ $1 == --authorize-bootstrap-projection ]] && printf bootstrap || printf production)
canonical_dir() { [[ -d $1 && ! -L $1 && -O $1 && $(realpath -e -- "$1") == "$1" ]]; }
new_path() {
    [[ $1 == /* && $1 != */ && ! -e $1 && ! -L $1 && ${1##*/} =~ ^[A-Za-z0-9_.+-]+$ && ${1##*/} != . && ${1##*/} != .. ]] && canonical_dir "${1%/*}"
}
[[ -f $locations && ! -L $2 && -O $locations && $(realpath -e -- "$2") == "$locations" ]] || fail 'Unexpected explicit package-location file.'
canonical_dir "$trust" && [[ $(stat -c %a -- "$trust") == 700 ]] || fail 'Unexpected public verification directory.'
keyring=
for name in pubring.gpg pubring.kbx; do
    if [[ -e "$trust/$name" ]]; then [[ -z $keyring ]] || fail 'Ambiguous public keyring.'; keyring=$name; fi
done
[[ -n $keyring ]] || fail 'Public package verification keyring missing.'
for file in "$trust/$keyring" "$trust/trustdb.gpg"; do
    [[ -f $file && ! -L $file && -O $file && $(realpath -e -- "$file") == "$file" && $(stat -c %a -- "$file") == 600 ]] || fail 'Unexpected public verification input.'
done
# The caller supplies only public verification material. Do not read private-key directories.
[[ ! -e "$trust/private-keys-v1.d" && ! -e "$trust/secring.gpg" ]] || fail 'Public verification directory contains private-key material.'
new_path "$evidence" || fail 'Evidence destination must be new and owner controlled.'
if [[ $phase == bootstrap ]]; then new_path "$root" || fail 'Bootstrap destination must be new and owner controlled.'; else canonical_dir "$root" || fail 'Missing existing bootstrap projection.'; fi
for p in "$root" "$evidence"; do
    [[ $p != "$bundle" && $p != "$bundle/"* && $bundle != "$p/"* && $p != "$trust" && $p != "$trust/"* && $trust != "$p/"* && $locations != "$p/"* ]] || fail 'Overlapping protected and output paths.'
done
[[ $root != "$evidence" && $root != "$evidence/"* && $evidence != "$root/"* ]] || fail 'Output and evidence overlap.'
(cd -- "$bundle" && sha256sum --check --strict --quiet SHA256SUMS) || fail 'Projection input bundle differs.'
mkdir -m 700 -- "$evidence"
state=preflight
trap 'rc=$?; printf "phase\t%s\nstate\t%s\nexit_status\t%s\n" "$phase" "$state" "$rc" > "$evidence/status.tsv"; if ((rc!=0)); then printf "STOP: %s / %s; retained %s\n" "$phase" "$state" "$evidence" >&2; fi; exit "$rc"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
readonly contract="$bundle/projection.tsv" package_contract="$bundle/packages.tsv"
# Validate all declared path/type/mode/hash/alias relationships, prior to extraction.
awk -F '\t' '
function safe(p){return p=="." || (p!~/^\// && p!~/\/$/ && p!~/\/\// && p!~/(^|\/)\.\.?($|\/)/ && p!~/[[:space:][:cntrl:]\\]/)}
function hex(s){return length(s)==64 && s~/^[0-9a-f]+$/}
NR==1{if($0!="phase\ttype\tmode\tpath\tsha256\tlink_target\thardlink_target\tpackage\torigin")exit 1;next}
{if(NF!=9||($1!="bootstrap"&&$1!="production")||!safe($4)||seen[$4]++||$3!~/^[0-7][0-7][0-7]$/)bad=1
 if($2=="f"){if(!hex($5)||$6!="-"||$8!~/^[A-Za-z0-9_.+-]+$/||($7!="-"&&!safe($7)))bad=1}
 else if($2=="d"){if($5!="-"||$6!="-"||$7!="-"||$8!="-")bad=1}
 else if($2=="l"){if($3!="777"||$5!="-"||$6=="-"||$6~/^\/|[[:space:][:cntrl:]\\]/||$7!="-")bad=1}
 else bad=1
 types[$4]=$2;phases[$4]=$1;links[$4]=$7;hash[$4]=$5;mode[$4]=$3;pkg[$4]=$8;count[$1 FS $2]++
}
END{for(p in types){if(p!="."){q=p;if(!sub(/\/[^\/]+$/,"",q))q=".";if(types[q]!="d"||(phases[p]=="bootstrap"&&phases[q]!="bootstrap"))bad=1}
 if(links[p]!="-"&&(types[links[p]]!="f"||links[links[p]]!="-"||hash[p]!=hash[links[p]]||mode[p]!=mode[links[p]]||pkg[p]!=pkg[links[p]]||phases[p]!=phases[links[p]]))bad=1}
 exit(bad||types["."]!="d"||count["bootstrap" FS "f"]!=4124||count["bootstrap" FS "d"]!=182||count["bootstrap" FS "l"]!=103||count["production" FS "f"]!=3793||count["production" FS "d"]!=393||count["production" FS "l"]!=27)}' "$contract" || fail 'Invalid external projection contract.'
# Build one manifest of explicit archive locations. Native historical receipts are not needed.
declare -A archives=() signatures=() filenames=() archive_hash=() signature_hash=()
while IFS=$'\t' read -r pkg archive sig extra; do
    [[ $pkg =~ ^[A-Za-z0-9_.+-]+$ && -z $extra && -z ${archives[$pkg]+present} && $archive == /* && $sig == "$archive.sig" ]] || fail 'Invalid package-location record.'
    archives[$pkg]=$archive; signatures[$pkg]=$sig
done < "$locations"
while IFS=$'\t' read -r pkg filename digest sigdigest url extra; do
    [[ $pkg == package ]] && continue
    [[ $pkg =~ ^[A-Za-z0-9_.+-]+$ && $filename == "$pkg-"*'-x86_64.pkg.tar.zst' && $filename != */* && $digest =~ ^[0-9a-f]{64}$ && $sigdigest =~ ^[0-9a-f]{64}$ && -z $extra && -z ${filenames[$pkg]+present} ]] || fail 'Invalid pinned package record.'
    [[ -n ${archives[$pkg]+present} && ${archives[$pkg]##*/} == "$filename" ]] || fail "Missing exact package location: $pkg"
    filenames[$pkg]=$filename; archive_hash[$pkg]=$digest; signature_hash[$pkg]=$sigdigest
done < "$package_contract"
[[ ${#filenames[@]} == 70 && ${#archives[@]} == 70 ]] || fail 'Package inventory differs.'
# Derive expected manifests only for the selected phase; they are evidence, not new production inputs.
make_expected() {
    local scope=$1 prefix=$2
    awk -F '\t' -v s="$scope" 'NR>1&&(s=="all"||$1==s)&&$2=="f"{print $5 "  " ($4=="."?".":"./"$4)}' "$contract" | sort -k2,2 > "$evidence/$prefix-files.sha256"
    awk -F '\t' -v s="$scope" 'NR>1&&(s=="all"||$1==s){print $2 "\t" $3 "\t" ($4=="."?".":"./"$4) "\t" ($6=="-"?"":$6)}' "$contract" | sort > "$evidence/$prefix-layout.tsv"
}
verify_tree() {
    local scope=$1 label=$2
    make_expected "$scope" "$label-expected"
    (cd -- "$root" && find -P . -printf '%y\t%m\t%p\t%l\n' | sort) > "$evidence/$label-actual-layout.tsv"
    cmp -- "$evidence/$label-expected-layout.tsv" "$evidence/$label-actual-layout.tsv" || fail "Unexpected root topology: $label"
    (cd -- "$root" && sha256sum --check --strict --quiet "$evidence/$label-expected-files.sha256") || fail "Root bytes differ: $label"
    # Verify each expected hardlink group, absence of unintended shared inodes,
    # and absence of links from the fresh root to an external regular file.
    (cd -- "$root" && find -P . -type f -printf '%i\t%n\t%P\n') > "$evidence/$label-inodes.tsv"
    awk -F '\t' -v s="$scope" 'FNR==NR{if(FNR>1&&(s=="all"||$1==s)&&$2=="f"){g[$4]=($7=="-"?$4:$7);members[g[$4]]++}next}
      {p=$3;k=g[p];if(!(p in g)||seen[p]++||$2!=members[k]||(k in ino&&ino[k]!=$1)||($1 in group&&group[$1]!=k))bad=1;ino[k]=$1;group[$1]=k;n++}
      END{for(p in g)if(!seen[p])bad=1;exit bad}' "$contract" "$evidence/$label-inodes.tsv" || fail "Root hardlink topology differs: $label"
    while IFS=$'\t' read -r kind mode path target; do
        [[ $kind == l ]] || continue
        resolved=$(realpath -e -- "$root/$path") || fail "Unresolved recorded alias: $path"
        [[ $resolved == "$root" || $resolved == "$root/"* ]] || fail "Alias leaves private root: $path"
    done < "$evidence/$label-expected-layout.tsv"
    [[ -z $(find -P "$root" ! -uid "$EUID" -print -quit) ]] || fail 'Unexpected root ownership.'
    printf '%s\t%s\n' "$label" match >> "$evidence/verification.tsv"
}
state=prepare-root
if [[ $phase == bootstrap ]]; then mkdir -m 700 -- "$root"; fi
exec {root_lock}<"$root"; flock -n "$root_lock" || fail 'Output root is in use.'
if [[ $phase == production ]]; then verify_tree bootstrap pre-extension; fi
# Exact directory membership precedes regular-file extraction; no package links
# are extracted. All destination parents are recorded directories.
while IFS= read -r path; do
    [[ $path == . ]] && continue
    [[ ! -e "$root/$path" && ! -L "$root/$path" ]] || fail "Unexpected directory collision: $path"
    parent=$root; if [[ $path == */* ]]; then parent="$root/${path%/*}"; fi
    [[ -d $parent && ! -L $parent && $(realpath -e -- "$parent") == "$parent" ]] || fail "Directory parent differs: $path"
    mkdir -m 700 -- "$root/$path"
done < <(awk -F '\t' -v p="$phase" 'NR>1&&$1==p&&$2=="d"{print $4}' "$contract" | sort)
state=project-packages
mkdir -m 700 -- "$evidence/signatures" "$evidence/selections"
: > "$evidence/package-verification.tsv"
# Each selected file is extracted once per phase, with its original archive
# spelling and only regular/hardlink members admitted. Archive hashes and
# detached signatures are independently checked before extraction.
while IFS= read -r pkg; do
    [[ -n ${filenames[$pkg]+present} ]] || fail "Unknown projection package: $pkg"
    archive=${archives[$pkg]}; sig=${signatures[$pkg]}
    for f in "$archive" "$sig"; do
        [[ -f $f && ! -L $f && -r $f && $(realpath -e -- "$f") == "$f" && $f != "$root/"* && $f != "$evidence/"* ]] || fail "Unexpected archive input: $pkg"
    done
    printf '%s  %s\n' "${archive_hash[$pkg]}" "$archive" "${signature_hash[$pkg]}" "$sig" | sha256sum --check --strict --quiet || fail "Archive or signature differs: $pkg"
    status="$evidence/signatures/$pkg.tsv"
    gpg --no-options --homedir "$trust" --no-default-keyring --keyring "$trust/$keyring" --batch --no-autostart --no-auto-key-retrieve --no-auto-check-trustdb --trust-model pgp --status-fd 1 --verify "$sig" "$archive" > "$status" 2> "$evidence/signatures/$pkg.log" || fail "Package signature failed: $pkg"
    if grep -Eq '^\[GNUPG:\] (BADSIG|ERRSIG|EXPSIG|EXPKEYSIG|REVKEYSIG|KEYREVOKED|KEYEXPIRED|SIGEXPIRED|NO_PUBKEY|TRUST_UNDEFINED|TRUST_NEVER|TRUST_MARGINAL)( |$)' "$status"; then fail "Unacceptable signature status: $pkg"; fi
    [[ $(grep -c '^\[GNUPG:\] GOODSIG ' "$status") == 1 && $(grep -c '^\[GNUPG:\] VALIDSIG ' "$status") == 1 && $(grep -Ec '^\[GNUPG:\] TRUST_(FULLY|ULTIMATE)( |$)' "$status") == 1 ]] || fail "Trusted signature not established: $pkg"
    wanted="$evidence/selections/$pkg.paths"
    awk -F '\t' -v p="$phase" -v k="$pkg" 'NR>1&&$1==p&&$2=="f"&&$8==k{print $4}' "$contract" > "$wanted"
    [[ -s $wanted ]] || fail 'Empty package projection.'
    # GNU tar verbose record: mode, numeric owner, size, date, time, name,
    # with a hardlink suffix "link to NAME". Only selected exact names count.
    # Do not select package symlinks, special entries, or out-of-set hardlinks.
    selected="$evidence/selections/$pkg.members"
    tar --zstd --force-local --numeric-owner --quoting-style=literal -tvf "$archive" |
        awk 'FNR==NR{want[$0]=1;next}{name=$6;sub(/^\.\//,"",name);if(name in want){if(seen[name]++)bad=1;kind=substr($1,1,1);if(kind=="-"){if(NF!=6)bad=1}else if(kind=="h"){t=$9;sub(/^\.\//,"",t);if(NF!=9||$7!="link"||$8!="to"||!(t in want))bad=1}else bad=1;print $6}}END{for(p in want)if(seen[p]!=1)bad=1;exit bad}' "$wanted" - > "$selected" || fail "Selected archive membership/type differs: $pkg"
    tar --zstd --force-local --extract --file "$archive" --directory "$root" --keep-old-files --no-same-owner --no-same-permissions --no-acls --no-xattrs --no-selinux --no-recursion --no-wildcards --verbatim-files-from -T "$selected" || fail "Package projection failed: $pkg"
    printf '%s\t%s\t%s\t%s\n' "$pkg" "${filenames[$pkg]}" "$(wc -l < "$selected")" authenticated-projected >> "$evidence/package-verification.tsv"
    printf 'Projected %s (%s paths)\n' "$pkg" "$(wc -l < "$selected")"
done < <(awk -F '\t' -v p="$phase" 'NR>1&&$1==p&&$2=="f"{print $8}' "$contract" | sort -u)
# Compare regular-file hashes before applying the established projection modes.
state=recorded-modes-and-aliases
awk -F '\t' -v p="$phase" 'NR>1&&$1==p&&$2=="f"{print $5 "  ./" $4}' "$contract" > "$evidence/added-files.sha256"
(cd -- "$root" && sha256sum --check --strict --quiet "$evidence/added-files.sha256") || fail 'Extracted archive bytes differ.'
for mode in 400 500 600 644 700 755; do
    (cd -- "$root" && awk -F '\t' -v p="$phase" -v m="$mode" 'NR>1&&$1==p&&($2=="f"||$2=="d")&&$3==m{printf "%s%c",($4=="."?".":"./"$4),0}' "$contract" | xargs -0 -r chmod -- "$mode") || fail 'Cannot apply recorded projection modes.'
done
while IFS=$'\t' read -r path target; do
    [[ ! -e "$root/$path" && ! -L "$root/$path" ]] || fail "Alias collision: $path"
    ln -s -- "$target" "$root/$path"
done < <(awk -F '\t' -v p="$phase" 'NR>1&&$1==p&&$2=="l"{print $4 "\t" $6}' "$contract")
state=final-verification
if [[ $phase == bootstrap ]]; then verify_tree bootstrap bootstrap; else verify_tree all external-production-root; fi
# Recheck the exact archives consumed across the extraction interval.
while IFS= read -r pkg; do
    printf '%s  %s\n' "${archive_hash[$pkg]}" "${archives[$pkg]}" "${signature_hash[$pkg]}" "${signatures[$pkg]}"
done < <(cut -f1 "$evidence/package-verification.tsv") | sha256sum --check --strict --quiet || fail 'Package input changed.'
state=projection-complete
printf '%s external projection: exact byte, mode, alias and hardlink comparison passed.\n' "$phase"
