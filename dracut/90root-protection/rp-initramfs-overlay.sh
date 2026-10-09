#!/bin/sh

type getarg >/dev/null 2>&1 || . /lib/dracut-lib.sh 2>/dev/null || exit 0

log() { echo "root-protection: $*" > /dev/kmsg 2>/dev/null || true; }
bail() { log "$*"; exit 0; }

snap=$(getarg rd.orp.snapshot=)
[ -n "$snap" ] || exit 0
case "$snap" in
    ''|*[!0-9]*) bail "ignoring non-numeric rd.orp.snapshot='$snap'";;
esac

store=$(getarg rd.orp.store=)
[ -n "$store" ] || store=/var/lib/root-protection/snaps

SYSROOT=${NEWROOT:-/sysroot}
[ -d "$SYSROOT" ] || bail "no sysroot ($SYSROOT)"

lower="$SYSROOT$store/$snap/fs"
if [ ! -d "$lower" ]; then
    bail "snapshot $snap not found at $store/$snap/fs; booting live root"
fi

modprobe overlay 2>/dev/null || true

mkdir -p /run/root-protection/upper /run/root-protection/work /run/root-protection/realroot || \
    bail "cannot create overlay dirs"

mount --make-rprivate "$SYSROOT" 2>/dev/null || true
if ! mount --move "$SYSROOT" /run/root-protection/realroot; then
    bail "could not move real root aside; booting live root"
fi

lower="/run/root-protection/realroot$store/$snap/fs"
if ! mount -t overlay rp-snap \
        -o "lowerdir=$lower,upperdir=/run/root-protection/upper,workdir=/run/root-protection/work" \
        "$SYSROOT"; then
    log "overlay mount failed; restoring live root"
    mount --move /run/root-protection/realroot "$SYSROOT" 2>/dev/null
    exit 0
fi

mkdir -p "$SYSROOT/run/root-protection" 2>/dev/null || true
: > "$SYSROOT/run/root-protection/overlay-active" 2>/dev/null || true
log "booting snapshot $snap as overlay (writes are volatile)"
exit 0
