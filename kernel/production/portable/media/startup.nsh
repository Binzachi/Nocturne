echo Nocturne independent kernel validation boot
if "%homefilesystem%" == "" then
    echo STOP: Firmware shell filesystem unavailable.
else
    if exist %homefilesystem%\NOCTURNE.EFI then
        if exist %homefilesystem%\INITRAMFS.ZST then
            %homefilesystem%\NOCTURNE.EFI initrd=\INITRAMFS.ZST rdinit=/init console=tty0 module.sig_enforce=1
            echo STOP: Nocturne kernel returned to firmware.
        else
            echo STOP: Initial filesystem unavailable.
        endif
    else
        echo STOP: Nocturne kernel unavailable.
    endif
endif
