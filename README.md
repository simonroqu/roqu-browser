# Roqu Browser

<p align="center">
  <img src="UI/Icons/roqu-browser.png" alt="Roqu Browser logo: a pixel-art marble statue head on a pink tile" width="128">
</p>

Roqu Browser is a personal fork of [Ladybird](https://ladybird.org), the truly independent web browser with its own
engine based on web standards. Everything under the hood is Ladybird: the engine, the processes, the libraries. Roqu
Browser adds its own name, logo and a few features on top, and follows Ladybird's `master` branch.

> [!IMPORTANT]
> Ladybird, and so Roqu Browser, is alpha software: some websites won't work, and it will crash sometimes.
> Please don't report bugs in Roqu Browser to the Ladybird project; first check that they happen in Ladybird itself.

## What's different from Ladybird

- **Name and logo:** Roqu Browser, with a pixel-art marble statue head that looks surprised while its menu is open.
- **Floating address field:** the address field opens in the middle of the window, as in Zen, with the most visited
  sites right below it.
- **Sidebar:** the vertical tab sidebar can sit on the right, collapses without a top bar, and has bigger tabs.
- **Pinned tabs** load only when you click them.
- **Bookmarks** in menus open in a new tab on middle click.
- **User scripts** (`*.user.js`, run at document start) and **skipping YouTube ads**.
- **Password manager** with import and autofill.
- **Spell checking** on Linux and Windows too, in several languages at once; dictionaries download in the settings.
- **Own DevTools** docked below the tab (F12): a console that shows the page's messages and runs JavaScript in it, the elements with their box and styles, and the network requests with their headers, response and timing; right-click → Inspect Element opens them at the element.
- **Cookie banners** are rejected by themselves (accepted only where there is no other way), or all accepted, as you choose in the settings.
- A thin, faint scrollbar.

The full list, with every commit, is in [`PERSONAL.md`](PERSONAL.md).

## How do I run this?

Download it from the [releases](https://github.com/simonroqu/roqu-browser/releases/latest):

- **Linux:** the `.AppImage`; make it executable (`chmod +x`) and start it. It runs on most distributions from Ubuntu 24.04
  on, and AppImageUpdate updates it from the newest release.
- **macOS (Apple silicon):** the `.dmg`; drag Roqu Browser to Applications. The app isn't notarized by Apple, so macOS
  blocks the first start: open System Settings → Privacy & Security and click "Open Anyway".

Or build it yourself with Ladybird's [build instructions](Documentation/BuildInstructionsLadybird.md):

```sh
./Meta/ladybird.py run
```

Code documentation is in the [documentation](Documentation/) folder, written by the Ladybird project.

## License

Roqu Browser, like Ladybird, is licensed under a 2-clause BSD license. Ladybird is © the Ladybird developers.
