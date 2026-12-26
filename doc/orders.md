# Importing orders

*Added 2026-12-25 for gnucash-shunk-ext.*

A card charge from an online shop says nothing about what was bought. The order it paid for does, so
GnuCash can import orders and keep them in the book, for the categorizer to use. Orders move no
money: they change no balance and no report.

## Importing

Choose **File > Import > Import Orders…** and select one or more order files. GnuCash reads the
format from the columns, imports the orders, and says how many were added, updated or already up to
date.

The formats read so far are the two CSV tables of the Chrome extension *Amazon Order History
Reporter*:

- the **orders** table (`amazon_order_history.csv`): one row per order, with its total, tax,
  shipping, gift cards, refunds, its payments (date, amount and card) and the names of its items;
- the **items** table (`amazon_order_history_items.csv`): one row per item, with its quantity,
  price, link and Amazon's category.

The orders table is enough by itself: it has the payments, which are what card charges are matched
to. The items table adds detail. Either can be imported first, and both can be imported again later:
orders are merged by their order number, so nothing is added twice, and an order that changed is
updated. An order known only from the items table can't be matched to a charge, and the import says
so.

## Where they are kept

Orders are GnuCash's own business orders. Each shop is a vendor (the first import makes one named
"Amazon"); each order has the shop's order number as its ID and the order's web page as its
reference, and each item is an entry of the order. What GnuCash's orders have no place for, such as
the payments, the tax and Amazon's category, is kept with them (as slots under `gnucash-shunk-ext`).
They are saved with the book, in XML or SQLite files alike.

GnuCash's own order window is not used: it is hidden in GnuCash and made for customer orders. A view
of imported orders is planned.

## Matching card charges to orders

A card charge from a shop is matched to one of its orders' payments: the same amount, made from 5 days
before the charge to the same day. When two payments fit, the one made with the same card wins, then
the nearest date. An order shipped in parts may be paid by two or three charges that add up to its
payment. A credit from the shop is matched to an order refunded by that amount, up to 120 days after
the order. A gift-card payment is never matched, since no card charge paid it.

Which card numbers belong to which of your accounts is learned from the charges already matched. A
card replaced after fraud gets a new number but stays the same account, so several numbers may belong
to one account. A payment whose number hasn't been seen yet can match a charge on any account; one
whose number has been seen only on other accounts can't.

The shops, the words of their charges and the number of days are in the categorizer's settings file
(see `local-categorizer.md`); Amazon's are used if it says nothing.

Matching happens in two places:

- **When orders are imported,** charges already in the book are linked to the orders they paid, and
  each charge's category is given to its order's items that have no account yet. The summary says how
  many were linked. This only adds links: no transaction is changed.
- **In the import window,** new charges are matched to their orders, all together. Each is suggested
  the account of its order's items, with the order as the reason. Items without an account are
  guessed from earlier items with the same ASIN or name, else the same Amazon category, else a
  broader one. If the items go to several accounts, the one with the largest share is suggested, as
  doubtful. When you accept the import, the charge is linked to its order and its category is given
  to the order's items that have none, so later orders of the same things are suggested better.

A charge and its order are linked both ways (slots under `gnucash-shunk-ext`: `order/pays`,
`order/payment` and `order/amount` on the transaction, `paid-by/<transaction>` on the order), so a
payment isn't matched twice. A charge isn't split across its items' accounts; split it by hand if you
want to.
