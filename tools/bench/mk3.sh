#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
id=${3:?supply image, SHA256 and Mk3 serial}
[[ $id =~ ^[0-9A-Fa-f]{12}$ && $2 =~ ^[0-9a-f]{64}$ ]]
image=$(realpath -e "$1")
disk=/dev/disk/by-id/usb-RM_TX16SMK3Radio_$id-0:1
serial=/dev/serial/by-id/usb-OpenTX_RadioMaster_TX16S_MK3_Serial_Port_$id-if00
mountpoint=$(mktemp -d)
exec 9>"$here/mk3-lifecycle.lock"
flock -n 9
if test -c "$serial"; then
  test ! -b "$disk"
elif test -b "$disk"; then
  printf 'Mk3 already entered UF2; checking its identity before writing.\n'
else
  printf 'Mk3 USB CLI and UF2 drive are both absent.\n' >&2
  exit 1
fi
test "$(sha256sum < "$image" | cut -d' ' -f1)" = "$2"
rev=$(python3 "$here/verify-mk3.py" "$image")
sha256sum "$image"
sudo -n true
cleanup() {
  if findmnt -rn -M "$mountpoint" >/dev/null; then sudo -n umount "$mountpoint"; fi
}
trap 'cleanup; rmdir "$mountpoint"' EXIT
wait_device() {
  local kind=$1 path=$2
  for ((attempt=0; attempt<150; ++attempt)); do
    test "$kind" "$path" && return 0
    sleep 0.2
  done
  printf 'Timed out waiting for %s\n' "$path" >&2
  return 1
}
radio_query() {
  python3 - "$serial" "$1" "$2" <<'PY'
import re
import sys
import time

import serial

path, command, expected = sys.argv[1:]
with serial.Serial(path, 115200, timeout=0.2, exclusive=True) as port:
    port.reset_input_buffer()
    port.write((command + '\n').encode())
    deadline = time.monotonic() + 5
    output = bytearray()
    while time.monotonic() < deadline:
        try:
            output.extend(port.read(1) + port.read(port.in_waiting))
        except serial.SerialException:
            if command == 'reboot uf2':
                print('USB CLI detached after reboot uf2; checking UF2 identity next')
                break
            raise
        if re.search(expected.encode(), output):
            print(output.decode(errors='replace').strip())
            break
    else:
        raise SystemExit(f'CLI did not confirm {command!r}: {output[-300:]!r}')
PY
}
if test -c "$serial"; then radio_query 'set bench' 'model=MODEL01 usb_serial=1 vcp_cli=1 throttle_warning=0'; radio_query 'reboot uf2' 'Rebooting into UF2'; fi
wait_device -b "$disk"
props=$(udevadm info -q property -n "$(realpath -e "$disk")")
grep -x 'ID_FS_LABEL=EDGETX_UF2' <<<"$props"
grep -Fx "ID_SERIAL_SHORT=$id" <<<"$props"
sudo -n mount -t vfat -o rw,nodev,nosuid,noexec "$disk" "$mountpoint"
tr -d '\r' < "$mountpoint/INFO_UF2.TXT" | grep -x 'Board-ID: tx16smk3'
sudo -n cp "$image" "$mountpoint/UPDATE.UF2"
sudo -n sync -f "$mountpoint"
cleanup
printf 'UF2 copy flushed. Waiting for USB CLI.\n'
wait_device -c "$serial"
test ! -b "$disk"
radio_query 'probe version' "render $rev LVGL "
radio_query 'set bench' 'model=MODEL01 usb_serial=1 vcp_cli=1 throttle_warning=0'
