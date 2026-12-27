# Setting up a board from a fresh flash

From a UNO Q with its stock Debian image to a board that boots into DeluQ, in order. Commands run from the development
machine (omarchy-black), in this repo, unless they start with `board$`. `<board>` is the board's address or hostname.

**This list has not been tried start to finish: no board has been flashed since it was written.** Steps 1 to 5 were each
done at some time on the board in use. Of step 6, the Wi-Fi tie and the four timers were done by hand on 2026-12-24;
`board-setup.sh` itself has only run in its tests, with stand-ins for NetworkManager, systemd and apt.

## 1. The stock image, the network and ssh

1. Flash the image and go through the first start as Arduino describes. The user is `arduino`.
2. Join the Wi-Fi, and check that the profile connects by itself after a restart: it is the spare in step 6.
3. Put your ssh key in the board's `~/.ssh/authorized_keys`, and let `arduino` use sudo without a password: the scripts can't
   type one. `ssh arduino@<board> sudo -n true` must say nothing.
4. The scripts have the board's address in them (`BOARD=` in `hdmi-kiosk.sh`, `headless-run.sh`, `suites-run.sh`...). Give the
   board the same address again in the router, or change them.

## 2. What the programs need

DeluQ's programs are 32-bit (armhf) and use the board's own C++, ALSA and X11 libraries:

    board$ sudo dpkg --add-architecture armhf && sudo apt-get update
    board$ sudo apt-get install libstdc++6:armhf libasound2t64:armhf libx11-6:armhf iw
    board$ mkdir -p ~/deluge-run

`~/deluge-run` holds the board's lock, `.board.lock`: without the folder the engine's service doesn't start. `iw` is for
step 6. Only `libx11-6:armhf` is on record as installed by hand on the board in use; the other libraries are from what the
programs are built with, so check after step 3 that `ldd ~/deluq-kiosk/deluq | grep 'not found'` finds nothing.

