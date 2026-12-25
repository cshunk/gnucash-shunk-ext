# The local categorizer's settings file

*gnucash-shunk-ext, 2026-12-24.* The local categorizer suggests categories for imported transactions
on your own computer, without asking an online service. It isn't yet connected to the import window,
so this file isn't used by GnuCash yet. It describes the settings file, so that you can prepare one.

A transaction's *category* is the account on its other side, such as `Expenses:Groceries`.

## How it decides

It looks at the bank's text for each transaction: the description, plus the memo if there is one.
Spaces and capital letters don't count, so `WALMART  STORE` and `Walmart Store` are the same.

It tries these methods in turn, the fastest first:

1. **Remembered entries.** Text that got a sure answer before gets the same answer.
2. **Same text.** Text exactly the same as earlier transactions, which always had one category,
   gets that category for certain (1.0).
3. **Business names** from your settings file, found anywhere in the text: certain (1.0).
4. **Patterns** from your settings file, found anywhere in the text: certain (1.0).
5. **Long codes.** A word of 7 or more letters or digits that earlier transactions only ever had with
   one category, such as an account number: likely (0.9).
6. **Keywords** from your settings file: a hint (0.7).

It stops at the first answer that is at least as sure as the *threshold*, 0.9 unless you change it.
Answers below the threshold are only hints. If one method finds two different accounts for the same
transaction, such as two business names that disagree, that method gives no answer.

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
  }
}
```

- **threshold:** a number above 0 and no more than 1.
- **keywords** and **businesses:** each account with its texts, as a list or as one text separated by
  commas.
- **patterns:** each pattern with its account. `*` matches any text, `?` one character, and `[...]`
  one of a set of characters, such as `[0-9]`, or `[!0-9]` for any other. Put `\` before one of these
  to match it as a plain character. A pattern of nothing but `*` would match everything, so it is
  ignored.
- **Accounts** are named by their full name, such as `Expenses:Auto:Fuel`, using your book's account
  separator. Just the account's own name, such as `Fuel`, also works if no other account has it.

Mistakes, such as an account that doesn't exist, are reported, and the rest of the file is still
used.

When the file changes, the remembered entries are forgotten, so that your new rules take effect.
