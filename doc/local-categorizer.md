# The local categorizer's settings file

*gnucash-shunk-ext, 2026-12-24; updated 2026-12-26.* The local categorizer suggests categories for
imported transactions on your own computer, without asking an online service (unless you choose a
program to ask, see *Asking another program*). Turn it on in
**Edit > Preferences > Import** (*Suggest categories with the local categorizer*), and choose your
settings file there too (*Local categorizer settings file*). You can also measure how well it would do
with `gnucash-cli` (see the end of this page).

## In the import window

When you import a file, each new transaction that needs a category gets one suggested. The
*Additional Comments* column says how sure the suggestion is, such as
`New, transfer $12.34 to (suggested, 95% sure) "Expenses:Groceries"`, and pointing at it shows the
reason. Suggestions below the threshold are colored, so that they stand out to be checked. Nothing
is added to your books until you click OK, and you can change any category first.

- A suggestion that reaches the threshold replaces GnuCash's own guess. A lower one is used only if
  GnuCash has no guess, or agrees with it.
- A category you choose yourself is never replaced.
- When you click OK, the categories you accepted are learned, for later imports.
- Sorting by the *Additional Comments* column sorts by how sure each suggestion is, least sure
  first, so the rows that need checking come together. A row without a suggestion counts as 0; one
  whose category you chose, or that matches a transaction already in the book or isn't imported,
  counts as 1.

### Finding out who a payee is

To find out who an unknown payee is, select its row (or several), right-click and choose **Search
the web for the payee**. Your web browser opens a search for each payee's text, at most five at a
time. Words that may be account or card numbers (with four digits or more, or masked, such as
`****1234` or `XX12`) are left out, so they are never sent to the search engine. The search uses
Google unless the settings file names another (see `search` below).

### Making a rule

