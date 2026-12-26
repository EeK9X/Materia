# Threat model of the Rust preview

`docs/threat-model.md` holds: same things to protect, same outside data, same limits. This lists what is different.

## Different from the C++ version
- Two versions of Materia, one game. When the normal Materia, or FF7R Loader on its own, is in the game folder, the preview writes nothing there. Its own list, backups and marks have other names, so neither version can take the other's files for its own.
- Updates come from the `rust-builds` branch of this repository: one small file over HTTPS, at most once a day at the start or on click. A download happens only on click, must match the SHA-256 and be a newer version of this app. The old version comes back when the swap fails.
- Settings of the normal Materia are only read, after a question.
- SCSKiller's folder is remembered in the preview's own settings, not in the game folder.
- `unsafe` is only around Windows calls and the places in the game that the loader hooks. Each has its reason beside it, and the build stops without one.
- Inside the game a failure in one feature turns that feature off. The game goes on.
- A crash of the app writes a short text in `Data`: version and place in the code. Nothing is sent.
- Third-party code: Microsoft's `windows` packages, Rust's standard library, the MinGW-w64 start code, MinHook, Dear ImGui and ReShade's add-on headers. `Cargo.lock` fixes the versions, and `package.sh` refuses other packages.
- The programs take Windows' DLLs from Windows' own folder. The release build stops when a file asks for a DLL that doesn't come with Windows.

## Not defended against
As in `docs/threat-model.md`: someone who uses the same Windows account, a harmful mod the user installs, the owner's GitHub account, and other tools that change the same files at the same time. The builds are not code-signed.
