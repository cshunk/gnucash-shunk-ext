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

The items' accounts are not chosen when orders are imported. They will be learned from the card
charges they paid for, once those are matched (planned next).
