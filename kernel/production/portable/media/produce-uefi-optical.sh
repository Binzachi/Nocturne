#!/bin/bash
# Isolated, path-independent UEFI optical media producer. No VM or candidate execution.
set -Eeuo pipefail
umask 077
export LC_ALL=C PATH=/usr/bin:/bin TZ=UTC
fail() { printf 'STOP: %s\n' "$*" >&2; exit 1; }
phase=mount-contract
trap 'rc=$?; printf "phase\t%s\nexit_status\t%s\n" "$phase" "$rc" > /evidence/namespace-status.tsv; exit "$rc"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
[[ $# == 0 && ! -e /home && ! -e /root ]] || fail 'Unexpected media producer arguments or filesystem exposure.'
for p in /usr /etc /kernel.efi /initramfs.zst /shell.efi /contracts /produce.sh; do
    awk -v p="$p" '$5==p{n++;if($6!~/(^|,)ro(,|$)/)bad=1}END{exit(n!=1||bad)}' /proc/self/mountinfo || fail "Expected read-only input mount: $p"
done
for p in /work /evidence /tmp; do
    awk -v p="$p" '$5==p{n++;if($6!~/(^|,)rw(,|$)/)bad=1}END{exit(n!=1||bad)}' /proc/self/mountinfo || fail "Expected writable operation mount: $p"
done
readonly work=/work evidence=/evidence image=/kernel.efi initrd=/initramfs.zst firmware_shell=/shell.efi
sha256sum --check --strict /contracts/media-inputs.sha256
# The catalog entry, not the outer ISO filesystem, identifies the EFI System Partition.
verify_catalog_extent() {
    local catalog=$1 medium=$2 partition=$3 lba iso_bytes fat_bytes
    lba=$(awk '
        $1=="El"&&$2=="Torito"&&$3=="boot"&&$4=="img"&&$5==":" {
            n++; if(NF!=13||$6!=1||$7!="UEFI"||$8!="y"||$9!="none"||$10!="0x0000"||$11!="0x00"||$12!=49152||$13!~/^[1-9][0-9]{0,8}$/)bad=1;
            lba=$13
        }
        $1=="El"&&$2=="Torito"&&$3=="img"&&$4=="path"&&$5==":" {
            p++; if(NF!=7||$6!=1||$7!="/efi.img")bad=1
        }
        END{if(bad||n!=1||p!=1)exit 1;print lba}
    ' "$catalog") || fail 'Expected exactly one UEFI no-emulation catalog entry for /efi.img.'
    iso_bytes=$(stat -c %s -- "$medium") || fail 'Cannot establish ISO length.'
    fat_bytes=$(stat -c %s -- "$partition") || fail 'Cannot establish FAT length.'
    [[ $iso_bytes =~ ^[0-9]{1,12}$ && $fat_bytes == 25165824 ]] || fail 'Unexpected media lengths.'
    ((iso_bytes % 2048 == 0 && lba*2048 <= iso_bytes-fat_bytes)) || fail 'Catalog extent outside the ISO.'
    cmp -n "$fat_bytes" -i "0:$((lba*2048))" -- "$partition" "$medium" || fail 'Catalog-addressed EFI extent differs from the verified FAT image.'
    printf 'platform\tUEFI\nbootable\tyes\nemulation\tnone\npath\t/efi.img\nstart_lba_2048\t%s\nload_sectors_512\t49152\nfat_bytes\t%s\niso_bytes\t%s\nextent_comparison\texact\n' "$lba" "$fat_bytes" "$iso_bytes"
}
phase=tool-resolution
# Actual production tools execute only in the isolated reconstructed environment.
for tool in mkfs.fat mtools xorriso; do
    /usr/lib/ld-linux-x86-64.so.2 --inhibit-cache --list "/usr/bin/$tool" > "$evidence/$tool-loader.txt" 2>&1 || { cat "$evidence/$tool-loader.txt" >&2; fail "Cannot resolve private media tool: $tool"; }
    if grep -Eq 'not found|=> /work/|=> /home/|=> /tmp/' "$evidence/$tool-loader.txt"; then fail "Unresolved or unintended loader path: $tool"; else [[ $? == 1 ]] || fail 'Loader examination failed.'; fi
done
/usr/bin/objdump -f -p -- "$firmware_shell" > "$evidence/efi-shell-format.txt"
grep -Eq 'architecture: i386:x86-64' "$evidence/efi-shell-format.txt" || fail 'Firmware shell is not x86-64.'
grep -Eq 'Subsystem[[:space:]]+0*0a[[:space:]].*EFI application' "$evidence/efi-shell-format.txt" || fail 'Firmware shell is not an EFI application.'
phase=optical-construction
readonly media="$work/media" fat="$work/media/iso-tree/efi.img" iso="$work/media/boot.iso"
mkdir -m 700 -- "$media" "$media/iso-tree"
export MTOOLSRC=/dev/null
# Existing 24 MiB FAT16 El Torito method; the added payload is small.
bytes=$(( $(stat -c %s -- "$image") + $(stat -c %s -- "$initrd") + $(stat -c %s -- "$firmware_shell") ))
(( bytes < 24117248 )) || fail 'EFI files exceed conservative capacity of the established 24 MiB media.'
mkfs.fat -C -F 16 -n NOCTUSER "$fat" 24576 > "$evidence/media-creation.log" 2>&1
[[ $(stat -c %s -- "$fat") == 25165824 ]] || fail 'Unexpected EFI image size.'
mmd -i "$fat" ::/EFI
mmd -i "$fat" ::/EFI/BOOT
# Startup is on the external validation medium, never the product filesystem.
# homefilesystem is set by the external firmware shell from its loaded-image path.
cp -- /contracts/startup.nsh "$media/startup.nsh"
cp -- "$media/startup.nsh" "$evidence/startup.nsh"
mcopy -i "$fat" "$firmware_shell" ::/EFI/BOOT/BOOTX64.EFI
mcopy -i "$fat" "$image" ::/NOCTURNE.EFI
mcopy -i "$fat" "$initrd" ::/INITRAMFS.ZST
mcopy -i "$fat" "$media/startup.nsh" ::/EFI/BOOT/startup.nsh
for name in EFI/BOOT/BOOTX64.EFI NOCTURNE.EFI INITRAMFS.ZST EFI/BOOT/startup.nsh; do
    case "$name" in EFI/BOOT/BOOTX64.EFI) original=$firmware_shell;; NOCTURNE.EFI) original=$image;; INITRAMFS.ZST) original=$initrd;; EFI/BOOT/startup.nsh) original=$media/startup.nsh;; esac
    mcopy -i "$fat" "::/$name" "$work/readback"
    cmp -- "$original" "$work/readback" || fail "EFI FAT readback differs: $name"
    printf '%s  %s\n' "$(sha256sum "$work/readback" | cut -c1-64)" "$name" >> "$evidence/media-readback.sha256"
    rm -- "$work/readback"
