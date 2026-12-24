# Big Dawg's Vvardenfell mod pack

Client plugins for a private TES3MP server. Players' launchers sync from `manifest.json`
(file hashes + load order) before starting the game. Nothing to do by hand.

## Joining the server

| Your computer | Guide |
|---|---|
| Windows 10 or 11 | [WINDOWS-GUIDE.md](WINDOWS-GUIDE.md) |
| Linux (Ubuntu, Kubuntu, Mint and similar) | [LINUX-GUIDE.md](LINUX-GUIDE.md) |

Setup gives you two icons. Play from **Morrowind Multiplayer (Test Client)**: it is the custom build of the game that
the server's mechs and vehicles need, and it updates itself. **Morrowind Multiplayer** is the plain game, kept as a spare.
Already installed? There is nothing to redo. More about the two icons: [CUSTOM-CLIENT-GUIDE.md](CUSTOM-CLIENT-GUIDE.md).

## Windows in short
Step-by-step guide with troubleshooting: [WINDOWS-GUIDE.md](WINDOWS-GUIDE.md)

1. Click Start, type `PowerShell`, and open **Windows PowerShell**.
2. Paste this line and press Enter:

       [Net.ServicePointManager]::SecurityProtocol='Tls12'; irm https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/installer/windows-setup.ps1 | iex

3. Answer its questions (server password: ask the host; pick your screen). It finds Morrowind, installs TES3MP 0.8.1
   to `%USERPROFILE%\Games\TES3MP`, and puts the two icons on the desktop.

Retired .exe installer (don't use: antivirus flags it, and it can't get the custom client): https://github.com/mrshmonke/tes3mp-modpack/raw/main/installer/Morrowind-Multiplayer-Setup.zip

## Linux in short
Open a terminal and paste:

    python3 -c "import urllib.request as u; u.urlretrieve('https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/installer/Morrowind-Multiplayer-Setup-Linux.py','mm-setup.py')" && python3 mm-setup.py

It finds Morrowind (Steam, GOG, disc or any folder you pick), asks for the server password, installs to ~/Games/TES3MP
without sudo, and adds both entries to your apps menu.
