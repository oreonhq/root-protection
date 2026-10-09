#!/bin/bash

check() {
    return 0
}

depends() {
    echo "base"
    return 0
}

installkernel() {
    instmods overlay
}

install() {
    inst_multiple mount mkdir modprobe findmnt readlink grep sed
    inst_hook pre-pivot 50 "$moddir/rp-initramfs-overlay.sh"
}
