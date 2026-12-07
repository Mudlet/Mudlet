---
name: review-own-change
description: >-
  Check a change you have written before committing it, calling it done or opening a pull request:
  review the diff as a skeptic, run what that finds, fix, review the fixes, and show that the tests
  can fail. Gives the rounds to go through and the questions to put to the diff. Read before
  committing any change beyond a few lines, and again after applying review findings.
license: GPL-2.0-or-later
---

# Reviewing your own change

## When to use

- The change is written and its tests pass, and you are about to commit it, hand it over or open a
  pull request.
- You have just fixed what a review found, yours or a reviewer's. Those fixes are a new diff.

Not for a typo, a comment or a few lines of documentation.

The first version of a fix handles the steps in the issue, and the tests written with it check the
design you already had in mind, so they pass. What is still missing only shows when the change is
attacked, and that is better done here than by a reviewer or a player.

## The rounds

1. **Review the whole diff against the merge base**, not your memory of it. A new file that git
   does not track yet is left out of a diff, so run `git status --porcelain` first and mark each
   new file that belongs to the change with `git add -N <path>`. After that,
   `git diff $(git merge-base upstream/development HEAD)` has all of it. Go through the questions
   below. Where your tool can start a reviewer that has not seen your reasoning (a subagent, a
   review command), use one as well, and give it the diff, not your conclusion.
2. **Run every finding.** "Behaviour changes for X, probably fine" is a reproduction handed to you.
   Write a probe for X and run it on the merge base and on the branch (see "Tests" in `AGENTS.md`).
   A finding dismissed by reading is the one a reviewer raises later.
3. **Fix what holds up**, in commits of their own, each with a test that fails without it.
4. **Review the fixes.** Go back to step 1 with the new diff. Stop when a round ends with no change
   to the code.
5. **Break the tests** (below), then format and commit.

Only then open the pull request (the `open-pr` skill). Every push after it opens runs CI and the
automated reviewers again, and people review whatever is there when they look.

Take one change through all of this before starting the next.

## Questions for the diff

### Is the issue's path the only one?

The steps in an issue are one way into the broken state. List every other way the app gets there,
and try each:

- **State that is already there.** The widget holds the focus before its window is styled. The popup
  is open when the restyle arrives. The profile was saved by an older version.
- **Each focus reason.** Tab, Shift+Tab, a shortcut (`Qt::ShortcutFocusReason`), a click,
  `setFocus()` from code, the window coming back from another window. A shortcut can be taken at
  `ShortcutOverride`, so no `KeyPress` reaches the widget. Shift or Ctrl pressed alone is a key
  press too.
- **Changes while the window is open.** An appearance switch restyles everything, and a `setText()`
  on the way drops a label's selection. A script sets a font or stylesheet (`setAppStyleSheet()`).
  A resize, a hide and a show.
- **Both directions and the whole trip.** Forwards and backwards, light and dark, and a save then a
  load of a real file, not a call to the migration function.

### What else does the change reach?

- **Callers.** When a function gains reach (a new hook, a new lookup, new kinds of object), grep
  every caller in the repository, `src/mudlet-lua` included. A call site that did nothing before
  may do something now.
- **What the old mechanism also did.** Setting a Tab chain moves where a window's focus starts. A
  repolish hands a view back the palette it had before its stylesheet. Content moved out of a
  `QLabel`'s pixmap is no longer in its `sizeHint()`.
- **How far a rule goes.** A stylesheet rule on a widget reaches its children: a selection colour
  on `QComboBox` also colours the text selected in an editable box's own field.
- **Input that used to work.** Where a path now refuses something, list what `development` accepted
  and the branch does not: a PNG saved as `.svg`, a font name only the platform resolves. A break
  made on purpose goes at the top of the pull request description, and is the maintainers' call
  ("Script backwards compatibility" in `AGENTS.md`).
- **The neighbours.** How do the sibling functions order the same lookup, validate the same
  argument (`qIsFinite()` on a number), report the same failure? Match them.
- **The rules for the area.** The `design-language` skill for anything a user sees; "Event names"
  and "Script backwards compatibility" in `AGENTS.md` for events and the Lua API.

### What happens when it is torn down?

For every new `connect()` and event filter, work out what fires while the object is being
destroyed. `~QDialog` hides the window, the hide moves the focus, a field commits on losing it,
and its signal arrives at a slot of an object whose members are already gone. `~QWidget` sends a
`FocusOut` after the subclass has deleted what a filter points at. Disconnect in the destructor, or
hold the other object in a `QPointer`.

A side effect comes after the operation it depends on has succeeded, never before it.

### Does every state and input have an answer?

- **States by operations.** For an API that keeps state, write down the states (nothing set, an
  image, a movie, text) and the operations (set, change, reset, resize), then run every pair in both
  orders. The return value in each cell is part of the contract: `true` for a call that did nothing
  is a finding.
- **Both ways in.** A Lua function and its Geyser wrapper get the same bad inputs and must fail the
  same way.
- **Numbers.** `NaN`, infinity, negative, zero, huge.
- **Lua truth.** `""` and `0` are true in Lua. Never truth-test a field that defaults to an empty
  string.
- **Guesses.** Where the code infers what the caller meant by comparing data, find two different
  intentions that give it the same data. That case is the bug.

### Is everything the diff states true?

- **Guarantees in comments.** For each sentence in the diff that leans on other code ("the ink is
  walked to read on this wash", "always called before X"), open that code and check it covers this
  use.
- **Data made usable.** Whatever the change turns from text into something a player acts on (a link,
  a handle, a path, an address), check each value against its source.
- **Checkers, parsers and scanners.** List what the code assumes about its input (a call fits on one
  line, only names are camelCase) and write one fixture that breaks each assumption. A clean run
  over today's tree says nothing about a shape the tree does not have yet.

## Break the tests

`AGENTS.md` asks that a new test fails without the fix. That shows the one bug is caught. Also:

- **One behaviour, one red test.** For each behaviour the commit message claims, name the test that
  goes red when it breaks. Then break it (delete the block, flip the condition, return a constant)
  in a throwaway build and watch that test fail. Where nothing fails, the test is missing.
- **One path, one case.** Each way in from the first question gets a case of its own.
- **Measure the result, not the mechanism.** Read the painted pixels, not the palette entry you
  believe feeds them. Go through the saved file, not the function you believe writes it.
- **A fixture that can show the property.** A symmetric image cannot show a rotation, and an opaque
  one cannot show blending.
- **What the test needs from the machine.** Fonts installed, the locale, a window that is active, a
  list the platform draws itself (macOS). `QSKIP` with the reason where the need is not met, never
  a failure. A green run on your machine is one platform: reason through the other two (fontconfig
  aliases, where the focus goes when a popup closes, whether a shown window is active) before CI
  has to.

## What to report

In the hand-off or the pull request description: what the rounds found and what was fixed, which
platforms the tests ran on, and what you chose not to check.
