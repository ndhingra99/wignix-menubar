# wignix-menubar

A fork of [helloSystem/Menu](https://github.com/helloSystem/Menu), the Qt
menu bar, with the changes WigNix ships in its Window Maker desktop.

Based on helloSystem/Menu at `1280014`. The commits on top are:

- **Build on Linux** — drops the KF5Baloo dependency and the platform bits
  not needed on Linux.
- **Full-disk warning** — fires once per volume per session and leaves
  volumes mounted under `/mnt`, `/media` and `/run/media` alone.
- **WiFi menu** — drives `wpa_supplicant` over its control socket instead
  of `wpa_cli`, so passphrases never appear in a process's arguments.
  SSIDs are shown from `wpa_supplicant`'s escaped form and set as hex, so
  any byte in a name works. A hard rfkill block shows "WiFi off" and does
  not scan. Adds a "Hidden network…" entry with the chosen security.

`packaging/` holds the files WigNix installs alongside it: the
`wignix-menu` launcher (runs the menu bar with the WigNix stylesheet),
`wignix-menu.qss` and the `wignix-netconf` network helper the menu bar runs
through sudo.

The xbps-src template that builds it is in `wignix-packages`
(`srcpkgs/wignix-menu`).
