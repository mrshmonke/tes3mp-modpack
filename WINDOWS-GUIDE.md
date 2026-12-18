# Version 1: join Big Dawg's Morrowind server (Windows)

> This is the guide for the **normal game**. Already have it and want the new custom client? See [CUSTOM-CLIENT-GUIDE.md](CUSTOM-CLIENT-GUIDE.md).

About 10 minutes. You paste one line into Windows, answer three questions, and get a desktop icon that plays on the server.

## Before you start
- **Morrowind Game of the Year edition** (includes Tribunal and Bloodmoon), in English. Steam or GOG both work. Install it and start it once.
- **The server password.** Ask Big Dawg.
- Windows 10 or 11 and about 1 GB of free space.

## Install it
1. **Open Windows PowerShell.** Click **Start**, type `powershell`, and click **Windows PowerShell**. Don't use "Command Prompt".
2. **Paste this line** (right-click inside the window, or press Ctrl+V), then press **Enter**:

   ```
   [Net.ServicePointManager]::SecurityProtocol='Tls12'; irm https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/installer/windows-setup.ps1 | iex
   ```
3. **Answer the questions:**
   - *Morrowind folder*: only if it can't find the game. Pick the **Morrowind** folder (the one with **Data Files** inside).
   - *Password*: type the server password and press Enter.
   - *Your screen*: type its number, or just press Enter for your main screen.
   - If Windows asks to install "Microsoft Visual C++", click **Yes**.
4. **Wait for "ALL DONE!"** and press Enter to play.
5. **From now on, play from the "Morrowind Multiplayer" icon** on your desktop (also in the Start menu), not from Steam. The first time, it downloads the server's mods (about 315 MB).
6. **In game**, make up a character name and a password, and remember the password. If Windows Firewall asks about tes3mp.exe, click **Allow**. Press **Y** to chat.

## If something goes wrong
- **"irm is not recognized"**: you're in Command Prompt. Open Windows PowerShell instead.
- **Red text right away, or "Could not create SSL/TLS secure channel"**: part of the line got cut off. Copy and paste the whole line again.
- **"Couldn't find Morrowind"**: normal for GOG or disc copies. Pick the folder in the window that opens. Steam copies are usually in `C:\Program Files (x86)\Steam\steamapps\common\Morrowind`.
- **Warning that your files aren't English or Russian GOTY**: the server will probably refuse you. Use a clean GOTY install.
- **Can't connect or data files don't match**: start from the Morrowind Multiplayer icon, and check with Big Dawg that the server is running. Wrong server password? Run the setup line again.
- **Wrong screen or size**: run the setup line again and pick another screen, or change it in Options > Video.
- **Where things are**: the game is in `%USERPROFILE%\Games\TES3MP` and settings are in `Documents\My Games\OpenMW`. If something breaks, send `launcher-log.txt` from the game folder.
- **To remove it**: delete the TES3MP folder and the desktop icon. Your Morrowind isn't touched.
