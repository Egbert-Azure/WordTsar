# WordTsar

<p align="center">
  <img src="docs/screenshots/wordtsar start.png" width="220" alt="WordTsar for macOS splash cover">
</p>

## This is a macOS-focused fork of [WordTsar](https://sourceforge.net/p/wordtsar/mercurial/ci/default/tree/), created by Gerald Brandt.

A WordStar 7 clone for the 21st century. WordTsar is a WordStar 7.0D document mode clone. It loads WordStar 4, WordStar 7, RTF (partial), and DOCX (partial) files, and saves in WordStar 7, RTF, and Word (.docx) format.

All credit for WordTsar's design and implementation goes to Gerald Brandt — this fork simply trims the project down to a macOS-only build. The original, cross-platform project (Windows, Linux, and macOS) is developed at the link above on SourceForge — go there for the code and the Windows/Linux builds. [wordtsar.ca](http://wordtsar.ca) is the project's original home; its newest posted release is 0.3 (March 2023), so it's no longer where current builds live, but it's still the place for the project's history and forums. This fork is not endorsed by or affiliated with the upstream WordTsar project — the AGPL grants no rights in the name "WordTsar." macOS fork begun 2025, actively maintained through 2026.

<p align="center">
  <img src="docs/screenshots/michael-shrayer-electric-pencil.png" width="180" alt="Michael Shrayer with his Electric Pencil, running on a TRS-80"><br>
  <sub>Michael Shrayer's <em>Electric Pencil</em> (1976, TRS-80) — generally credited as the first word processor for a microcomputer, and the ancestor this whole lineage owes a nod to.</sub>
</p>

WordTsar is still Beta, but stable. I write in it every day. It isn't a project I test and set aside, it's the tool I'm using right now. I still find things as I go and fix them as I find them; see `WHATS_NEW.md` for the running list.

Checked against Robert J. Sawyer's archive: 238 of its 259 WordStar files come back identical after saving and loading again. The other 21 are known and on the list for 1.0.

This is version **0.22.0**, macOS only.

## Install

