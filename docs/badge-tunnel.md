<!-- SPDX-License-Identifier: GPL-3.0-only -->
# A laptop that closes its lid

The laptop runs one `autossh` parent and one `ssh` child. Its forward binds loopback ports **2222** (laptop SSH) and **4000** (badge RFC2217) on the VM. Leave that client running when you close the lid. A second launcher can report an address conflict while the first connection is healthy.

## Switch laptops

Use one laptop tunnel at a time. Both laptops use the same two VM ports.

1. Wait for the current flash operation to finish. Stop the tunnel on the first laptop.
2. Start the tunnel on the second laptop. On the VM, run `ssh -p 2222 127.0.0.1 hostname` to check the laptop name.
3. Connect the badge. Each laptop keeps its own serial log.

The VM keeps both verified Ed25519 host keys for `[127.0.0.1]:2222` in `~/.ssh/lilygo_known_hosts`. For this endpoint, use strict host key checks and set `UpdateHostKeys no`. This keeps both keys through each switch.

Use the operation ID and SHA-256 of the app on the badge. The [staging tool](../tools/field_atlas/stage_app.py) copies a missing rollback image from the VM. It checks the checksum on the laptop. The flash tool reads the installed app from the badge and checks it against that checksum before it writes.

## Recover a lost connection

Two timeouts serve different ends. The laptop client uses a server-alive check and exits on a forwarding failure. When the laptop sleeps, the VM can retain the old authenticated connection after the train network changes. On 10 December its two listeners still existed with nine minutes since the last TCP acknowledgement. A port-connect check alone could accept a connection to that stale listener.

The [VM guard](../tools/field_atlas/tunnel_guard.py) checks transport activity every 20 seconds. After two minutes of TCP silence it checks the SSH greeting on 2222. It requires both loopback forwards to belong to the same authenticated session of the current user, with no child process or other listening forward. Two failed checks on the same session and a final check of the peer acknowledgements permit release. It sends TERM through a PID file descriptor as the forwarding user. A healthy transport stays in place if laptop sshd or the USB cable alone goes away. The next laptop retry can bind both ports. Allow roughly three minutes for a dead link.

On this VM the service runs as `olie`. The kernel restricts socket-owner details, so the guard uses read-only `sudo -n /usr/bin/ss` when it needs to identify a suspect. Failed inspection leaves the session in place. The VM's SSH daemon configuration is unchanged.

```sh
systemctl --user status lily-atlas-tunnel-guard.service
journalctl --user -u lily-atlas-tunnel-guard.service --since today
```

To install the same guard on this Linux VM:

```sh
install -d ~/.local/lib/lily-atlas ~/.config/systemd/user
install -m 644 tools/field_atlas/tunnel_guard.py ~/.local/lib/lily-atlas/
install -m 644 tools/field_atlas/lily-atlas-tunnel-guard.service ~/.config/systemd/user/
systemctl --user daemon-reload
systemctl --user enable --now lily-atlas-tunnel-guard.service
```

The laptop owns the flash operation once staging and checksum verification finish. After a network gap, inspect the existing operation ID. The [USB watcher](../tools/field_atlas/watch_usb.py) checks the board's device path every 0.1 seconds and leaves the physical serial port with its owner.
