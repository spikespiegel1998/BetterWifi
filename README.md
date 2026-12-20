# BetterWifi

Save several Wi-Fi networks, and your cable setup, on a PS4 running GoldHEN and switch between them.

![Main screen](screenshots/main.png)

![Set a DNS from the main screen](screenshots/set-dns.png)

![Options menu](screenshots/options.png)

![What's new in an update](screenshots/whats-new.png)

**Firmware:** tested on 12.50. A user reports it works on 14.02. One user on 13.52 reported their console shutting off; the cause isn't known yet.

## Features
- **Wired (LAN cable) entry:** save your cable setup with its own DNS and switch between the cable and any saved Wi-Fi network without retyping a password. Saving the cable doesn't touch your saved Wi-Fi
- Looks like the PS4's own Settings screens
- Smooth, light drawing: the screen is only redrawn when something changes
- Keeps everything in one folder, `/data/BetterWifi/`. Older loose files in `/data` are moved there on first launch
- Tells you when a newer release is on GitHub (it contacts GitHub when it opens), shows what's new in it, and can download it to `/data/pkg/` for you to install
- Shows what's new the first time you open a new version, with a QR code to the feedback/bug-report form so you don't have to type it in
- Forget a network: removes it from the list, and from the PS4 if that's the one it's set up on
- nanoDNS preset (127.0.0.1) for people running the [nanoDNS](https://github.com/drakmor/nanoDNS) payload
- Save up to 10 networks, including IP, DNS and proxy settings
- Give saved networks your own names
- Star favorites to pin them to the top
- Signal bars and 2.4 / 5 GHz labels from a live scan
- Add a WPA/WPA2 network from the app with an on-screen keyboard
- Goes back to the previous network if a connection fails
- Optional DNS presets that block PlayStation Network

![Add a network](screenshots/add.png)
![Keyboard](screenshots/keyboard.png)

## Before you use it
- **It writes to the PS4's system settings registry.** Write down your Wi-Fi details first. Use at your own risk.
- **Passwords are stored unencrypted** in `/data/BetterWifi/profiles.bin` and `/data/BetterWifi/undo.bin`. Don't share those files.
- It uses undocumented system calls for scanning and reconnecting. It may not work on every firmware.
- DNS presets are third-party servers. Whoever runs one can see your lookups, and blocking is not guaranteed. Keep automatic updates off too.

**Tested on:** firmware `12.50`, GoldHEN `v2.4b18.14`. One console only.

## Install
1. Download the `.pkg` from Releases.
2. Copy it to `/data/pkg/` over FTP, or to a USB drive.
3. With GoldHEN loaded: Settings > Debug Settings > Game > Package Installer.

## Controls
| Button | Action |
|---|---|
| Cross | Switch to the selected network. Right after Left / Right, sets that DNS on the current network |
| Square | Save the network the PS4 is set up on now |
| Triangle | Favorite / unfavorite |
| Left / Right | Choose DNS preset |
| R1 | Add a network |
| Options | Open the menu: rename, custom primary and secondary DNS, forget Wi-Fi |
| R3 (click the right stick) | Check for updates. When a newer one is out, it shows what's new, then you can download it |

On the keyboard: L3 capitals, R3 symbols, L2 show/hide, Options connect.

## Known limits
- The Wired entry is new and has been tested only against a simulation, not yet on a console with a cable. It keeps the connection type, IP, DNS and proxy. Link speed and MTU stay as set in PS4 Settings. To save it: plug in the cable, let the PS4 connect, open BetterWifi and press Square.
- No open, hidden, WEP or username-based (enterprise) networks from the app. Set those up in PS4 Settings, then press Square.
- One crash (CE-34878-0) happened during scan testing and its cause was never found. If the app crashes while scanning, please report it.

## Report a bug

Something broken, or an idea? Fill in the [BetterWifi report form](https://docs.google.com/forms/d/e/1FAIpQLSexTwfYMZK7fkOGeIKo--qV6M7yZkGjUGY9vdnPcn91Da57Og/viewform). You don't need an account. Please include your PS4 firmware version and what you were doing.

## Build
Install the [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain), set `OO_PS4_TOOLCHAIN`, then run `make`.

## Credits
- [OpenOrbis](https://github.com/OpenOrbis): toolchain and graphics sample code (GPL-3.0)
- [GoldHEN](https://github.com/GoldHEN/GoldHEN_Plugins_SDK): syscall interface (MIT)
- [oct0xor](https://github.com/oct0xor/ps4_registry_editor): PS4 registry key IDs
- Fira Sans font (SIL Open Font License, see assets/fonts/OFL-FiraSans.txt)

Built with help from Claude, an AI model by Anthropic.

## License
GPL-3.0