See the [install steps on the website](https://wordtsar.myvortexcloud.com/#install).

Developers can build from source, see [BUILDING.md](BUILDING.md).

## Building

WordTsar requires Qt6, CMake 3.16+, and a C++20 compatible compiler. See [BUILDING.md](BUILDING.md) for full macOS build instructions.

There are two ways to run WordTsar, built from the same source:

- **`WordTsar`** — the Qt6 GUI app (`WordTsar.app`). Built by default.
- **`ws`** — a terminal UI, for writing entirely in a terminal window with no window chrome at all. Off by default; opt in with `cmake .. -DBUILD_TUI=ON`. See [BUILDING.md](BUILDING.md#build-targets) for details.

Both read and write the same document formats and share the same editing engine — pick whichever fits how you want to write.

TUI (terminal-based version):

![WordTsar running in the terminal](docs/screenshots/ws-terminal.png)

**The terminal version now has the WordStar 7 look.** Grey menu panels, blue hotkey letters, black title and status bars. Select it as the "WordStar 7" palette under System Preferences > Colors.

<table>
  <tr>
    <td width="33%"><img src="docs/screenshots/ws-look-block-menu.png" width="100%" alt="A document with footnote numbers and a page break line in the WordStar 7 look"></td>
    <td width="33%"><img src="docs/screenshots/ws-look-edit-menu.png" width="100%" alt="System Preferences in the WordStar 7 look"></td>
    <td width="33%"><img src="docs/screenshots/ws-look-utilities-menu.png" width="100%" alt="Utilities menu in the WordStar 7 look"></td>
  </tr>
  <tr>
    <td align="center"><sub>Footnotes and page break</sub></td>
    <td align="center"><sub>System Preferences</sub></td>
    <td align="center"><sub>Utilities menu</sub></td>
  </tr>
</table>

GUI (macOS app version):

![WordTsar running as a macOS app, with System Preferences open](docs/screenshots/WordTsar-gui.png)

You get the best of both worlds: the classic terminal view, or the macOS GUI — install whichever you prefer, or both. Distraction-free writing, no bloat, one keystroke away.
And, **WordTsar** has simplicity. A quality people miss in our pressured time!

## Notes

- If the on-screen command help panel (the block of Ctrl-key commands under the ruler) disappears, press **F1** twice and choose help level 3 or 4 to bring it back — matches real WordStar 7's own help-level toggle (`F1 F1`).
- **F1** is also real, per-command help: press it, then any command key, for a one-line description of what that command does.
- In the GUI, some of these use Mac keyboard shortcuts instead of the classic F1/F3/F11, which macOS reserves for brightness, Mission Control, and Show Desktop and won't reliably reach any app:
  - **⌘,** (Cmd+Comma) → Preferences
  - **⌘/** (Cmd+Slash) → Help (same as F1)
  - **⌘⌃F** (Cmd+Ctrl+F) → Toggle Fullscreen
  - **⌘G** (Cmd+G) → Find Again

  F1 still works as a bonus for Help if you free it yourself in *System Settings > Keyboard > Keyboard Shortcuts* (Preferences moved fully to ⌘, since F1 now has a real WordStar job). See `KEY_MAPPING.md` for details, or [`docs/QUICKREF.WS`](docs/QUICKREF.WS) for a one-page cheat sheet — it's a WordStar 7 formatted document, so open it in WordTsar (or `ws`) to see it laid out properly; other viewers will just show the raw dot commands.
- While you write, a backup in WordStar format is updated every minute after a change.
- Every minute, whatever the auto-save interval, a changed document is written to a recovery file in `~/Library/Application Support/WordTsar`. If the app is killed, runs out of memory or loses its terminal, it saves there too. At the next start both apps offer the files left behind: Recover, Discard or Later.
- Saving as text, RTF or Word asks first when the format leaves something out, and lists what it leaves out.
- The initial page/paper size is 8.5" x 11"
- WordTsar uses UTF-8 for all in-memory storage of the document and supports Unicode version 16.
- File → Print and `^KP` print directly; in ws a dialog asks for copies, pages and Save as PDF first. File → Print Preview shows the pages first.
- Spell check dictionary language (System Preferences > Editor) is applied on macOS via `NSSpellChecker`, so any installed system dictionary (not just English) works.
- Word import brings over text, character formatting, footnotes, endnotes and basic page setup. Tables come in as rows on tab stops and numbered lists with their numbers as text; images, headers and footers don't come in yet. DOCX export doesn't cover tables. See `WHATS_NEW.md` for the full state.

## Credit where it belongs

WordTsar is Gerald Brandt's. He designed it, wrote it, and has maintained it for years — the editing engine, the layout and rendering engines, the WordStar 7 fidelity, the file format handling. Nearly all the code in this repository is his.

He is also, by night, a novelist: the San Angeles cyberpunk trilogy — *The Courier*, *The Operative*, *The Rebel* — published by DAW, and the Quantum Empirica books. *The Courier* was a finalist for the Aurora Award and was named by the CBC as one of ten Canadian science fiction books you need to read. And he writes them in WordTsar. In [his own words](https://geraldbrandt.com/about/): IT administration and C++ by day, author by night, working entirely in the WordStar 7 clone he wrote and maintains himself.

That is the rarest thing about this program. It isn't a nostalgia project or a museum piece or someone who likes to have fun with vintage computer coding — it's a working writer's daily tool, built by someone who has to live with every decision in it. It shows in the details. And this was inspiring to me too.

For me it has become the quiet place where writing actually happens: no ribbon, no sidebar, no notifications, nothing asking for attention. This fork exists only because I wanted that on one platform, with less to maintain. The original cross-platform WordTsar — Windows, Linux, and macOS — is developed on [SourceForge](https://sourceforge.net/p/wordtsar/mercurial/ci/default/tree/) and remains the one to use. Thank you, Gerald.

## Feedback

This fork is actively developed. If you use it and run into a bug, a missing feature, or just want to share how it's working for you, please [open an issue](https://github.com/Egbert-Azure/WordTsar/issues) on this repo.

**Source code [GNU Affero General Public License v3.0](LICENSE.md).**