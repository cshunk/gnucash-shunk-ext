# Changes in gnucash-shunk-ext

What this personal fork adds to GnuCash, newest first. It is unmaintained and alpha quality; see the
notice at the top of `README`. GnuCash's own history is in `ChangeLog.*` and `NEWS`, which this fork
doesn't change.

The fork is based on GnuCash's `future` branch (the development of GnuCash 6), and calls itself
version 5.90. It has no releases: each entry is dated by when it was committed.

## 2026-12-26

### Added
- **View Order in the import window.** Right-click a transaction matched to an order, such as an
  Amazon order, and choose *View Order* to see the whole order in the Imported Orders window.
- **Rules on order items.** A categorizer rule can name words in an order item's name, such as a
  subscription plan's, instead of the bank's text, which for Amazon charges seldom says what was
  bought. *Make a categorizer rule…* offers it for transactions matched to orders, and the
  Categorizer Rules window edits these rules too. They are kept in the settings file as
  `orders.items`.
- **A progress window while orders import.** Importing a year of orders takes a while; a small window
  now shows each step.
- **Ask for Suggestions.** A button beside *Help* in the import window asks a program you choose in
  Preferences (such as a local language model or an AI assistant's command-line tool) to suggest
  categories for the rows still lacking a sure one. It runs in the background and can be stopped. What
  is sent and what the program must answer are in `doc/local-categorizer.md`.
- **Ignore GnuCash's own guesses.** A Preferences option leaves out the accounts GnuCash's own
  matching guesses in the import window, so a doubtful local suggestion is used instead, and a row
  with no suggestion is left for you or for *Ask for Suggestions*.

### Changed
- In the import window, sorting by *Additional Comments* sorts by how sure each suggested category is,
  least sure first, so the rows to check come together.
- Import Orders brings GnuCash's other windows up to date once, at the end, instead of after every
  order.

### Fixed
- Reading Amazon Order History Reporter's orders table could lose item names. Import the orders table
  again to restore any that are missing.
- The categorizer builds on a Mac, where Boost's json library may be missing: it is then compiled from
  Boost's headers.

## 2026-12-25

### Added
- **Order import** (`doc/orders.md`): *File > Import > Import Orders…* reads the two CSV tables of the
  Chrome extension *Amazon Order History Reporter* into the book, as GnuCash vendor orders. They can
  be imported again; orders are merged by order number.
- **Matching card charges to orders**: charges already in the book are linked to the orders they
  paid, and in the import window a new Amazon charge is suggested the account of what its order
  bought. Accounts are learned from earlier orders' items, by product, name and Amazon category.
- **Imported Orders window** (*Tools > Imported Orders…*): orders with their items, amounts, payments
  and linked charges; items' and orders' pages open in the web browser, and charges in their
  registers. *View Order* in a register's Transaction menu opens it at the transaction's order.
- **Local categorizer in the import window**: each new transaction is suggested a category, with how
  sure it is and why.
- **Make a categorizer rule** from selected transactions in the import window; numbers such as an
  account's last four digits count.
- **Categorizer Rules window** (*Tools > Categorizer Rules…*) to see and edit all the rules.
- **Search the web for a payee**: a right-click item in the import window opens a search in the web
  browser, leaving out words that may be account numbers.

### Changed
- The tip of the day is off by default.

### Fixed
- Vendor orders now survive saving to an SQLite book.

## 2026-12-24

### Added
- **Local categorizer** (`doc/local-categorizer.md`): suggests categories for imported transactions on
  this computer, from the book's past transactions and a settings file of business names, keywords
  and patterns. A copy of the settings is kept in the book and kept in step with the file.
  `gnucash-cli --categorize check` measures how well it would have done on a book.
- **Sign in to the cloud with Google**, exchanged for temporary AWS credentials, instead of an access
  key.
- **Open from Cloud**, for a computer that doesn't have the file yet.
- **Windows setup program** (`packaging/windows`), made with Inno Setup, which installs beside an
  official GnuCash.
- **Mac build scripts** (`packaging/macos`), and `bundle-app.sh`, which makes a Mac app with its own
  name, identifier, preferences and data folder, so it can sit beside an official GnuCash.

### Fixed
- On a Mac, the tests no longer touch the real GnuCash data folder.

## 2026-12-19 to 2026-12-23

### Added
- **Cloud saving** (`doc/cloud-saving.md`): a book file is kept in step with a copy in an Amazon S3
  bucket, when it is opened, saved and closed, with history copies. When the cloud copy was changed
  on another computer, GnuCash asks which version to keep. Set up on the *Cloud* page of Preferences;
  the secret is kept in the system's credential store.
