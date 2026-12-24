# Windows setup program

Written 2026-12-24 for gnucash-shunk-ext.

These two files make a 64-bit Windows setup program from an MSYS2 UCRT64 build of GnuCash:

- `bundle.sh` copies the installed build into a folder and adds what GnuCash needs from MSYS2: the
  libraries the programs use (found by reading the programs with `objdump`), Guile, the GTK icons,
  schemas and image loaders, the database drivers, the AqBanking and OFX data, and the translations.
  Then it runs Inno Setup's compiler on `gnucash.iss`.
- `gnucash.iss` is the Inno Setup script. It installs to `Program Files\GnuCash-shunk-ext`, under
  its own id, so it never takes the place of an official GnuCash in the list of programs. It warns
  if an official GnuCash is installed.

## Making it

1. Build GnuCash in the MSYS2 UCRT64 shell with an install prefix of your choice, and run
   `ninja install`.
2. Install [Inno Setup 6](https://jrsoftware.org/isinfo.php), for example with
   `winget install JRSoftware.InnoSetup`.
3. In the UCRT64 shell, run:

   ```
   packaging/windows/bundle.sh <install prefix> <build folder> <output folder>
   ```

   The setup program goes into the output folder. It takes about five minutes.

## What it needs on the computer it's installed on

- 64-bit Windows 10 or 11.
- The Microsoft Edge WebView2 Runtime, which draws the reports. Windows 11 has it.

Online price quotes (Finance::Quote) aren't included, because they need Perl.
