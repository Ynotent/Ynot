# Sharing and collaborating

Everyone uses Ynot (Mac, Windows; iPhone/iPad and Android when those apps ship). Three ways:

## 1. Send a song as a file
**File > Send Song as a File** saves one `.ynotsong` file with the whole song and all its
recordings. Send it any way (AirDrop, email, messages, a USB stick). The other person opens it
with **File > Open** (or double-clicks it). It's a copy: changes don't flow back.

## 2. Live session (same moment, anywhere)
Click **Collaborate** in the toolbar.
- **Host:** open the song, enter your name, **Start live session**.
- **Join:** enter your name, then
  - same network: click the song under "Join someone";
  - another place: join with the host's address (see below), or with a code through a relay.

Everyone's edits, mixing and new recordings reach everyone within a moment; two people changing
things at the same time end up with the same song. Each person plays and records on their own
computer. The song is copied to the guest's `Documents/Ynot/Shared with me`, so it stays when
the session ends. While someone else's change arrives, your undo history starts over (otherwise
undo would undo their work). Changes from others wait while you record and arrive after.

### Collaborating from different places
**Tailscale (recommended, free, encrypted):** both people install Tailscale
(tailscale.com), sign in, and the host shares their device with the other person (or both use
the same tailnet). The Collaborate window shows the host's Tailscale address (100.x.y.z);
the guest types it under "Join someone". Nothing else to set up.

**Ynot relay (join with a short code):** someone runs `tools/relay/ynot_relay.py` on a server
(any small VPS or a Python host; port 47820). Both people enter that address under "Relay";
the host clicks **Start with a code** and reads out the 6-letter code; the guest types it and
clicks **Join with code**. The relay passes messages along and stores nothing. It isn't
encrypted on its own: put it behind a TLS proxy or a private network for sensitive work.

**Direct over the internet:** the host forwards TCP port 47811 on their router and gives their
public address. (Tailscale is easier.)

## 3. Shared folder (take turns)
Keep the song in a shared Dropbox / Google Drive / OneDrive / iCloud Drive folder. When the
other person saves, Ynot notices: with no unsaved changes of yours it reloads their version;
otherwise it asks: **Keep both** (yours is saved as "... (my version)"), **Use theirs**, or
**Keep mine**. Recordings that are still syncing are picked up when they arrive.

## How it works
Edits are operations with hybrid-logical-clock timestamps (`core/include/ynot/collab.hpp`):
every copy applies the same operations in the same order, so all copies end identical.
Recordings are content-addressed files, checked by SHA-256 on arrival. Tested on every CI run
by two Ynot sessions over real TCP, directly and through the relay.