done
phase=optical-iso-construction
xorriso -as mkisofs -R -V NOCTURNE_INDEPENDENT -e efi.img -no-emul-boot -o "$iso" "$media/iso-tree" >> "$evidence/media-creation.log" 2>&1
phase=optical-iso-created
xorriso -indev "$iso" -report_el_torito plain > "$evidence/eltorito.txt" 2>&1
phase=optical-catalog-readback
verify_catalog_extent "$evidence/eltorito.txt" "$iso" "$fat" > "$evidence/catalog-extent.tsv"
xorriso -osirrox on -indev "$iso" -extract /efi.img "$work/fat-readback.img" > "$evidence/iso-readback.log" 2>&1
cmp -- "$fat" "$work/fat-readback.img" || fail 'Optical FAT image readback differs.'
sha256sum -- "$fat" "$work/fat-readback.img" > "$evidence/fat-readback.sha256"
phase=optical-diagnostic-reconciliation
pattern='(^|[[:space:]])(warning|error|fatal|failure)[[:space:]]*:'
if grep -inE "$pattern" "$evidence/media-creation.log" "$evidence/eltorito.txt" "$evidence/iso-readback.log" > "$evidence/diagnostics.txt"; then
    cat "$evidence/diagnostics.txt"
else [[ $? == 1 ]] || fail 'Diagnostic examination failed.'; fi
known_warning=$(cat <<'NOCTURNE_USB_WARNING'
xorriso : WARNING : EFI boot equipment is provided but no directory /EFI/BOOT
xorriso : WARNING : will emerge in the ISO filesystem. A popular method to
xorriso : WARNING : prepare a USB stick on MS-Windows relies on having in the
xorriso : WARNING : ISO filesystem a copy of the EFI System Partition tree.
NOCTURNE_USB_WARNING
)
if creation_diagnostics=$(grep -iE "$pattern" "$evidence/media-creation.log"); then
    [[ $creation_diagnostics == "$known_warning" ]] || fail 'Unexpected media construction diagnostic.'
    diagnostic_disposition=exact-outer-ISO-USB-layout-warning-reconciled-optical-only
else
    [[ $? == 1 ]] || fail 'Creation diagnostic examination failed.'
    diagnostic_disposition=no-creation-diagnostics
fi
for log in "$evidence/eltorito.txt" "$evidence/iso-readback.log"; do
    if grep -inE "$pattern" "$log"; then fail "Unreconciled readback diagnostic: $log"; else [[ $? == 1 ]] || fail 'Readback diagnostic examination failed.'; fi
done
printf 'diagnostic_disposition\t%s\ncontract\tUEFI-2.11-section-13.3.2.1-El-Torito-optical-only\nUSB_compatibility\tnot-claimed\n' "$diagnostic_disposition" > "$evidence/diagnostic-disposition.tsv"
rm -- "$work/fat-readback.img" "$fat"
rmdir -- "$media/iso-tree"
chmod 400 -- "$iso"
sha256sum -- "$iso" > "$evidence/iso.sha256"
# Verify readback membership and exact input identities again before reporting.
cat "$evidence/media-readback.sha256"
sha256sum --check --strict /contracts/media-inputs.sha256
cmp -- /contracts/media-readback.sha256 "$evidence/media-readback.sha256" || fail 'Readback manifest differs.'
[[ -f "$iso" && ! -L "$iso" && -s "$iso" ]] || fail 'Optical output absent.'
phase=independent-optical-media-produced
printf 'Optical media produced; four FAT members and ISO-contained FAT image verified. No boot attempted.\n'
