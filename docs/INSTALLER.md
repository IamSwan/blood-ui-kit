# A setup for your app

`installer/` is a setup made of the kit: a small window that installs, updates and removes an app, with
[Inno Setup 6](https://jrsoftware.org/isdl.php) at work behind it. It installs for one user, without administrator rights, on
64-bit Windows from version 1809. One file, `Lumen-Setup-1.4.0.exe`, holds the window and the package.

```
installer\build.ps1        # the sample app "Lumen", into out\setup
installer\test.ps1         # installs, updates and removes a test app for real, on a desktop of its own
```

For an app of your own nothing has to be copied but two files. Have this repository beside the app, for example as a submodule:

1. Copy `installer/app.iss` into your app and fill it in: names, version, icon (an `.ico` that exists before the build), folders, up to
   two switches and the sentences of the app. The window reads the same file, so nothing is said twice. Never change `AppId` later.
   For an app that is out already, take the `AppId` it has: the new setup then updates it. A GUID in braces, as the wizard of Inno
   Setup makes it, is written here with one brace on each side (the wizard's script doubles the first). The `AppId` is also the
   AppUserModelID of the shortcuts, except one with a brace: those shortcuts get none, which suits an app that sets none on its
   windows. `setup.iss` says what to do for one that does. An `AppId` has at most 57 characters.
2. When the app needs more than files and shortcuts, copy `installer/setup.iss` as well. It is a plain script of Inno Setup: a task for
   each switch, registry entries, code of its own. Keep its last line, the `#include` of `window.iss`, with the way to this
   repository. It does the rest: it closes the running app, stops before anything is changed when a file is in use, tells the window
   how far it is, and makes "Uninstall" in Windows open the window.
3. The app needs an argument that ends the running one and may take a while (`QuitArgument`). Without one, people are asked to close it.
4. Build:

   ```
   kit\tools\release.ps1 app.main out\stage\app.exe
   kit\installer\build.ps1 -App app.iss -Script setup.iss -Stage out\stage -Out out\setup
   ```

   `-Stage` is a folder with exactly the files to install. There are also `-Version`, `-Icon`, `-Sign`, `-Iscc` and `-Blood`. A warning of
   Inno Setup ends the build. Give the icon frames up to 256 px: the window scales one down to the size the screen needs, and can
   only make a picture larger than every frame soft.

An app that used the setup of native-ui-kit can take its `app.iss` and `setup.iss` as they are: the installations stay the same.
What setup leaves alone:

- A folder below the folder of the app that has become a junction or a symbolic link is unlinked before an installation,
  an update or a removal touches a file: the link goes, what is behind it stays. Where the link can't be removed, a file
  stands there or Windows won't say what does, setup changes nothing and says why. Only the folders of the version that is
  installed or removed are looked at. `build.ps1` passes them as `/DFolders`; `setup.iss` and `window.iss` stop the
  compilation without it.
- The folder of the app itself may be a link. Inno Setup's RedirectionGuard, which is on, follows only a junction that an
  administrator made: with one made without admin rights, setup stops on recent Windows.
- A shortcut with the app's name, in the Start menu or on the desktop, is replaced or removed only if it leads to this
  installation.
- "Delete my data" deletes the whole data folder, but nothing behind a link. A data folder that is a link, or that can't
  be looked at, stays, and the window says so.

In the code of `setup.iss`, `SayWhy('...')` before a failure of your own is the sentence the window shows, and
`DeletesData := False` in an uninstall event keeps the data. The other sentences of the window are in `installer/words.blood`.

Scripts and winget run the setup without a window:

| Argument | What it does |
|---|---|
| `/SILENT` (also `/VERYSILENT`) | No window. It returns when it is done. |
| `/TASKS=a,b` | The switches that are on, by the name of their task. Without it they stay as they were. |
| `/REMOVE` | Removes the app. Its data stays. |
| `/DELETEDATA` | With `/REMOVE`: the data goes too. |
| `/LOG=file` | Writes a log. Without it there is one only after a failure, in the temporary folder. |

It returns 0 when it is done, 1 when it failed, 2 for an argument it does not know, 3 when the window for this app is open, and
4 when the app is removed but some of its data is still there. `uninstall.exe` in the folder of the app hands over to a copy
of itself and returns at once; scripts take `QuietUninstallString` from the uninstall entry (`unins000.exe /VERYSILENT`, with
`/DELETEDATA` when the data is to go).

## macOS and Linux

The setup is for Windows. `tools/package.sh` packs an app for the other two, on a machine of that system:

```
sh tools/unix.sh build app.main --release -o out/app
sh tools/package.sh out/app "My app" my-app 0.1.0 template/app.ico out/package
```

The title is the one of the window: on Linux Blood names the window after it and after the program file, and a desktop finds the
icon by that name. The `.ico` needs a frame of 256 px saved as PNG.

- **macOS:** `My app.app` and a disk image with it and a link to Applications. An app others download has to be signed and
  notarised by an Apple developer account, or they have to allow it in Settings > Privacy & Security. `SIGN="Developer ID
  Application: ..."` signs it; notarise the disk image with `xcrun notarytool`. Neither was tried, for want of an account.
- **Linux:** an archive. `./install.sh` puts the app into `~/.local/opt`, with an entry in the menu and its icons, and brings
  an older one up to date; `./install.sh --remove` takes all of it away. `libwgpu_native` comes along, as no distribution has it.
  The program needs a glibc at least as new as that of the machine that built it.

`tools/package-test.sh` installs, starts, updates and removes both, for a build machine.
