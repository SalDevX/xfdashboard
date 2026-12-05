[![License](https://img.shields.io/badge/License-GPL%20v2-blue.svg)](https://gitlab.xfce.org/apps/xfdashboard/-/blob/master/COPYING)

# xfdashboard, with live blur and a focus theme

This is a fork of [xfdashboard](https://gitlab.xfce.org/apps/xfdashboard) 1.1.0
for Xfce on X11. It adds a modern window overview: a large live preview of the
window under the pointer with a blurred background, swiping through windows,
workspaces and favourites that appear at the screen edges, rounded windows,
and tiling layouts.

**Status: experimental.** It is used daily on one Arch Linux / Xfce desktop
with a single monitor. It has not been tested with more than one monitor or
with HiDPI scaling. Wayland is not supported (xfdashboard is X11 only).

![Opening the dashboard, previewing and swiping through windows, showing the
workspaces and the applications](docs/images/demo.webp)

| Windows | Preview of the window under the pointer |
|---|---|
| ![Windows view](docs/images/overview.webp) | ![Hover preview](docs/images/preview.webp) |
| **Workspaces at the top edge** | **Applications** |
| ![Workspaces](docs/images/workspaces.webp) | ![Applications](docs/images/apps.webp) |

## What is new

In the `xfdashboard-focus` theme:

- **Hover preview.** Rest the pointer on a window and it moves to the center,
  large, while everything behind it is blurred (dual Kawase blur on the GPU,
  including the wallpaper). Click it to switch to that window.
- **Swipe through windows.** While a preview is shown, a two-finger swipe left
  or right (or a tilt wheel) moves to the previous or next window on that
  workspace.
- **Edge panels.** The workspaces and the favourites are hidden until the
  pointer touches the top or bottom edge of the screen. The windows move aside
  so the panels never cover them. Drag a window onto a workspace to move it
  there.
- **Add and close workspaces** with a + and an X that fade in on hover.
- **Pictures of hidden windows.** Minimized windows and windows on other
  workspaces keep their last picture, at full size, even after the dashboard
  restarts. Without this, X shows only an icon for them.
- **Rounded windows** without frames, centered windows and a centered
  applications list. The wallpaper is blurred behind the applications.

In every theme:

- **Keyboard actions** in the windows view (select a window with `Tab` first):

  | Shortcut | Action |
  |---|---|
  | `Ctrl+T` / `Ctrl+R` | Next tiling layout (master and stack, dwindle, grid, columns) / restore |
  | `Ctrl+Shift+Left` / `Right` | Move the window to the previous or next workspace |
  | `Ctrl+M` | Minimize or restore the window |
  | `Ctrl+Shift+Delete` twice | Close all windows in the view |

- **Faster toggle.** `xfdashboard -t` asks the running dashboard over D-Bus
  before loading GTK and Clutter (about 110 ms instead of 700 ms).
- **Fixes:** a crash on resume, a use-after-free in animations, a critical
  warning when the active workspace is removed, and `Ctrl+Shift+arrow`
  shortcuts that never ran.

## Install

You need the usual xfdashboard build dependencies: meson, glib (with
`glib-mkenums`), GTK 3, Clutter and Cogl 1.x, libwnck 3, garcon, xfconf,
libxfce4ui, libxfce4util, and the X11 libraries Xcomposite, Xdamage and
Xinerama.

```sh
git clone https://github.com/SalDevX/xfdashboard.git
cd xfdashboard
meson setup build --prefix=/usr/local
meson compile -C build
sudo meson install -C build
```

A distribution package of xfdashboard in `/usr` can stay installed. Make sure
`/usr/local/bin` comes first in your `PATH`, or start
`/usr/local/bin/xfdashboard` directly.

Then choose the theme and turn on animations (the zoom and blur need them),
and restart the dashboard:

```sh
xfconf-query -c xfdashboard -p /theme -s xfdashboard-focus
xfconf-query -c xfdashboard -p /enable-animations -s true
xfdashboard -q; xfdashboard -d &
```

## Theme options

These new CSS properties can be used in any theme:

| Property | On | Default |
|---|---|---|
| `hover-preview-delay`, `-size`, `-blur` | `XfdashboardWindowsView` | 0 ms (off), 0.8, 14 px |
| `center-windows` | `XfdashboardWindowsView` | false |
| `background-blur`, `background-blur-dim` | any view | 0 (off), 0.25 |
| `window-corner-radius` | `XfdashboardLiveWindowSimple` | 0 |
| `outline-color`, `outline-width` | `XfdashboardWindowContent` | black, 1 px |
| `list-width` | `XfdashboardApplicationsView` | 0 (fill) |
| `allow-workspace-changes` | `XfdashboardWorkspaceSelector` | false |
| `edge`, `auto-hide`, `trigger-size`, `hide-delay`, `push-gap` | `XfdashboardEdgePanel` | top, true, 2 px, 400 ms, 8 px |

See `data/themes/xfdashboard-focus/` for how they are used.

## Related

[xfdashboard-mac](https://github.com/memecikoliveoil/xfdashboard-mac) is another
fork of xfdashboard 1.1.0, with a macOS-like look, a Plank-like dock and a
Launchpad-like applications grid.

## Credits and license

Based on xfdashboard by Stephan Haller and the Xfce project. GPL-2.0-or-later,
like xfdashboard. The changes in this fork were written with the help of
Claude, an AI assistant, as the commit messages show.

----

# Original README

## xfdashboard

Xfdashboard is maybe a Gnome shell and macOS Expose like dashboard for Xfce.

**Xfdashboard** provides a GNOME shell dashboard and macOS Mission Control
(e.g. Exposé and Spaces) like interface for use with the Xfce desktop. It can
be configured to run with any keyboard shortcut and when executed provides an
overview of applications currently open enabling the user to switch between
different applications. The search feature works like Xfce's app finder which
makes it convenient to search for and start applications.

----

### Homepage

[Xfdashboard documentation](https://docs.xfce.org/apps/xfdashboard/start)

### Changelog

See [NEWS](https://gitlab.xfce.org/apps/xfdashboard/-/blob/master/NEWS) for details on changes and fixes made in the current release.

### Source Code Repository

[xfdashboard source code](https://gitlab.xfce.org/apps/xfdashboard)

### Download a Release Tarball

[Xfdashboard archive](https://archive.xfce.org/src/apps/xfdashboard)
    or
[Xfdashboard tags](https://gitlab.xfce.org/apps/xfdashboard/-/tags)

### Installation

From source code repository: 

    % cd xfdashboard
    % meson setup build
    % meson compile -C build
    % meson install -C build

From release tarball:

    % tar xf xfdashboard-<version>.tar.bz2
    % cd xfdashboard-<version>
    % meson setup build
    % meson compile -C build
    % meson install -C build

### Uninstallation

From source code repository and release tarball:

    % ninja uninstall -C build

### Reporting Bugs

Visit the [reporting bugs](https://docs.xfce.org/apps/xfdashboard/bugs) page to view currently open bug reports and instructions on reporting new bugs or submitting bugfixes.
