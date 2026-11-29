# Downloading test builds

Every push to the development branch builds Ynot on GitHub and attaches downloadable apps to
that CI run. They are **test builds**, not releases:
- not code-signed or notarized;
- kept for 30 days;
- not "supported" on any platform yet (see ROADMAP.md).

## Easiest on a Mac: build and install in one step
If you've cloned the repository (see TESTING_MACOS.md), this updates Ynot, builds it, runs all
checks, installs it into Applications and opens it. It doesn't need GitHub sign-in, and there's
no unsigned-app warning:
```sh
cd ~/Ynot && git pull && ./tools/install-macos.sh
```

## Where to get them
1. Open the repository's **Actions** tab on GitHub and click the newest green run on the
   `claude/universal-cross-platform-music-mufnfc` branch.
2. Scroll to **Artifacts** at the bottom of the run page and download:
   - **Ynot-macOS-AppleSilicon-dmg** (disk image: open it and drag Ynot to Applications) or
     **Ynot-macOS-AppleSilicon** (zip) for M1/M2/M3/M4 Macs;
   - **Ynot-Windows-Installer** (Ynot-Setup.exe: Start menu and desktop shortcuts, uninstaller) or
     **Ynot-Windows-x64** (the bare Ynot.exe) for 64-bit Windows 10/11;
   - **Ynot-iOS-iPhone-iPad** (.ipa) for iPhone/iPad: see "iPhone and iPad" below;
   - **Ynot-Android** (.apk) for Android.

   You need to be signed in to GitHub to download artifacts.

## macOS
1. Unzip the download; you may need to unzip twice, because GitHub wraps it in another zip.
   Drag **Ynot.app** to **Applications**.
2. Because the build isn't signed or notarized, macOS blocks it the first time. To open it:
   - **Right-click** (or Control-click) Ynot.app, choose **Open**, then **Open** again in the
     dialog; **or**
   - on macOS 15 and later, open it once, then go to **System Settings, Privacy & Security** and
     click **Open Anyway**; **or**
   - in Terminal: `xattr -dr com.apple.quarantine /Applications/Ynot.app`
3. Allow microphone access when you first record.

## Windows
1. Unzip and run **Ynot-Setup.exe** (installs Ynot with shortcuts and an uninstaller), or run
   the bare **Ynot.exe** from the other download.
2. SmartScreen may say "Windows protected your PC" because the build isn't signed. Click
   **More info**, then **Run anyway**.
3. Audio uses WASAPI. ASIO needs a build with Steinberg's ASIO SDK (not included).

## Before public distribution
These builds are for testing by the team. Before anyone outside the team downloads Ynot:
- **Signing:** set up Apple Developer ID signing and notarization, and Windows code signing.
- **JUCE license:** settle the JUCE license (ADR-0002). A closed-source release needs a
  commercial JUCE license.
- **ASIO:** if you ship ASIO support, it is subject to Steinberg's licence terms.

## Older Audio Unit plug-ins on Apple silicon Macs
- **64-bit Intel-only Audio Units** (most plug-ins from about 2010-2020 that were never updated
  for Apple silicon) load automatically: macOS runs them in a separate process under Rosetta
  and Ynot plays them like any other plug-in. If a plug-in's own window can't open that way,
  Ynot shows a window with its controls instead. Rosetta must be installed (macOS offers it the
  first time; or run `softwareupdate --install-rosetta` in Terminal).
- **To get their own windows too**, open Ynot itself under Rosetta: in Applications, select
  Ynot, File > Get Info, tick **Open using Rosetta**, and reopen Ynot. Everything then runs as
  Intel (Apple silicon-only plug-ins won't load in that mode). Untick to go back.
- **32-bit and PowerPC plug-ins** (Mac OS X 10.0 to 10.14 era builds that were never made
  64-bit) can't run on any current Mac: Apple removed support for them in macOS 10.15. No host
  can load them; ask the maker for a 64-bit or Apple silicon version.

## iPhone and iPad
Apple only lets an app onto an iPhone/iPad when it's signed, so there are two ways.

**Easiest: from your Mac with a cable (your own free Apple ID).**
1. Install **Xcode** from the App Store, open it once, then Xcode > Settings > Accounts > **+** and
   sign in with your Apple ID.
2. Plug in the iPhone/iPad, unlock it and tap **Trust**. On the device turn on
   Settings > Privacy & Security > **Developer Mode** (it restarts).
3. In Terminal: `cd ~/Ynot && git pull && ./tools/install-ios.sh`
4. First launch on the device: Settings > General > VPN & Device Management > your Apple ID > **Trust**.

With a free Apple ID the app runs for 7 days; run the script again to renew it (a paid
developer account makes it last a year).

**Or download it:** **Ynot-iOS-iPhone-iPad** from a CI run is an unsigned `Ynot-iOS-unsigned.ipa`.
Install it with a sideloading app that signs it with your Apple ID (such as Sideloadly or AltStore
on your Mac). **Ynot-iOS-Simulator** runs in Xcode's Simulator on a Mac.

iPadOS 16 / iOS 16 or newer. Audio Unit (AUv3) plugins installed from the App Store show up in
the plugin list. App Store / TestFlight distribution comes later (it needs a paid developer
account and Apple's review).

## Android (test build)
Download **Ynot-Android** from a CI run (a zip containing `Ynot-Android.apk`), on the phone or
copied over. Allow your browser or Files app to "Install unknown apps" (Settings asks the first
time), then tap the APK. Android 8.0 or newer; arm64 phones and x86_64 emulators. It's signed
with a debug key (not the Play Store) and hasn't been tested on real phones yet.
