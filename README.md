# Linear desktop for Linux (unofficial)

Runs the **official** Linear desktop app on Linux. Linear ships the same
Electron app for macOS and Windows but no Linux build. This project builds one
on your machine from Linear's Windows release, and adds the few Linux pieces
Linear's code lacks.

Because it runs Linear's own desktop code, you get the real app: native
notifications that open the issue when clicked, tabs, the global command menu,
`linear://` links, the unread badge, starting coding agents (amp, claude,
codex, opencode) in a terminal, and Linear's local coding sessions with their
built-in terminal. Web wrappers around linear.app miss these,
notifications included.

Not affiliated with or endorsed by Linear. See [Licensing](#licensing).

## Install

```sh
curl -fsSL https://raw.githubusercontent.com/adi961/linear-desktop-linux/main/get.sh | sh
```

This downloads Linear from Linear (verified against its published hash),
builds the Linux app and installs it for your user. Linear then appears in your
app launcher. You need `curl` and `tar`; the build brings its own Node.js if
yours is older than 20.12 or missing. The first run downloads about 360 MB.

Options (pass them after `sh -s --`, e.g. `… | sh -s -- --system`):

| Option | |
|---|---|
| `--appimage` | Build `~/Applications/Linear.AppImage` instead of installing, and add it to the app menu |
| `--no-integrate` | With `--appimage`: don't add it to the app menu |
| `--system` | Install for all users into `/opt` (asks for sudo) |
| `--open-links` | Open Linear links from other apps in Linear (see [Linear links](#linear-links)) |
| `--uninstall` | Remove Linear and the build cache (add `--system` for a system-wide install). Your Linear data in `~/.config/Linear` is kept |

To read the script before running it: `curl -fsSLO https://raw.githubusercontent.com/adi961/linear-desktop-linux/main/get.sh`,
then `sh get.sh`.

### AppImage

`… | sh -s -- --appimage` produces a single-file `Linear.AppImage` (x86_64 or
aarch64). It also needs the `file` command. The AppImage manages its own
desktop integration:

```sh
~/Applications/Linear.AppImage --integrate     # add to the app menu, register linear:// links
~/Applications/Linear.AppImage --unintegrate   # undo that
```

Notifications, the unread badge and `linear://` links need the menu entry that
`--integrate` adds. Without FUSE installed the AppImage still runs, but unpacks
itself on every start; install `fuse3` to avoid that.

## Linear links

Linear can open `linear.app` links you click in Slack, email or a terminal in
the app instead of the browser. Turn it on in Linear's **File** menu
(press Alt to show the menu bar): **Open Linear Links in This App**. Or install
with `--open-links`.

It registers a small link handler (`linear-links`) for web links: links to
Linear pages (issues, projects, views, inbox, reviews…) go to the app, and
everything else goes on to your browser, unchanged. Turning it off, or
uninstalling, hands web links back to that browser. To see where a link would
open: `~/.local/share/linear-desktop/linear-links --explain <url>`.

Chrome, Chromium, Brave and Edge then show "not your default browser", and
accepting that hands web links back to them. When you turn link handling on,
Linear offers to stop the browser asking (a browser policy,
`DefaultBrowserSettingEnabled: false`; needs your password once). If links get
taken back anyway, Linear tells you, and clicking the notification switches
them back.

Why not Linear's own "open in desktop app" setting? linear.app only hands links
to the desktop app when the browser reports macOS or Windows, and the setting
is stored in each browser rather than your account, so on Linux it can't take
effect. This handler uses the same rules as linear.app, including leaving
links the app itself sends to the browser where they are.

## Notifications

Linear's notifications appear as desktop notifications while the app runs,
except while a Linear window is focused (as on macOS and Windows). Closing the
window quits the app, so nothing arrives until it's started again. Check
Linear's settings (Notifications) for which kinds go to the desktop; that's
separate from mobile.

Missing one? `~/.config/Linear/logs/linux-notifications.log` lists every
notification Linear sent to the app and whether it was shown.

## Sandbox

Linear runs with Chromium's sandbox, and refuses to start with it turned off.
The sandbox needs unprivileged user namespaces, or a setuid helper.

- **Regular install:** works everywhere. If user namespaces are restricted,
  `--system` installs the setuid helper, and the installer tells you when you
  need it.
- **AppImage:** can't use the setuid helper. On Ubuntu 24.04 and later,
  AppArmor restricts user namespaces, and the AppImage explains this instead of
  starting. Allow it once with
  `~/Applications/Linear.AppImage --install-apparmor-profile` (uses sudo). This
  installs the same kind of profile Ubuntu ships for Chrome, Brave and Slack;
  see it with `--print-apparmor-profile`. Where user namespaces are switched
  off in the kernel, use the regular install.

## Updating

Linear tells you when a new version is out. Run the install command again to
update; downloads that haven't changed are reused.

## Build from a checkout

Needs Node.js 20.12+ and pnpm.

```sh
pnpm install
scripts/build-node-pty.sh     # optional: Linear's local terminal (needs a C++ toolchain)
scripts/build-peer-signature.sh  # optional: Linear's local coding agents (needs a C compiler)
pnpm build                    # or: pnpm build --appimage, --arch arm64, --help
./dist/linear-<version>-linux-x64/install.sh             # per user
sudo ./dist/linear-<version>-linux-x64/install.sh --system
```

## How it works

| Piece | Where |
|---|---|
| Installer: fetches the builder release and Node.js if needed, builds, installs | `get.sh` |
| Build: download and verify, extract (7-Zip compiled to WebAssembly), patch, repack, set Electron fuses | `scripts/build.mjs`, `scripts/lib/` |
| Patches to Linear's minified main process: literal before/after pairs, each must match exactly once or the build fails | `scripts/lib/patches.mjs` |
| Linux modules packed into the app at `/linux` | `src/app/` |
| Install script, desktop entry, AppImage launcher, link handler | `packaging/` |
| `node-pty` for Linear's local terminal, compiled for Linux | `scripts/build-node-pty.sh` → `vendor/` |
| `@linear/desktop-peer-signature` for Linear's local coding agents, our Linux implementation | `src/native/peer-signature/`, `scripts/build-peer-signature.sh` → `vendor/` |

What the patches change on Linux (macOS and Windows code is untouched):

- **Coding-agent terminal launcher**: Linear's macOS launcher, with its `open -a`
  replaced by a Linux terminal (`src/app/terminal.js`). Linear's choice of
  terminal is used first, then `$TERMINAL`, `xdg-terminal-exec`, and known
  emulators.
- **Unread badge**: the Unity LauncherEntry API, which KDE Plasma, Dash-to-Dock
  and Ubuntu Dock show (`src/app/badge.js`).
- **Window lifecycle**: closing the last window quits, and the window is
  restored next launch, as on Windows.
- **Updater**: off, replaced by the update notification
  (`src/app/update-check.js`).

`src/app/bootstrap.js` also turns on Wayland window decorations and the
GlobalShortcuts portal, sets the window icon, and adds **File → Open Linear
Links in This App** to Linear's menu (`src/app/menu.js`, `src/app/links.js`).

Linear's local terminal needs `node-pty`, which Linear's Windows build doesn't
include. The release ships it compiled for Linux x64 and arm64
(`scripts/build-node-pty.sh`; MIT licensed). A build without it hides the
terminal rather than offering one that can't start.

Linear's local coding agents connect to the local worker through Linear's
native `@linear/desktop-peer-signature` module, which the Windows build doesn't
include either. On Linux, Linear trusts the worker only if it runs as the same
user. `src/native/peer-signature/` is a small Node-API module in C that provides
the calls Linear makes on Linux: connecting to the worker's Unix socket, reading
the peer's user and process IDs (`SO_PEERCRED`), and handing the connection to
Linear's utility process (`SCM_RIGHTS`). It makes no network calls and decides
nothing itself; Linear rejects any other user or any error. It is built with
just `cc` and Node's `node_api.h` (`scripts/build-peer-signature.sh`). Without
it, Linear runs but shows this device as unable to connect.

Not ported: macOS-only features (trackpad haptics, force press, swipe
navigation, app activation, the `screencapture` screenshot tool, opening
folders in other apps).

## Licensing

This project's code is MIT licensed. Linear's app is Linear's software. Its
[terms](https://linear.app/terms) don't allow redistributing it, so this
project never publishes a built app: releases contain only the build tooling,
and every user's machine downloads Linear directly from Linear. Whether
building it this way is in line with Linear's terms is for you to judge.

## Development

```sh
pnpm test                                               # unit tests
LINEAR_MAIN_JS=path/to/out/main/index.js pnpm test      # also patch Linear's real bundle
pnpm package-builder && test/e2e/get-sh.sh ubuntu:24.04 [--appimage | --open-links]   # installer in a clean container
```

A weekly CI job builds against Linear's latest release and opens an issue if a
patch stops matching.
