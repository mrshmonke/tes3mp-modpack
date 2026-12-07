# Big Dawg's Vvardenfell mod pack

Client plugins for a private TES3MP server. Players' launchers sync from `manifest.json`
(file hashes + load order) before starting the game. Nothing to do by hand.

## Windows installer (recommended: no download to unblock)
Step-by-step guide with troubleshooting: [WINDOWS-GUIDE.md](WINDOWS-GUIDE.md)

1. Click Start, type `PowerShell`, and open **Windows PowerShell**.
2. Paste this line and press Enter:

       [Net.ServicePointManager]::SecurityProtocol='Tls12'; irm https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/installer/windows-setup.ps1 | iex

3. Answer its questions (server password: ask the host; pick your screen). It finds Morrowind, installs TES3MP 0.8.1
   to `%USERPROFILE%\Games\TES3MP`, and puts a "Morrowind Multiplayer" icon on the desktop. Always play from that icon.

Older .exe version (antivirus may flag it): https://github.com/mrshmonke/tes3mp-modpack/raw/main/installer/Morrowind-Multiplayer-Setup.zip

## Linux (Ubuntu) installer
Open a terminal and paste:

    curl -L -o mm-setup.py https://github.com/mrshmonke/tes3mp-modpack/raw/main/installer/Morrowind-Multiplayer-Setup-Linux.py && python3 mm-setup.py

It finds Morrowind (Steam, GOG, disc or any folder you pick), asks for the server password, installs TES3MP 0.8.1 to ~/Games/TES3MP, and adds
"Morrowind Multiplayer" to your apps menu. Always start the game from that, so mods and the server address stay current.
