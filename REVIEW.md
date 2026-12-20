# Review instructions

Important here means a change that could overwrite or delete a game or user file without restoring it on Restore vanilla or Uninstall, or let the loader patch a game address it hasn't matched by signature and cross-checked (a game crash). Data loss, a broken update or uninstall, a crash, and personal data or secrets in code or builds are always Important.

- A claim about behavior needs a file and line as evidence, not a guess from names.
- If a bug is part of a pattern, say so and list every place.
- An existing test that was changed or deleted needs a reason in the PR description; flag it if there is none or the test got weaker.
- Check the `CLAUDE.md` rules a test can't: no new dependency, network use or background process unless asked; everything in the app's `Data` folder and every file Materia replaces in the game backed up first; risky features (hooks, DX12, per-frame work) stay Experimental, off by default and fully reversible; the update check runs at most once a day, stays silent offline and never downloads; text sizes and fonts follow the 14/12/16-20 px rule; Materia bundles no mods.
- Skip what the tests and `tools/lint.sh` already check (US English, themed dialogs, personal paths, unused control ids), generated files and build output.
- Style and naming are Nits. Report at most five.
