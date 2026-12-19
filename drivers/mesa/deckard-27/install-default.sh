#!/bin/bash
# Install and select the Valve-source Pi driver on a mounted Command image.
set -euo pipefail
(( $# == 2 )) || { echo "usage: $0 mounted-command-root driver-archive|--installed" >&2; exit 2; }
root=$(realpath "$1"); here=$(cd "$(dirname "$0")" && pwd); components=$(realpath "$here/../..")
[[ $root != / ]] && grep -Eq '^ID="?steamos"?$' "$root/usr/lib/os-release" || exit 1
if [[ $2 == --installed ]]; then
    prefix="$root/opt/command-os/mesa27"
    [[ -d $prefix && ! -L $prefix && -f $prefix/.archive-sha256 && $(cat "$prefix/.archive-sha256") == "$(cut -d' ' -f1 "$here/receipts/archive.sha256")" ]] || {
        echo 'The image does not contain the verified Mesa 27 payload. Place its driver archive in the staging directory.' >&2; exit 1;
    }
    test -f "$prefix/lib/libdisplay-info.so.2" && test -f "$prefix/lib/libgallium-27.0.0-devel.so" || exit 1
else
    bash "$here/install-private.sh" "$root" "$2"
fi
p="$root/opt/command-os/graphics"; recovery="$p/recovery"; libs=/opt/command-os/pi-gpu/usr/lib/aarch64-linux-gnu
test -f "$root$libs/libvulkan_broadcom.so"
test -d "$root/usr/local/lib/command-os/pi-client-libs"
mkdir -p "$recovery/lib" "$recovery/share/vulkan/icd.d" "$recovery/share/glvnd/egl_vendor.d"
cp -a "$root/usr/local/lib/command-os/pi-client-libs/." "$recovery/lib/"
ln -sfn "$libs/dri" "$recovery/lib/dri"
ln -sfn "$libs/gbm" "$recovery/lib/gbm"
install -D -m 0644 "$here/integration/graphics-env.sh" "$p/env.sh"
install -D -m 0755 "$here/integration/command-os-graphics" "$root/usr/local/bin/command-os-graphics"
install -D -m 0755 "$here/integration/command-os-set-graphics" "$root/usr/local/sbin/command-os-set-graphics"
install -D -m 0755 "$here/integration/user-environment" "$root/usr/lib/systemd/user-environment-generators/75-command-os-graphics"
install -D -m 0755 "$components/gaming/overlay/usr/local/bin/command-os-gpu-client" "$root/usr/local/bin/command-os-gpu-client"
install -D -m 0755 "$components/omarchy/files/command-omarchy-session" "$root/usr/bin/command-omarchy-session"
install -d "$root/etc/profile.d" "$root/etc/ld.so.conf.d"
printf '%s\n' '. /opt/command-os/graphics/env.sh' >"$root/etc/profile.d/01-command-os-graphics.sh"
printf '%s\n' /opt/command-os/graphics/current/lib >"$root/etc/ld.so.conf.d/00-command-os-graphics.conf"
python3 - "$root" <<'PY'
from pathlib import Path
import json,sys
root=Path(sys.argv[1]); recovery=Path('opt/command-os/graphics/recovery')
primary=root/'opt/command-os/mesa27/share/vulkan/icd.d/broadcom_icd.aarch64.json'
for where, library, api in [
    (recovery/'share/vulkan/icd.d/broadcom_icd.aarch64.json','../../../lib/libvulkan_broadcom.so','1.3.354'),
    (recovery/'share/glvnd/egl_vendor.d/50_mesa.json','libEGL_mesa.so.0',None),
    (Path('usr/share/vulkan/icd.d/command-os-broadcom.aarch64.json'),'/opt/command-os/graphics/current/lib/libvulkan_broadcom.so',
     min('1.3.354',json.loads(primary.read_text())['ICD']['api_version'],key=lambda s:tuple(map(int,s.split('.'))))),
    (Path('usr/share/glvnd/egl_vendor.d/10_command_os_broadcom.json'),'/opt/command-os/graphics/current/lib/libEGL_mesa.so.0',None)]:
    icd={'library_path':library}
    if api: icd.update(api_version=api,library_arch='64')
    dest=root/where; dest.parent.mkdir(parents=True,exist_ok=True)
    dest.write_text(json.dumps({'file_format_version':'1.0.1' if api else '1.0.0','ICD':icd},indent=2)+'\n')
PY
chroot "$root" /usr/local/sbin/command-os-set-graphics 27