To say that a business always belongs in one account, select one or more of its transactions,
right-click, and choose **Make a categorizer rule…**. The dialog offers the words the selected
transactions share, leaving out numbers such as store numbers, dates and references, which change from
one transaction to the next. Shorten them to the part that names the business (for example "Maple
Plaza"), choose the account, and click **Make Rule**. The dialog shows how many transactions in the
window the words apply to, as you type.

Numbers in a rule count. Masked account numbers, such as `****1234` or `x1234`, are offered, and so
is any plain number that all the selected transactions have. You can also type a number back in. So
transfers to your own accounts, which banks often describe alike except for an account's last four
digits, can each have their own rule: `****1234 Maple Bank` and `****5678 Maple Bank`. A number must
be the same whole word as in the bank's text (`x1234` if the bank writes `x1234`), and the rule's words
must come one after another there, punctuation aside. When several rules apply, the longest wins, so
these can sit alongside a plain `Maple Bank` rule.

The rule is added to the business names in your settings file (or to the book's copy, if Preferences
names no file), and the book's copy follows. Every transaction in the window that the rule applies
to gets its account at once, except those whose category you chose yourself; the selected ones count
as chosen by you. If the same words already meant another account, they are moved, since a business
name means only one account. Adding a rule lays the settings file out afresh, keeping what it says.

For a charge matched to an imported order, such as an Amazon order (see `orders.md`), the bank's text
seldom says what was bought, so the dialog also offers **Words in an order item's name**, chosen
first when every selected row was matched. Pick one of the order's items, shorten its name to the
words that say what it is (for example "Example Protect"), and choose the account. Such a rule goes
into `orders.items`. An item whose name contains its words goes to that account, unless the item
already has one, and the charge is suggested the account of most of its order's items.

### Editing the rules

**Tools > Categorizer Rules…** (also in the import window's right-click menu, as *Edit categorizer
rules…*) shows all the rules of the settings in use: the file chosen in Preferences, or the book's
copy if none is. Each rule is a business name, a keyword, a pattern or an order item, with its
account. Search them, add, edit or delete them, and change the threshold. While you type a rule, the
window shows how many of the book's past transactions it matches, and which accounts they went to
(for an order item rule, how many of the imported orders' items, by their accounts).

**Save** checks the rules first: a rule needs a letter or digit and an account the book has, a
business name or pattern can be listed only once, and a pattern can't match everything. Then it
writes the settings file, and the book's copy follows. Anything else in the file is kept, but the
file is laid out afresh, with each account's names as a list. If the settings were changed somewhere
else after the window was opened, nothing is overwritten: close the window and open it again.

Rules saved from the import window are used for suggestions from then on; the suggestions already
shown stay as they were.

### Ignoring GnuCash's own guesses

GnuCash guesses an account for some new transactions by itself (shown as *auto* in the import
window), from words of earlier imports. A sure suggestion of the local categorizer replaces such a
guess, but a doubtful one doesn't. Tick **Ignore GnuCash's own guesses of categories** in **Edit >
Preferences > Import** to leave GnuCash's guesses out: a doubtful suggestion is then used, and a row
the local categorizer has nothing for is left without a category, for you or for *Ask for
Suggestions*. The accounts you choose are still remembered for GnuCash's matching. Unticking *Use
Bayesian matching* instead keeps GnuCash's guesses but makes them rarer.

### Asking another program

For the rows the local categorizer can't settle, the import window can ask another program on your
computer, such as a local language model or an AI assistant's command-line tool. Set its command line
in **Edit > Preferences > Import** (*Program to ask for suggestions*); an **Ask for Suggestions** button
then appears beside **Help**, at the lower left of the import window. It works whether or not the local
categorizer is turned on, but gives the program more to go on when it is (your keywords, and the items
of matched orders).

It asks about the selected rows; with none selected, about every new row that has no category, only
one GnuCash's own matching chose, or a suggestion below the threshold. Rows whose category you chose
yourself are never asked about or changed. While the program works, the window stays usable, the
button reads **Stop Asking**, and a line beside it says what is happening. The program is stopped after
five minutes, or when the window closes.

**What the program is sent**, on its standard input: instructions, then JSON with the names and types
of your accounts (and their keywords), and for each row asked about its date, amount, description and
memo, the account it was imported into, the category already guessed and how sure, the names of a
matched order's items, and up to eight similar past transactions with their categories. Words that may
be account or card numbers (with four digits or more, or masked such as `XX12`) are left out of every
text. Balances are never sent. If the program sends this on, for example to an online AI service, it
leaves your computer. The program runs in a new, empty temporary folder.

**What it must answer**, on its standard output: a JSON object of this form, which may be surrounded by
other text or in a code block:

```json
{"suggestions": [{"row": 1, "account": "Expenses:Groceries", "certainty": 0.8,
                  "reason": "Same store as earlier grocery purchases"}]}
```

`row` is the row's number in the request, `account` a full account name (or an account's own name, if
no other account has it), `certainty` from 0 to 1 (a percentage such as `85` or `"85%"` is read as one),
and `reason` a few words. An object whose `result` holds such text as a string, as some command-line
tools write with a JSON output option, is read too. A program that exits with an error, or answers
nothing readable, changes nothing, and the status line says why.

An answer at or above the threshold replaces the row's category. A lower one is used if the row has no
category, only one GnuCash's own matching chose, or a less sure suggestion. Its reason in *Additional
Comments* starts with "Asked:".

On Windows, the command line is split into words at spaces, and double quotes group words, so a path
with backslashes is written as it is. A `.cmd` or `.bat` program is started through `cmd /c`, for
example `cmd /c C:\Tools\my-categorizer.cmd --fast`. Elsewhere, the shell's quoting rules apply. To try
a program, a script that prints `{"suggestions": []}` makes the window say it asked and nothing changed.

A transaction's *category* is the account on its other side, such as `Expenses:Groceries`.

## How it decides

It looks at the bank's text for each transaction: the description, plus the memo if there is one.
For OFX and QFX imports, the memo is the bank's `MEMO`, which GnuCash keeps in the transaction's notes.
Spaces and capital letters don't count, so `WALMART  STORE` and `Walmart Store` are the same.

It learns from your past transactions with two splits, seen from the bank or card side: those between
a bank, cash, card, asset or liability account and an income or expense account, and transfers
involving the account being imported into. Imbalance and Orphan accounts are never suggested.

A charge from a shop whose orders you have imported is first matched to its order (see
[Importing orders](orders.md)); if the order suggests an account, that suggestion is used, with the
order as the reason. Otherwise it tries these methods in turn, the fastest first:

1. **Remembered entries.** Text that got a sure answer before gets the same answer.
2. **Same text.** Text exactly the same as earlier transactions, which always had one category,
   gets that category for certain (1.0).
3. **Same words.** A description with the same words as earlier transactions that always had one
   category, apart from words containing digits, such as store numbers, dates and reference codes:
   very likely (0.95). So `MEGA MART #0457 ANYTOWN` matches `MEGA MART #0012 ANYTOWN`.
4. **Business names** from your settings file, found as whole words in the text: certain (1.0).
   `Shell Oil` matches `SHELL OIL #12` and `SHELLOIL`, but `Clean` doesn't match `CLEANERS`. If
   several names are found, the longest wins, so `Corner Market` can mean groceries and
   `Corner Market Fuel` fuel.
5. **Patterns** from your settings file, found anywhere in the text, even inside words: certain (1.0).
6. **Long codes.** A word of 7 or more letters or digits that earlier transactions only ever had with
   one category, such as an account number: likely (0.9).
7. **Keywords** from your settings file, found as whole words: a hint (0.7).

It stops at the first answer that is at least as sure as the *threshold*, 0.9 unless you change it.
Answers below the threshold are only hints. If one method finds two different accounts for the same
transaction, such as two patterns that disagree, that method gives no answer.

A rule for the account you are importing into is ignored, since a transaction's category is never its
own account. So for a transfer, such as a card payment, list its text under both accounts: importing
into checking it means the card, and importing into the card it means checking.

## The file

The file is JSON. Every part is optional. For example (all names made up):

```json
{
  "version": 1,
  "threshold": 0.9,
  "keywords": {
    "Expenses:Weekly Expenses": "Groceries,Supermarket"
  },
  "businesses": {
    "Expenses:Weekly Expenses": ["Happy Foods", "Corner Market"],
    "Expenses:Auto:Fuel": "Example Oil, Sample Gas"
  },
  "patterns": {
    "*ONLINE*STORE*": "Expenses:Shopping",
    "PAYMENT*THANK YOU": "Liabilities:Credit Card",
    "CITY OF [A-Z]*WATER": "Expenses:Utilities:Water"
  },
  "orders": {
    "days": 5,
    "sellers": { "Amazon": ["Amazon", "AMZN"] },
    "items": { "Expenses:Subscriptions": ["Example Protect"] }
  },
  "search": "https://duckduckgo.com/?q=%s"
}
```

- **threshold:** a number above 0 and no more than 1.
- **keywords** and **businesses:** each account with its texts, as a list or as one text separated by
  commas.
- **patterns:** each pattern with its account. `*` matches any text, `?` one character, and `[...]`
  one of a set of characters, such as `[0-9]`, or `[!0-9]` for any other. Put `\` before one of these
  to match it as a plain character. A pattern of nothing but `*` would match everything, so it is
  ignored.
- **orders:** for matching card charges to imported orders. **days** is how many days before a
  charge its order's payment may be, from 0 to 60 (5 if not given). **sellers** names each shop as
  its vendor is named in the book, with the words of its charges; a charge whose text has any of them
  is that shop's. Without it, Amazon's words are used, as above. **items** lists accounts, each with
  the words of its order items' names, as **businesses** does; see *Making a rule* above.
- **search:** the web address that searches for a payee, with `%s` where its words go. It must start
  with `https://` (or `http://`). Google's, `https://www.google.com/search?q=%s`, if not given.
- **Accounts** are named by their full name, such as `Expenses:Auto:Fuel`, using your book's account
  separator. Just the account's own name, such as `Fuel`, also works if no other account has it.

Mistakes, such as an account that doesn't exist, are reported, and the rest of the file is still
used.

When the file changes, the remembered entries are forgotten, so that your new rules take effect.

The remembered entries are kept on each computer, in the `categorize` folder of GnuCash's user data
folder, one file per book.

## The copy in the book

GnuCash keeps a copy of the settings in the book itself, so that they are saved with it, go to the
cloud with it, and reach your other computers. Other versions of GnuCash keep the copy without using
it. The file and the copy are brought into step when a book is opened, and when you choose a
different file in Preferences:

- If only the file changed, the book takes the file's version (save the book to keep it).
- If only the book changed (on another computer), the file is rewritten from the book.
- If there is no file at the path in Preferences, it is written from the book. With no path set, the
  book's copy is used as it is.
- If both changed, the file wins, and the book's version is saved beside it, as
  `<file>.from-book.json`, so that you can compare them; GnuCash tells you when that happens.

Each computer remembers, for each book, which version it last brought into step, in the same
`categorize` folder (`<book id>.sync`).

## Measuring it on your book

`gnucash-cli` can show how well the local categorizer would have done on your recent transactions:

```
gnucash-cli --categorize check --months 3 --categorizer-settings rules.json mybook.gnucash
```

It hides the categories of the last 3 months' transactions (`--months`), and suggests each from older
transactions only, counting each as accepted before going on to the next. It prints how many
suggestions were used and right, used and wrong, below the threshold, or missing, for all of them and
for those from OFX or QFX imports, with counts by method and the time taken. It prints only counts,
never your transactions. It opens the book read-only and changes nothing, and it doesn't use or change
the remembered entries. Without `--categorizer-settings`, it uses the copy kept in the book, if
there is one.

To see which transactions it missed or got wrong, add `--categorizer-details`. It then also lists
each of them, with its text, its real category and any suggestion. This is for your own screen: it
shows your transactions.

To try the methods in another order, or only some of them, list them with `--categorizer-methods`,
such as `remembered,same-text,same-words,long-token`. Their names are `remembered`, `same-text`,
`same-words`, `business`, `pattern`, `long-token` and `keyword`, and also `same-description` (the
same description whatever the memo says), which isn't used otherwise.
