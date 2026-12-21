#!/bin/bash
# Match the selected public certificate to the actual complete linked trust list.
set -Eeuo pipefail
umask 077
export LC_ALL=C PATH=/usr/bin:/bin
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
[[ $# == 6 && -f $4 && ! -L $4 && -f $5 && ! -L $5 && -d $6 && ! -L $6 ]] || fail 'Expected PEM, PEM/DER identities, linked ELF, emitted DER and private scratch.'
readonly pem=$1 pem_hash=$2 der_hash=$3 elf=$4 der=$5
readonly here=$(realpath -e -- "$(dirname -- "${BASH_SOURCE[0]}")")
cn=$(/usr/bin/bash "$here/verify-module-certificate.sh" "$pem" "$pem_hash" "$der_hash" "$6")
printf '%s  %s\n' "$der_hash" "$der" | sha256sum --check --strict --quiet
openssl x509 -in "$pem" -outform DER | cmp -- - "$der" || fail 'Selected PEM does not match emitted kernel certificate.'
tmp=$(mktemp -d -- "$6/linked-certificate.XXXXXXXX")
trap 'rc=$?; rm -f -- "$tmp/sections.txt" "$tmp/symbols.txt"; rmdir -- "$tmp" || rc=1; exit "$rc"' EXIT
readelf -W -S "$elf" > "$tmp/sections.txt"
section_by_index() {
    local index=$1 report=$2
    awk -v idx="$index" '{s=$0;if(!match(s,/^[[:space:]]*\[[[:space:]]*[0-9]+\]/))next;i=substr(s,RSTART,RLENGTH);gsub(/[^0-9]/,"",i);if(i+0!=idx+0)next;sub(/^[[:space:]]*\[[[:space:]]*[0-9]+\][[:space:]]*/,"",s);split(s,a,/[[:space:]]+/);if(a[2]!="PROGBITS")bad=1;print a[1],a[3],a[4],a[5];n++} END{exit(bad||n!=1)}' "$report"
}
readelf -W -s "$elf" | awk '$NF=="__module_cert_start"||$NF=="__module_cert_end"||$NF=="__cert_list_start"||$NF=="__cert_list_end"{print}' > "$tmp/symbols.txt"
symbol() { awk -v n="$1" '$NF==n {if($7!~/^[0-9]+$/)bad=1;print $2,$7;k++} END{exit(bad||k!=1)}' "$tmp/symbols.txt"; }
start_row=$(symbol __module_cert_start); end_row=$(symbol __module_cert_end)
[[ $(symbol __cert_list_start) == "$start_row" && $(symbol __cert_list_end) == "$end_row" ]] || fail 'Complete linked trust-list extent differs from selected module certificate.'
read -r start_addr index <<< "$start_row"; read -r end_addr end_index <<< "$end_row"
[[ $index == "$end_index" && $start_addr =~ ^[0-9A-Fa-f]{1,16}$ && $end_addr =~ ^[0-9A-Fa-f]{1,16}$ ]] || fail 'Invalid linked certificate symbol extent.'
row=$(section_by_index "$index" "$tmp/sections.txt") || fail 'Cannot map linked certificate symbols.'
read -r section addr off len <<< "$row"
[[ $addr =~ ^[0-9A-Fa-f]{1,16}$ && $off =~ ^[0-9A-Fa-f]{1,12}$ && $len =~ ^[0-9A-Fa-f]{1,12}$ ]] || fail 'Invalid containing section extent.'
relative=$((16#$start_addr-16#$addr)); length=$((16#$end_addr-16#$start_addr)); sect_len=$((16#$len)); offset=$((16#$off+relative)); size=$(stat -c %s "$elf")
((relative>=0 && length>0 && relative<=sect_len && length<=sect_len-relative && offset>=0 && offset<=size && length<=size-offset && length==$(stat -c %s "$der"))) || fail 'Linked certificate extent differs.'
dd if="$elf" iflag=skip_bytes,count_bytes skip="$offset" count="$length" status=none | cmp -- - "$der" || fail 'Actual linked certificate bytes differ.'
printf 'linked_certificate_section\t%s\nlinked_certificate_bytes\t%d\nlinked_certificate_comparison\texact-selected-DER-complete-list\n' "$section" "$length" >&2
printf '%s\n' "$cn"
