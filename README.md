# Big Dawg's Vvardenfell mod pack

Client plugins for a private TES3MP server. Players' launchers sync from `manifest.json`
(file hashes + load order) before starting the game. Nothing to do by hand.

## Windows installer
Download: https://github.com/mrshmonke/tes3mp-modpack/raw/main/installer/Morrowind-Multiplayer-Setup.zip

Unzip it and read "READ ME FIRST.txt". Setup asks for the server password; ask the host.

## Linux (Ubuntu) installer
Open a terminal and paste:

    curl -L -o mm-setup.py https://github.com/mrshmonke/tes3mp-modpack/raw/main/installer/Morrowind-Multiplayer-Setup-Linux.py && python3 mm-setup.py

It finds Morrowind (Steam), asks for the server password, installs TES3MP 0.8.1 to ~/Games/TES3MP, and adds
"Morrowind Multiplayer" to your apps menu. Always start the game from that, so mods and the server address stay current.
