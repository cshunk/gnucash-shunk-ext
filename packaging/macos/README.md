# Building on a Mac

Written 2026-12-24 for gnucash-shunk-ext. Tried on an Apple M1 with macOS 27.3 and Command Line Tools
27.3 (Apple clang 21).

These scripts build GnuCash with the libraries that its own Mac tests use, so there is no need to
build those first. They are for Apple chips only. Everything else goes in `~/gcdev`, or the folder
named by `GCDEV`.

1. Install Apple's Command Line Tools, version 27 or so: those of 2023 are too old.
2. Make the folder that the libraries must be in. This needs an administrator, but doesn't make a
   user account:

   ```
   sudo mkdir -p /Users/runner/gnucash
   sudo chown -R "$(id -un)" /Users/runner
   ```

3. Run `setup-deps.sh` once. It downloads the libraries, googletest and ninja, and checks them.
4. Run `build-gnucash.sh`. It takes a few minutes.
5. Run `test-gnucash.sh`. It briefly keeps a made-up secret in your keychain.
6. Run `start-gnucash.sh`, with a file to open if you like.

`start-gnucash.sh` keeps settings and data apart from any installed GnuCash. Settings are forgotten
when it quits.

7. Run `bundle-app.sh` to make an app with everything inside, in `~/gcdev/app`.

## The app

`GnuCash Shunk Ext.app` can be used beside the official GnuCash. It has its own icon, identifier
(`io.github.cshunk.gnucash-shunk-ext`), preferences, and data folder
(`~/Library/Application Support/GnuCash Shunk Ext`).

- It is signed only for the Mac it was made on. It hasn't been prepared for giving to others: that also
  needs the licenses of the libraries inside.
- Open files with File > Open. GnuCash doesn't open files double-clicked in the Finder.
- It needs the macOS version it was built on, or later.
- `webkit-process.cpp` makes the two programs that draw reports, which the prebuilt libraries lack.
  WebKit's JavaScript compiler is turned off in them, because it crashes on macOS 27.
- It has no Python console, online price quotes or built-in manual.
