# AquaCloudDisk

[日本語](README.ja.md)

Different generations. Same cloud.

A lightweight Dropbox client for PowerPC Macs. Browse your own Dropbox, and upload and download files, right from Mac OS X Tiger.

AquaCloudDisk is an unofficial app. It is not made, endorsed or supported by Dropbox, Inc.

![The main window, showing folders and files in a Dropbox](docs/images/main.png)

## What you need

- A PowerPC Mac with Mac OS X 10.4 Tiger
- An internet connection
- A Dropbox account
- A phone, tablet or newer computer to log in to Dropbox. Browsers on old Macs often cannot open the login page.

Tested on an iBook G4 and a PowerBook G4 with Mac OS X 10.4.11. It has not been tested on G3 or G5 Macs, or on Mac OS X 10.5 Leopard. Reports are welcome.

## Intel Macs

There is also a version for Intel Macs with macOS 10.13 High Sierra or later (64-bit). Download the file whose name ends in -intel.dmg. It has the same features as the PowerPC version, and has been tested on a MacBook (2010) with macOS 10.13.6. It does not run on macOS 10.12 or earlier, or on 32-bit Intel Macs (Core Duo).

The app is not signed by Apple, so the first time, Control-click it, choose Open, and click Open again. On macOS 15 Sequoia and later, try to open it once, then go to System Settings > Privacy & Security and click Open Anyway.

## Install

Drag AquaCloudDisk to your Applications folder, then open it. Nothing else is needed.

## Connect to Dropbox

![The Connect to Dropbox sheet, with a QR code](docs/images/login.png)

1. In AquaCloudDisk, click Connect. A QR code appears.
2. Scan the code with your phone. Log in to Dropbox on the page that opens, and allow access.
3. Dropbox shows a code. Copy it.
4. In AquaCloudDisk, click Next and scan the second QR code. Paste the code into the page that opens, and tap Send.

Your phone must be on the same network as the Mac for step 4. If that is not possible, choose "Type it here" and type the code yourself.

If Mac OS X asks whether AquaCloudDisk may use your keychain, click Always Allow. You stay connected until you choose File > Disconnect.

## Use it

- To open a folder, double-click it.
- To upload, drag files from the Finder into the window, or click Upload.
- To download, drag files from the window to the Finder, or click Download.
- If a file with the same name exists, you can keep both, skip it, or replace it. Nothing is replaced unless you choose Replace.

## Good to know

- AquaCloudDisk does not sync folders automatically, and your Dropbox does not appear as a disk in the Finder.
- Each file can be up to 2 GB. If the connection drops during a transfer, it continues from where it stopped.
- Folders and packages (such as apps) cannot be uploaded. Put them in an archive first.
- To delete files from Dropbox, select them and choose File > Delete (Command-Delete). They are also removed from your other devices and from anyone you share them with. For a limited time, you can restore them on the Dropbox website.
- You cannot delete folders, or move or rename items on Dropbox.

## If something goes wrong

- A secure connection could not be established: check the date and time in System Preferences. A wrong clock is a common cause.
- The page for sending the code does not open: if the Mac's firewall is on, allow TCP port 48123, or choose "Type it here".
- Authorization is invalid or has expired: click Connect and connect again.

## Privacy

AquaCloudDisk talks directly to Dropbox over HTTPS. The developer receives nothing: no files, no account details, no statistics. Your Dropbox password is never entered in the app. For details, choose Help > Privacy.

## Remove

Choose File > Disconnect, then drag AquaCloudDisk to the Trash. Your files on Dropbox are not deleted.

## Website

More apps for old Macs, by watermark_hd: https://oldmac.policy-log.jp/en

## License

MIT License. Copyright (c) 2026 watermark_hd. Licenses for the included software are in Help > Licenses. Dropbox is a trademark of Dropbox, Inc.
