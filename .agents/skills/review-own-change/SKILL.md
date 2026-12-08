---
name: review-own-change
description: >-
  Review a change you have written before a pull request is opened for it: run the review plugin
  over it, take the simplifications, skip the nits, verify the other findings by running them, fix
  the ones that check out, and repeat. Read when a change is ready for a pull request, and again
  after fixing what a review found.
license: GPL-2.0-or-later
---

# Reviewing your own change

The first version of a fix handles the steps in the issue, and the tests written with it pass.
What is still missing is found in review, and it is better found before the pull request is opened
than by a maintainer or a player afterwards.

When the change is ready for a pull request:

1. Run the [pr-review-toolkit](https://claude.com/marketplace/plugins/pr-review-toolkit) plugin
   over it.
2. Accept any simplifier suggestions as-is.
3. For the other reviewers, ignore nit findings.
4. Empirically verify the non-nit findings that are left. Reproduce each one by running it, on the
   merge base and on the branch (see "Tests" in `AGENTS.md`), not by reading the code.
5. Fix those that check out.
6. Do this on a loop until it is good enough. The fixes are a new diff, so they go through the same
   steps.

Then open the pull request with the `open-pr` skill.
