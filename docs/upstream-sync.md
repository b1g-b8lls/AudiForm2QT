# Keeping up with AudiForm 2

AudiForm2QT is AudiForm 2's Rust core under a Qt interface. When AudiForm 2
releases, the update arrives in two halves that move at their own pace:

| | What it is | How it arrives | Recorded in |
|---|---|---|---|
| **Core** | engine, DSP, effects, file formats, plug-in host, separation (`upstream/crates/*`) | move the submodule; nothing to port | the `upstream` submodule commit (the *core pin*) |
| **Interface** | upstream's egui app (`upstream/app/src/*`) | carried into our Qt files by hand | `docs/upstream-ui-base` (the *UI base*) |

So the core pin can run ahead of the UI base: the program gets upstream's
engine fixes at once, and its new buttons and panels as they are ported.

All of it goes through `scripts/upstream-sync` (Python 3, no packages needed).

## When upstream releases

```bash
scripts/upstream-sync status          # core pin, UI base, upstream's latest
scripts/upstream-sync bump --qt --commit   # core only: submodule → latest tag; check, test, lint, GUI tests; commit
scripts/upstream-sync report --to HEAD --out upstream-report.md
```

`bump` stops and says how to go back if anything breaks. What breaks is
almost always one of:

- **A core API changed** (a compile error in `rust/`). Fix it in
  `af2_appcore` or `af2_bridge`. The C++ side only sees the bridge's own
  types (`rust/af2_bridge/src/lib.rs`), so it shouldn't need to change: keep
  it that way, rather than passing upstream types through.
- **A test of ours pinned upstream's data** (a model list, a default, a
  label). Test what the port does with it, not upstream's exact values.
- **A `[patch]` changed** in `upstream/Cargo.toml`. A patch only applies from
  the root workspace, so ours repeats it: copy the change to `Cargo.toml`.
- **A new crate the bridge needs.** Add it to `rust/af2_bridge/Cargo.toml`
  (and `af2_appcore` if the model uses it).

The report is a checklist in Markdown: the core crates that changed (and
whether we use them), each changed `app/src` file with the Qt files that
carry it, new upstream files (new features), removed ones, new assets and
the commit list. Work down it; for each item:

```bash
git -C upstream diff <ui-base> HEAD -- app/src/<file>   # what changed there
```

When the interface is level with the core pin:

```bash
scripts/upstream-sync map-check       # every app/src file has a line in the map
scripts/upstream-sync mark-ported     # UI base → the core pin
```

and update `docs/parity-qt.md`'s "Checked … against" line.

Big releases go well split by area (multitrack, effects, chrome…) between
two to four people or agents, each with their own files and build directory.

## The map

`docs/upstream-map.tsv` says, for every upstream `app/src` file, which of our
files carry it (`-` = deliberately not carried over, `?` = not found in the
port yet). It's how the report turns "upstream changed `files_panel.rs`" into
"look at `src/widgets/FilesPanel.cpp`". When you port a new upstream file or
move code between our files, update its line; `map-check` lists what's
missing or points at files that are gone.

Where it helps, also name the upstream file in a comment where you port it
(`// upstream: app/src/ruler.rs`), as most of the code already does.

## Automatically

`.github/workflows/upstream-watch.yml` checks every day (and on demand from
the Actions tab). When AudiForm 2 has released past the core pin it:

1. tries the release on the runner: Rust tests, clippy, the Qt build and the
   GUI tests, with Qt 6.8;
2. if they pass, pushes a branch `core/<tag>` that moves **only the core**
   (the `upstream` submodule and `Cargo.lock`), starts CI on it and opens a
   pull request: merging it updates the core;
3. opens an issue, "Upstream AudiForm 2 <tag>", that mentions the
   repository's owner (so GitHub notifies you, by email if that's on) with
   the result, the pull request, and the interface checklist.

A release is handled once: while its issue is open, the daily run skips it
(run the workflow by hand to try again). If the core breaks, there is no
pull request and the issue carries the log; fix it locally with
`scripts/upstream-sync bump <tag> --qt`.

For Actions to open the pull request itself, turn on *Allow GitHub Actions
to create and approve pull requests* (Settings › Actions › General);
without it the issue links to the pushed branch's "create pull request"
page instead.

Locally, `scripts/upstream-sync status --notify` shows a desktop
notification when a release is out (e.g. from cron or a login script), and
`scripts/upstream-sync bump --qt --commit` updates and commits only the core.

## Rules that keep updates cheap

- Don't edit anything under `upstream/`. A fix the core needs goes to
  AudiForm 2 as a pull request; until it's merged, work around it in
  `af2_appcore`.
- Use the core through its public API, and read its values (lists of
  models, effects, presets, defaults, ranges) at run time rather than
  copying them into C++, so new ones appear without a port.
- Keep upstream-specific logic in `af2_appcore` / `af2_bridge` (Rust, close
  to the core, cheap to adapt) and drawing and widgets in C++.
- Avoid Qt APIs newer than 6.8 (CI's version).