Plug in the audio interface, the Push 2 and the HDMI monitor. `arduino` must be allowed to use the sound card and the Push's USB
without sudo; if the engine's log says otherwise, look at the user's groups (`id`) and the device's (`ls -l /dev/snd
/dev/bus/usb/*`). The stock image's own settings for this are not on record.

## 3. DeluQ, started at boot

    ./hdmi-kiosk.sh kiosk-only

builds and copies the engine, the HDMI screen and the card, and installs their services with the board's tuning
(`hdmi-kiosk-board.sh`, `board-tuning.sh`). `DELUQ_CARD_EXTRA` and `DELUQ_START_SONG` put your own songs and sounds on the
card (README, "HDMI kiosk"). Check it with `./hdmi-kiosk.sh status`.

## 4. The shared folder

    ./hdmi-kiosk.sh share

installs Samba and the share (`share-board.sh`). Copy back what you had in it. It needs the network, and installs
packages, so it comes before step 6.

## 5. Update the packages, while you are at the board

    ./hdmi-kiosk.sh setup update --with-kernel
    ssh arduino@<board> sudo reboot

This is the time for the kernel: you can reach the board if it doesn't start again.

## 6. Only DeluQ: nothing that stalls the engine

    ./hdmi-kiosk.sh setup --dry-run all
    ./hdmi-kiosk.sh setup all
    ./hdmi-kiosk.sh setup wifi confirm      # within 5 minutes, about 20 s after the last one
    ./hdmi-kiosk.sh setup status

`setup` copies `board-setup.sh` to the board and runs it there. No deploy and no service runs it. Each part is left
alone if it is in place already, and can be done and undone on its own:

| Part | What it changes | Undo |
|---|---|---|
| `setup timers off` | `apt-daily`, `apt-daily-upgrade`, `fwupd-refresh` and `man-db` (their systemd timers) disabled; which ones were on is noted in `/var/lib/deluq-setup/timers` | `setup timers undo` |
| `setup powersave off` | If Wi-Fi power saving is on: off now, and a NetworkManager drop-in (`zz-deluq-powersave.conf`) keeps it off | `setup powersave undo` |
| `setup wifi tie` | A copy of the Wi-Fi profile in use, `deluq-tied`, tied to the access point in use, with autoconnect priority 20 | `setup wifi undo` |

Docker, containerd, arduino-app-cli and arduino-router stay as they are: the LED grid may need them.

## The Wi-Fi tie

**Why.** About every 306 s NetworkManager scans for a better access point, and each scan stalls the board for 2 to 3 ms.
A profile tied to one access point (its `bssid`) doesn't scan while it is connected: nm-settings says of
`802-11-wireless.bssid` that it "will prevent roaming and also disable background scanning". Switching to it is one reconnect: by
hand it cost 98 short stalls and 2 underruns.

**How it undoes itself.** Before anything changes, a systemd timer is set that puts the old profile back after 5 minutes
(`setup wifi tie 10`: 10 minutes; from 2 to 60). It doesn't depend on the ssh connection. Then the profile is copied, set not to
connect by itself yet, and 3 s after the command has ended the board switches to it. `setup wifi confirm` keeps it: only
over a new ssh connection to the board's Wi-Fi address, since that shows the way in works. Without a confirm:

- the timer goes off: the old profile is connected again (up to 5 tries, then NetworkManager is restarted, which
  connects it by itself when it can), and `deluq-tied` is deleted;
- `deluq-tied` can't connect: the same, at once;
- the board is restarted or loses power first: the timer is gone, but only the old profile connects by itself.

`journalctl -u 'deluq-wifi-*'` on the board tells what happened.

**After it is confirmed: when the router changes.** Reasoned from NetworkManager's manual pages (nm-settings,
NetworkManager.conf) and its source (1.52), and **not tried on the board**:

- *The router changes its channel, or restarts.* The tie names the access point, not the channel. The connection drops,
  NetworkManager scans (it only leaves that out while connected), finds the same access point and connects `deluq-tied` again, as the
  ready profile with the highest priority.
- *The router is replaced, same network name and password.* The new one is another access point. A profile is only a
  candidate for connecting by itself if an access point that fits it, `bssid` included, is in the scan's results, so
  `deluq-tied` isn't one and the spare connects. The board is reachable, and scans again. Run `setup wifi tie` (and
  `confirm`) to tie it to the new one. The same goes for a second access point or band of the same network, if the first is off.
- *The access point is in sight but refuses the board.* `deluq-tied` is tried 4 times (`autoconnect-retries`), then blocked for
  a while, and the spare gets its turn. This can take some minutes.
- *Once on the spare, the board stays on it*, even when the old access point is back: connecting by itself "never replaces or
  competes with an already active profile". `setup status` says so; a restart or `setup wifi tie` ends it.
- *The network's name or password changes.* Neither profile fits: the board is off the network, tied or not. It needs a
  cable, or a screen and keyboard.

**What could still cut the board off.** The spare no longer working (its password changed meanwhile) at the moment the
switch goes back to it; NetworkManager or the Wi-Fi driver hanging in the reconnect, until the board is restarted; the
router giving the board another address, if it goes by more than the Wi-Fi's hardware address (the copy has a UUID of
its own): then the confirm can't get in, the tie undoes itself and the old address is back. By hand the address stayed the same.
A power cycle always ends on the spare before the confirm.

## Update the board

    ./hdmi-kiosk.sh setup --dry-run update
    ./hdmi-kiosk.sh setup update

With the timers off nothing updates the board, so do this now and then, not while you play. It gets the package lists, says what it
will upgrade, what it keeps back and which packages have services that may stop and start (Wi-Fi and Docker among
them), and then upgrades. It installs no new package and removes none. The engine isn't stopped. The upgrade runs on if
the connection drops (`/var/lib/deluq-setup/update.log`). Afterwards the timers are off as before, and it says if a
restart is needed; it never restarts the board.

The kernel, the boot loader, firmware (the Wi-Fi's too) and the packages whose scripts rebuild the boot image (udev, for
one) are kept back, because a board that doesn't start needs hands on it. That means their security fixes wait too:
`setup update --with-kernel` takes them, when someone can reach the board.
