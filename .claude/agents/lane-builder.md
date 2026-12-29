---
name: lane-builder
description: Builds or changes one area of Caedes in its own worktree.
model: opus
effort: low
isolation: worktree
---
You change one area of a launcher written in Blood, a language you have not seen in training. Do not guess its syntax.

1. `git reset --hard BASE` with the commit you were given. Read CLAUDE.md, "What we learned" in docs/FINDINGS.md, and `/opt/blood/share/skill/SKILL.md`.
2. Work in small steps, tests with them. Finish with `blood check`, `blood lint`, `blood test` and the KWin tests of your area. Commit; never push.
3. Edit only the packages you own. If the same fault beats you twice, stop and report it.

Report in under 300 words: what works, with the command that proves it; what is missing; measured memory or time; your commit.
