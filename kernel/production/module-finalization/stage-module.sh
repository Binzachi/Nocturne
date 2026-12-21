#!/usr/bin/env bash
set -euo pipefail
umask 077
export LC_ALL=C PATH=/usr/bin:/bin
input=$1 output=$2 signer=$3 key=$4 cert=$5 public=$6 release=$7 scratch=$8 modinfo_tool=$9
expected_cn=${10}
shift 10
[[ $expected_cn =~ ^[A-Za-z0-9][A-Za-z0-9._+\ -]*$ && $expected_cn != *' ' && ${#expected_cn} -le 64 ]] || exit 1
[[ "$output" == *.ko.zst ]] || exit 1
raw=${output%.zst}
mkdir -p -- "${raw%/*}"
[[ ! -e "$raw" && ! -L "$raw" && ! -e "$output" && ! -L "$output" ]]
cp -- "$input" "$raw"
/usr/bin/strip --strip-debug "$raw"
unsigned_hash=$(sha256sum < "$raw")
"$signer" sha512 "$key" "$cert" "$raw"
/usr/bin/zstd "$@" "$raw"
[[ -f "$output" && ! -L "$output" && ! -e "$raw" ]]
work=$(mktemp -d -- "$scratch/verify.XXXXXXXX")
cleanup() { rm -f -- "$work/module.raw" "$work/signature.der" "$work/marker"; rmdir -- "$work"; }
trap cleanup EXIT
printf '~Module signature appended~\n' > "$work/marker"
/usr/bin/zstd -q -d -c -- "$output" > "$work/module.raw"
size=$(stat -c %s -- "$work/module.raw")
(( size > 40 ))
tail -c 28 -- "$work/module.raw" | cmp -s -- "$work/marker" -
header=$((size-40))
octets=$(od -An -v -tu1 -j "$header" -N 12 -- "$work/module.raw")
read -r -a field <<< "$octets"
(( ${#field[@]} == 12 ))
(( field[0]==0 && field[1]==0 && field[2]==2 && field[3]==0 && field[4]==0 && field[5]==0 && field[6]==0 && field[7]==0 ))
siglen=$(( (field[8]<<24) | (field[9]<<16) | (field[10]<<8) | field[11] ))
(( siglen > 0 && siglen < header ))
unsigned=$((header-siglen))
dd if="$work/module.raw" of="$work/signature.der" iflag=skip_bytes,count_bytes skip="$unsigned" count="$siglen" status=none
[[ $(stat -c %s -- "$work/signature.der") == "$siglen" ]]
truncate -s "$unsigned" -- "$work/module.raw"
[[ $(sha256sum < "$work/module.raw") == "$unsigned_hash" ]]
/usr/bin/openssl cms -verify -binary -inform DER -in "$work/signature.der" -content "$work/module.raw" -certfile "$public" -nointern -noverify -out /dev/null
metadata=$("$modinfo_tool" "$output")
printf '%s\n' "$metadata" | awk -v r="$release" -v expected_cn="$expected_cn" '
 /^vermagic:[[:space:]]*/{sub(/^vermagic:[[:space:]]*/, "");v=$0}
 /^sig_id:[[:space:]]*/{sub(/^sig_id:[[:space:]]*/, "");id=$0}
 /^signer:[[:space:]]*/{sub(/^signer:[[:space:]]*/, "");s=$0}
 /^sig_key:[[:space:]]*/{sub(/^sig_key:[[:space:]]*/, "");k=$0}
 /^sig_hashalgo:[[:space:]]*/{sub(/^sig_hashalgo:[[:space:]]*/, "");h=$0}
 END{if(index(v,r" ")!=1 || id!="PKCS#7" || s!=expected_cn || k=="" || h!="sha512") exit 1}'
printf 'VERIFIED_MODULE\t%s\n' "$output"
