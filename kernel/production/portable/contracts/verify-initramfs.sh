#!/bin/bash
set -Eeuo pipefail
umask 077
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
cd /work/build
[[ ! -e /work/tmp/current.newc && ! -L /work/tmp/current.newc ]] || fail 'Retained raw initial filesystem already exists.'
zstd -q -d -c -- initramfs.cpio.zst > /work/tmp/current.newc
zeros() { local file=$1 offset=$2 length=$3; if ((length)); then cmp -n "$length" -i "0:$offset" -- /dev/zero "$file" || fail 'Nonzero newc padding.'; fi; }
record() {
    local file=$1 pos=$2 name=$3 total=$4 namesize name_len name_end data_end
    ((pos>=0 && pos<=total-110)) || fail 'Truncated newc header.'
    hdr=$(dd if="$file" iflag=skip_bytes,count_bytes skip="$pos" count=110 status=none)
    [[ $hdr =~ ^070701[0-9A-Fa-f]{104}$ ]] || fail 'Invalid newc header.'
    filesize=$((16#${hdr:54:8})); namesize=$((16#${hdr:94:8})); name_len=$((${#name}+1)); name_end=$((pos+110+namesize))
    ((namesize>=name_len && name_end<=total)) || fail 'Invalid newc name extent.'
    dd if="$file" iflag=skip_bytes,count_bytes skip="$((pos+110))" count="$name_len" status=none | cmp -- - <(printf '%s\0' "$name") || fail "Unexpected newc member: $name"
    data=$(((name_end+3)&~3)); data_end=$((data+filesize)); next=$(((data_end+3)&~3))
    ((data<=total && data_end>=data && next<=total)) || fail 'Invalid newc data extent.'
    zeros "$file" "$((pos+110+name_len))" "$((data-pos-110-name_len))"
    zeros "$file" "$data_end" "$((next-data_end))"
}
readonly current=/work/tmp/current.newc
total=$(stat -c %s -- "$current"); pos=0; count=0; module_count=0
while IFS=' ' read -r kind pathname a b c d e f extra; do
    [[ -z $extra && $pathname == /* && $pathname != / ]] || fail 'Unexpected member-list syntax.'
    name=${pathname#/}; record "$current" "$pos" "$name" "$total"
    case $kind in
        dir) expected_mode=$((0040000+8#$a)); expected_uid=$b; expected_gid=$c; [[ $filesize == 0 ]] || fail 'Unexpected directory data.' ;;
        nod) [[ $d == c && $filesize == 0 ]] || fail 'Unexpected node record.'; expected_mode=$((0020000+8#$a)); expected_uid=$b; expected_gid=$c; ((16#${hdr:78:8}==e && 16#${hdr:86:8}==f)) || fail 'Console device identity differs.' ;;
        file) expected_mode=$((0100000+8#$b)); expected_uid=$c; expected_gid=$d
            [[ -f $a && ! -L $a && $(stat -c %s -- "$a") == "$filesize" ]] || fail "File size differs: $name"
            cmp -n "$filesize" -i "0:$data" -- "$a" "$current" || fail "Archived file differs: $name"
            if [[ $a == /initial-module.ko.zst ]]; then ((++module_count==1 && count==15)) || fail 'Unexpected module membership.'; fi ;;
        *) fail 'Unexpected member type.' ;;
    esac
    ((16#${hdr:14:8}==expected_mode && 16#${hdr:22:8}==expected_uid && 16#${hdr:30:8}==expected_gid)) || fail "Record metadata differs: $name"
    printf '%s\t%s\texact\n' "$name" "$filesize" >> /evidence/initramfs-readback.tsv
    pos=$next; count=$((count+1))
done < /contracts/initramfs.list
((count==16 && module_count==1)) || fail 'Initial filesystem membership differs.'
record "$current" "$pos" TRAILER!!! "$total"
[[ $filesize == 0 ]] || fail 'Invalid archive trailer.'
zeros "$current" "$next" "$((total-next))"
sha256sum -- initramfs.cpio.zst > /evidence/initramfs.sha256
rm -- "$current"
