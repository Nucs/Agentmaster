#!/bin/bash
# Create CT 903 "buildserver" on worker2: the build server's site there (buildserver/README.md, "The worker2 site").
# worker2 is the owner's second rented server (HostDZire, Mumbai; K:\source\proxmox\worker2); this is its own copy of
# worker1's site/worker/create-ct803.sh (the owner's "manual replica" of 2026-11-27: set up once, never kept in step).
# Runs on the worker2 host, detached, from the folder buildserver/site/worker.py uploads to /root/buildserver-site:
#   ssh worker2 'nohup setsid bash /root/buildserver-site/create-ct903.sh </dev/null >/root/buildserver-ct903.log 2>&1 &'
#
# What it makes, and why each choice (worker1's reasons hold unless said):
#   - A PRIVILEGED Alpine container with nesting: inside it rootful podman runs dockur's QEMU, so every Windows VM is a
#     plain KVM guest of the host's kernel.
#   - /dev/kvm and /dev/net/tun passed in with --devN (dockur's QEMU; slirp4netns's tap in each slot's namespace).
#   - The host's /proc/meminfo bind-mounted read-only at /mnt/hostproc/meminfo: the coordinator admits VMs by what the
#     whole HOST has available (TraderLab's tl-worker-2 and the desktops share it).
#   - Disks: the rootfs (Alpine, podman, 8 GiB) on drive 1's local-lvm, backed up; everything the site holds on drive 2
#     through mp0 (/mnt/drive2/data/buildserver -> /srv/buildserver, backup=0): worker2's drive 2 is "wet and temp only"
#     (the owner's split), and every build id and image can be made again.
#   - The network: 192.168.50.29 on vmbr1, worker2's home-LAN extension, gateway the host .28. worker2's link already
#     routes and proxies .29-.31 for guests (K:\source\proxmox\worker2\README.md, "The link home": link-host-rules
#     GUESTS, dock's link-w2-routes), and its internet leaves from worker2's own public address (the host masquerades
#     vmbr1's guests), DNS 1.1.1.1/9.9.9.9, so downloads never depend on the link. No change to the host's network or
#     firewall: forwarded traffic home <-> .29 and .29 -> internet already passes; nothing new from the internet does.
#   - Memory: a 112 GiB ceiling (not a reservation): the build VM is 96 GB, and the page cache of the slots' disks
#     (writeback) is charged to this container's cgroup. No swap. CPU: every thread, default cpuunits (TraderLab's
#     worker has 50, so a build wins contention 2:1).
#   - onboot, after the link (order 30).
# It installs nothing inside: worker.py's `--site worker2 provision` does. It refuses when CT 903 exists, drive 2 is not
# mounted, vmbr1 is not up, or .29 has no route on vmbr1.
#
# Exit codes: 0 created and running; 1 refused or a step failed (the log says which).
set -euo pipefail

CTID=903
TEMPLATE_NAME=alpine-3.24-default_20261105_amd64.tar.xz
TEMPLATE=local:vztmpl/$TEMPLATE_NAME
DATA=/mnt/drive2/data/buildserver
ADDRESS=192.168.50.29
GATEWAY=192.168.50.28

log() { printf '\n=== %s  %s\n' "$(date -u +%T)Z" "$*"; }

# Runs a command inside the container. Arguments: the command and its arguments. Returns: its exit status.
in_ct() { pct exec "$CTID" -- "$@"; }

if pct status "$CTID" >/dev/null 2>&1; then echo "refusing: CT $CTID exists"; exit 1; fi
mountpoint -q /mnt/drive2 || { echo "refusing: drive 2 is not mounted at /mnt/drive2"; exit 1; }
ip -4 -o addr show dev vmbr1 2>/dev/null | grep -qF " $GATEWAY/32 " || { echo "refusing: vmbr1 isn't up with $GATEWAY"; exit 1; }
ip route show "$ADDRESS" | grep -q vmbr1 || { echo "refusing: $ADDRESS has no route on vmbr1 (link-host-rules GUESTS)"; exit 1; }

log "template $TEMPLATE_NAME"
if [ ! -e "/var/lib/vz/template/cache/$TEMPLATE_NAME" ]; then
  pveam update >/dev/null
  pveam download local "$TEMPLATE_NAME"
fi

log "drive 2's folder $DATA"
install -d -m 0755 "$DATA"

log "create CT $CTID"
pct create "$CTID" "$TEMPLATE" \
  --hostname buildserver \
  --description "The build server's site on worker2: amb-coordinator, rootful podman and dockur's KVM VMs (am-build, am-e2e), the store of build ids (x...). Its data is on drive 2 (/mnt/drive2/data/buildserver). Code and runbook: buildserver/ in K:\\source\\Agentmaster (README.md, \"The worker2 site\")." \
  --tags "buildserver" \
  --unprivileged 0 --features nesting=1 \
  --memory 114688 --swap 0 \
  --rootfs local-lvm:8 \
  --mp0 "$DATA,mp=/srv/buildserver,backup=0" \
  --net0 "name=eth0,bridge=vmbr1,ip=$ADDRESS/24,gw=$GATEWAY,type=veth" \
  --nameserver "1.1.1.1 9.9.9.9" \
  --timezone Asia/Jerusalem \
  --onboot 1 --startup order=30 \
  --dev0 /dev/kvm --dev1 /dev/net/tun
# The host's own memory figures (see the header). "optional": a missing source never stops the container's start.
echo "lxc.mount.entry: /proc/meminfo mnt/hostproc/meminfo none bind,ro,optional,create=file" >> "/etc/pve/lxc/$CTID.conf"
# Capabilities: Alpine's LXC config drops mknod (crun needs it for a slot's /dev/null and /dev/kvm) and sys_resource;
# an empty drop resets the list, the second line drops everything else common.conf and Alpine's list drop.
printf '%s\n' "lxc.cap.drop: " \
  "lxc.cap.drop: audit_write ipc_owner sys_pacct sys_rawio sys_tty_config syslog wake_alarm mac_admin mac_override sys_time sys_module" \
  >> "/etc/pve/lxc/$CTID.conf"
pct start "$CTID"

log "wait for the network"
for _ in $(seq 1 30); do in_ct ping -c1 -W2 1.1.1.1 >/dev/null 2>&1 && break; sleep 2; done
in_ct ping -c1 -W2 1.1.1.1 >/dev/null
in_ct ping -c1 -W3 192.168.50.100 >/dev/null && echo "home's Technitium answers through the link"

log "facts"
in_ct sh -c 'cat /etc/alpine-release; uname -r; ls -l /dev/kvm /dev/net/tun; grep MemAvailable /mnt/hostproc/meminfo /proc/meminfo; df -h /srv/buildserver | tail -1'
pct config "$CTID"
echo "created CT $CTID"
