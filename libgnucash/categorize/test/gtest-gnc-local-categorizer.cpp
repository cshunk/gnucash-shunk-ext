/********************************************************************\
 * gtest-gnc-local-categorizer.cpp -- Tests of the local            *
 *                                    categorizer.                  *
 *                                                                  *
 * Copyright (C) 2026 the gnucash-shunk-ext authors                 *
 *                                                                  *
 * This program is free software; you can redistribute it and/or    *
 * modify it under the terms of the GNU General Public License as   *
 * published by the Free Software Foundation; either version 2 of   *
 * the License, or (at your option) any later version.              *
 *                                                                  *
 * This program is distributed in the hope that it will be useful,  *
 * but WITHOUT ANY WARRANTY; without even the implied warranty of   *
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the    *
 * GNU General Public License for more details.                     *
 *                                                                  *
 * You should have received a copy of the GNU General Public License*
 * along with this program; if not, see                             *
 * <https://www.gnu.org/licenses/>                                  *
\********************************************************************/

// Every transaction, business and number here is made up.

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

#include <glib.h>

#include "gnc-categorize-rules.hpp"
#include "gnc-categorize-settings.hpp"
#include "gnc-categorize-sync.hpp"
#include "gnc-categorize-text.hpp"
#include "gnc-local-categorizer.hpp"

namespace fs = std::filesystem;
using namespace gnc::categorize;

namespace
{

const AccountNames accounts {{
    "Assets:Checking",
    "Expenses:Weekly Expenses",
    "Expenses:Auto:Fuel",
    "Expenses:Shopping",
    "Expenses:Dining",
    "Expenses:Utilities:Electric",
    "Expenses:Utilities:Water",
    "Income:Salary",
    "Liabilities:Credit Card",
    "Expenses:Gifts",
    "Income:Gifts",
}};

Settings
settings (const std::string& json)
{
    auto loaded = read_settings (json, accounts);
    EXPECT_TRUE (loaded.problems.empty ()) << loaded.problems.front ();
    return loaded.settings;
}

bool
found (const std::string& pattern, const std::string& text)
{
    return Pattern {pattern}.found_in (to_u32 (strip (text)));
}

class TempDir
{
public:
    TempDir ()
    {
        auto name = g_dir_make_tmp ("gnc-categorize-XXXXXX", nullptr);
        m_path = name;
        g_free (name);
    }
    ~TempDir () { std::error_code e; fs::remove_all (m_path, e); }
    const fs::path& path () const { return m_path; }

private:
    fs::path m_path;
};

} // namespace

// Text

TEST (CategorizeText, strip_removes_whitespace_and_case)
{
    EXPECT_EQ (strip ("WALMART  STORE\t#12"), strip ("walmart store #12"));
    EXPECT_EQ (strip (" A b\nC "), "abc");
    EXPECT_EQ (strip (""), "");
    EXPECT_EQ (strip ("ÉCOLE Café"), strip ("écolecafé"));
}

TEST (CategorizeText, entry_text_joins_description_and_memo)
{
    EXPECT_EQ (entry_text ({"SHOP", "REF 1"}), "SHOP REF 1");
    EXPECT_EQ (entry_text ({"SHOP", ""}), "SHOP");
    EXPECT_EQ (entry_text ({"", "REF 1"}), "REF 1");
}

TEST (CategorizeText, tokens_split_at_punctuation)
{
    EXPECT_EQ (tokens ("ACH-DEBIT 00123456/XYZ  utility.co"),
               (std::vector<std::string> {"ach", "debit", "00123456", "xyz", "utility", "co"}));
    EXPECT_TRUE (tokens (" -- ").empty ());
    EXPECT_EQ (length ("café"), 4u);
}

TEST (CategorizeText, words_leave_out_numbers_and_codes)
{
    EXPECT_EQ (words ("WALMART STORE #1234 ANYTOWN"), "walmart store anytown");
    EXPECT_EQ (words ("AMZN Mktp US*2X3Y4Z"), "amzn mktp us");
    EXPECT_EQ (words ("12/24 0042"), "");
}

TEST (CategorizeText, whole_words_are_found)
{
    auto words = tokens ("SHELL OIL #12 ANYTOWN");
    EXPECT_TRUE (has_words (words, joined ("Shell Oil")));
    EXPECT_TRUE (has_words (tokens ("SHELLOIL 12"), joined ("Shell Oil")));
    EXPECT_TRUE (has_words (words, joined ("oil 12")));
    EXPECT_FALSE (has_words (tokens ("SHELLOILCAFE"), joined ("Shell Oil")));
    EXPECT_FALSE (has_words (tokens ("SYF PAYMNT ONEPAY"), joined ("EPAY")));
    EXPECT_FALSE (has_words (tokens ("NU-LOOK 1HR CLEANERS"), joined ("Clean")));
    EXPECT_TRUE (has_words (tokens ("7-ELEVEN 1234"), joined ("7-Eleven")));
    EXPECT_FALSE (has_words (words, ""));
}

TEST (CategorizeText, patterns_use_wildcards_anywhere)
{
    EXPECT_TRUE (found ("*AMZN*MKTP*", "AMZN Mktp US*1A2B3C"));
    EXPECT_TRUE (found ("AMZN*MKTP", "POS AMZN Mktp US")); // found anywhere
    EXPECT_FALSE (found ("AMZN*MKTP", "MKTP AMZN"));
    EXPECT_TRUE (found ("PAYMENT*THANK YOU", "PAYMENT - THANKYOU")); // whitespace doesn't count
    EXPECT_TRUE (found ("ST?RE", "store"));
    EXPECT_FALSE (found ("ST?RE", "stre"));
    EXPECT_TRUE (found ("SHOP #[0-9][0-9]", "Shop #42 Main St"));
    EXPECT_FALSE (found ("SHOP #[0-9][0-9]", "Shop #4x"));
    EXPECT_TRUE (found ("SHOP #[!0-9]", "Shop #x"));
    EXPECT_FALSE (found ("SHOP #[!0-9]", "Shop #4"));
    EXPECT_TRUE (found ("a[]]b", "a]b"));
    EXPECT_TRUE (found ("50\\*OFF", "50*off"));
    EXPECT_FALSE (found ("50\\*OFF", "50 percent off"));
    EXPECT_TRUE (found ("[abc", "x[abc")); // no closing ']': plain
    EXPECT_TRUE (Pattern {"**"}.empty ());
    EXPECT_TRUE (Pattern {"  "}.empty ());
    EXPECT_FALSE (Pattern {"?"}.empty ());
    // Backtracking: the first "a" isn't the right start.
    EXPECT_TRUE (found ("a*b*c", "aaxbyyc"));
    EXPECT_FALSE (found ("a*b*c", "aaxbyy"));
}

// Settings file

TEST (CategorizeSettings, reads_every_part)
{
    auto s = settings (R"({
        "version": 1,
        "threshold": 0.85,
        "keywords": { "Expenses:Weekly Expenses": "Walmart, Groceries" },
        "businesses": { "Fuel": ["Shell Oil", "Exxon"], "Expenses:Dining": "Joe's Diner" },
        "patterns": { "*AMZN*MKTP*": "Expenses:Shopping", "util.co": "Electric" }
    })");
    EXPECT_DOUBLE_EQ (s.threshold, 0.85);
    ASSERT_EQ (s.keywords.size (), 2u);
    EXPECT_EQ (s.keywords[0].text, "Walmart");
    EXPECT_EQ (s.keywords[1].text, "Groceries");
    EXPECT_EQ (s.keywords[1].joined, "groceries");
    EXPECT_EQ (s.keywords[1].account, "Expenses:Weekly Expenses");
    ASSERT_EQ (s.businesses.size (), 3u);
    EXPECT_EQ (s.businesses[0].account, "Expenses:Auto:Fuel"); // its own name is unique
    EXPECT_EQ (s.businesses[0].joined, "shelloil");
    EXPECT_EQ (s.businesses[2].text, "Joe's Diner");
    ASSERT_EQ (s.patterns.size (), 2u);
    EXPECT_EQ (s.patterns[1].text, "util.co"); // a dot in a key isn't a path
    EXPECT_EQ (s.patterns[1].account, "Expenses:Utilities:Electric");
    EXPECT_FALSE (s.fingerprint.empty ());
}

TEST (CategorizeSettings, everything_is_optional)
{
    auto s = settings ("{}");
    EXPECT_DOUBLE_EQ (s.threshold, 0.9);
    EXPECT_TRUE (s.keywords.empty () && s.businesses.empty () && s.patterns.empty ());
}

TEST (CategorizeSettings, reports_mistakes_and_uses_the_rest)
{
    auto loaded = read_settings (R"({
        "threshold": 1.5,
        "colour": "blue",
        "businesses": { "Nowhere": "X", "Gifts": "Y", "Expenses:Dining": ["Cafe One", {"a": 1}],
                        "Expenses:Shopping": "Big Box,, " },
        "patterns": { "**": "Expenses:Shopping", "SHOP*": ["Expenses:Shopping"] }
    })", accounts);
    EXPECT_DOUBLE_EQ (loaded.settings.threshold, 0.9);
    // Threshold, unknown setting, unknown account, ambiguous short name, bad list,
    // a pattern matching everything, and an account that isn't text.
    EXPECT_EQ (loaded.problems.size (), 7u);
    ASSERT_EQ (loaded.settings.businesses.size (), 1u);
    EXPECT_EQ (loaded.settings.businesses[0].text, "Big Box");
    EXPECT_TRUE (loaded.settings.patterns.empty ());
}

TEST (CategorizeSettings, sellers_of_orders)
{
    auto defaults = settings ("{}");
    EXPECT_EQ (defaults.order_days, 5);
    ASSERT_EQ (defaults.sellers.size (), 1u);
    EXPECT_EQ (defaults.sellers[0].name, "Amazon");
    EXPECT_EQ (defaults.sellers[0].words, (std::vector<std::string> {"amazon", "amzn"}));

    auto s = settings (R"({ "orders": { "days": 7, "sellers": { "Example Store": ["Example Store", "EXST"],
                                                                 "Corner Shop": "Corner Shop, CSHOP" } } })");
    EXPECT_EQ (s.order_days, 7);
    ASSERT_EQ (s.sellers.size (), 2u);
    EXPECT_EQ (s.sellers[0].name, "Example Store");
    EXPECT_EQ (s.sellers[0].words, (std::vector<std::string> {"examplestore", "exst"}));
    EXPECT_EQ (s.sellers[1].words, (std::vector<std::string> {"cornershop", "cshop"}));

    auto loaded = read_settings (R"({ "orders": { "days": "soon", "colour": 1, "sellers": { "Nobody": [] } } })",
                                 accounts);
    // Days, an unknown setting, and a seller without words.
    EXPECT_EQ (loaded.problems.size (), 3u);
    EXPECT_EQ (loaded.settings.order_days, 5);
    EXPECT_TRUE (loaded.settings.sellers.empty ());
}

TEST (CategorizeSettings, the_web_search)
{
    EXPECT_EQ (settings ("{}").search, "https://www.google.com/search?q=%s");
    EXPECT_EQ (settings (R"({ "search": "https://duckduckgo.com/?q=%s" })").search, "https://duckduckgo.com/?q=%s");
    auto loaded = read_settings (R"({ "search": "file:///etc/passwd?%s" })", accounts);
    EXPECT_EQ (loaded.problems.size (), 1u);
    EXPECT_EQ (loaded.settings.search, "https://www.google.com/search?q=%s");
    EXPECT_EQ (read_settings (R"({ "search": "https://example.com/" })", accounts).problems.size (), 1u);
}

TEST (CategorizeText, search_words_leave_out_numbers_that_may_be_accounts)
{
    EXPECT_EQ (search_words ("POS PURCHASE 0457 CORNER MARKET ****1234"), "POS PURCHASE CORNER MARKET");
    EXPECT_EQ (search_words ("Maple Bank XXXXXX5678 transfer"), "Maple Bank transfer");
    EXPECT_EQ (search_words ("EXAMPLE STORE #12 ANYTOWN XX12"), "EXAMPLE STORE ANYTOWN");
    // Short numbers that may be part of a name are kept, and so are letters that look masked.
    EXPECT_EQ (search_words ("7-ELEVEN EXXON 24 HR"), "7-ELEVEN EXXON 24 HR");
    EXPECT_EQ (search_words ("*SQ *COFFEE CART"), "SQ COFFEE CART");
    EXPECT_EQ (search_words ("  "), "");
}

TEST (CategorizeText, search_addresses_encode_the_words)
{
    EXPECT_EQ (search_address ("https://www.google.com/search?q=%s", "CORNER MARKET & CAFE"),
               "https://www.google.com/search?q=CORNER%20MARKET%20%26%20CAFE");
}

TEST (CategorizeSettings, reports_bad_json_with_its_line)
{
    auto loaded = read_settings ("{\n  \"threshold\": 0.9,\n  oops\n}", accounts);
    ASSERT_EQ (loaded.problems.size (), 1u);
    EXPECT_NE (loaded.problems[0].find ("3"), std::string::npos) << loaded.problems[0];
}

TEST (CategorizeSettings, reports_a_missing_file)
{
    auto loaded = load_settings ("no-such-categorizer-settings.json", accounts);
    EXPECT_EQ (loaded.problems.size (), 1u);
    EXPECT_TRUE (loaded.settings.fingerprint.empty ());
}

TEST (CategorizeSettings, the_fingerprint_follows_the_content)
{
    EXPECT_EQ (settings ("{}").fingerprint, settings ("{}").fingerprint);
    EXPECT_NE (settings ("{}").fingerprint, settings (R"({"threshold": 0.8})").fingerprint);
}

// Making rules from imported transactions

TEST (CategorizeRules, the_text_offered_leaves_out_numbers)
{
    // A word left out ends a run: the longest run of words without digits is offered.
    EXPECT_EQ (rule_text_for ({"POS DEBIT 1234 CORNER MARKET 12/03 ANYTOWN"}), "CORNER MARKET");
    EXPECT_EQ (rule_text_for ({"1234 5678"}), "");
    EXPECT_EQ (rule_text_for ({"ATM WITHDRAWAL MAPLE PLAZA BANK #2"}), "ATM WITHDRAWAL MAPLE PLAZA BANK");
    EXPECT_EQ (rule_text_for ({}), "");
}

TEST (CategorizeRules, the_text_offered_matches_its_rows)
{
    for (auto& description : {"POS DEBIT 1234 CORNER MARKET 12/03 ANYTOWN", "ONLINE TO ****1234 - MAPLE BANK ONLI",
                              "ATM W/D 4411 Maple Plaza Bank 12/01", "TRANSFER x5678 MAPLE BANK"})
    {
        auto text = rule_text_for ({description});
        EXPECT_TRUE (has_words (tokens (description), joined (text))) << description << " / " << text;
    }
}

TEST (CategorizeRules, account_numbers_are_kept)
{
    // Masked account numbers, as banks show them, are kept even from one row.
    // Punctuation on its own isn't kept.
    EXPECT_EQ (rule_text_for ({"ONLINE TO ****1234 - MAPLE BANK ONLI"}), "ONLINE TO ****1234 MAPLE BANK ONLI");
    EXPECT_EQ (rule_text_for ({"TRANSFER x5678 MAPLE BANK"}), "TRANSFER x5678 MAPLE BANK");
    EXPECT_EQ (rule_text_for ({"ONLINE TO ****1234 - MAPLE BANK ONLI", "MOBILE FROM ****1234 - MAPLE BANK ON"}),
               "****1234 MAPLE BANK");
    // Different accounts share only the bank's name.
    EXPECT_EQ (rule_text_for ({"ONLINE TO ****1234 - MAPLE BANK ONLI", "ONLINE TO ****5678 - MAPLE BANK ONLI"}),
               "MAPLE BANK ONLI");
    // A plain number that every row has is kept; from one row it could be a store number.
    EXPECT_EQ (rule_text_for ({"DEPOSIT 4411 MAPLE BANK", "DEPOSIT 4411 MAPLE BANK BRANCH"}), "DEPOSIT 4411 MAPLE BANK");
    EXPECT_EQ (rule_text_for ({"DEPOSIT 4411 MAPLE BANK"}), "MAPLE BANK");
    // Dates and amounts are not account numbers, even when every row has them.
    EXPECT_EQ (rule_text_for ({"CORNER MARKET 12/03", "CORNER MARKET 12/03"}), "CORNER MARKET");
}

TEST (CategorizeRules, several_rows_offer_the_words_they_share)
{
    EXPECT_EQ (rule_text_for ({"ATM W/D 4411 Maple Plaza Bank 12/01", "ATM WITHDRAWAL MAPLE PLAZA BANK #2",
                               "Debit maple plaza bank, Anytown"}),
               "Maple Plaza Bank");
    EXPECT_EQ (rule_text_for ({"Corner Market", "Shell Oil"}), "");
}

TEST (CategorizeRules, a_rule_is_added_to_the_account)
{
    auto json = R"({"version": 1, "threshold": 0.85, "businesses": {"Fuel": ["Shell Oil"]}})";
    auto change = add_business (json, "Exxon", "Expenses:Auto:Fuel", accounts);
    EXPECT_FALSE (change.already);
    EXPECT_TRUE (change.moved_from.empty ());
    // The account is found under the short name it was written with, and the number stays a number.
    EXPECT_NE (change.json.find (R"("Fuel": ["Shell Oil", "Exxon"])"), std::string::npos) << change.json;
    EXPECT_NE (change.json.find (R"("threshold": 0.85)"), std::string::npos) << change.json;
    auto read = settings (change.json);
    EXPECT_EQ (read.threshold, 0.85);
    ASSERT_EQ (read.businesses.size (), 2u);
    EXPECT_EQ (read.businesses[1].text, "Exxon");
    EXPECT_EQ (read.businesses[1].account, "Expenses:Auto:Fuel");
}

TEST (CategorizeRules, a_new_account_and_empty_settings)
{
    auto change = add_business ("", "Maple Plaza", "Expenses:Shopping", accounts);
    auto read = settings (change.json);
    ASSERT_EQ (read.businesses.size (), 1u);
    EXPECT_EQ (read.businesses[0].account, "Expenses:Shopping");

    change = add_business (R"({"keywords": {"Expenses:Dining": "Cafe"}})", "Maple Plaza", "Expenses:Shopping", accounts);
    EXPECT_NE (change.json.find ("\"keywords\""), std::string::npos);
    EXPECT_LT (change.json.find ("\"keywords\""), change.json.find ("\"businesses\""));
}

TEST (CategorizeRules, comma_texts_stay_comma_texts)
{
    auto change = add_business (R"({"businesses": {"Expenses:Auto:Fuel": "Shell Oil, Exxon"}})", "Sunoco",
                                "Expenses:Auto:Fuel", accounts);
    EXPECT_NE (change.json.find (R"("Shell Oil, Exxon, Sunoco")"), std::string::npos) << change.json;
}

TEST (CategorizeRules, a_name_already_there_changes_nothing)
{
    std::string json = R"({"businesses": {"Expenses:Auto:Fuel": ["Shell Oil"]}})";
    auto change = add_business (json, "SHELL-OIL", "Expenses:Auto:Fuel", accounts);
    EXPECT_TRUE (change.already);
    EXPECT_EQ (change.json, json);
}

TEST (CategorizeRules, a_name_moves_from_another_account)
{
    auto json = R"({"businesses": {"Expenses:Shopping": ["Corner Market", "Maple Plaza"], "Expenses:Dining": "Maple Plaza"}})";
    auto change = add_business (json, "maple plaza", "Expenses:Weekly Expenses", accounts);
    EXPECT_EQ (change.moved_from, (std::vector<std::string> {"Expenses:Shopping", "Expenses:Dining"}));
    auto read = settings (change.json);
    ASSERT_EQ (read.businesses.size (), 2u);
    EXPECT_EQ (read.businesses[0].text, "Corner Market");
    EXPECT_EQ (read.businesses[1].account, "Expenses:Weekly Expenses");
    // An account left with no names is taken out.
    EXPECT_EQ (change.json.find ("Expenses:Dining"), std::string::npos) << change.json;
}

TEST (CategorizeRules, bad_settings_or_words_are_refused)
{
    EXPECT_THROW (add_business ("{not json", "Exxon", "Expenses:Auto:Fuel", accounts), std::invalid_argument);
    EXPECT_THROW (add_business ("[1, 2]", "Exxon", "Expenses:Auto:Fuel", accounts), std::invalid_argument);
    EXPECT_THROW (add_business (R"({"businesses": "Exxon"})", "Exxon", "Expenses:Auto:Fuel", accounts),
                  std::invalid_argument);
    EXPECT_THROW (add_business ("{}", " - ", "Expenses:Auto:Fuel", accounts), std::invalid_argument);
}

TEST (CategorizeRules, the_new_rule_is_used)
{
    auto change = add_business ("{}", "Maple Plaza", "Expenses:Shopping", accounts);
    RememberedEntries remembered;
    LocalCategorizer categorizer {settings (change.json), accounts, {}, remembered};
    auto answer = categorizer.suggest_one ({"ATM W/D 4411 MAPLE PLAZA BANK", ""});
    ASSERT_TRUE (answer);
    EXPECT_EQ (answer->account, "Expenses:Shopping");
    EXPECT_EQ (answer->certainty, 1.0);
}

TEST (CategorizeRules, numbers_in_a_rule_tell_accounts_apart)
{
    auto json = add_business ("{}", "****1234 - Maple Bank", "Assets:Checking", accounts).json;
    json = add_business (json, "****5678 - Maple Bank", "Liabilities:Credit Card", accounts).json;
    json = add_business (json, "Maple Bank", "Expenses:Shopping", accounts).json;
    RememberedEntries remembered;
    LocalCategorizer categorizer {settings (json), accounts, {}, remembered};
    // From an account that is in none of these rules; the longest name found wins.
    EXPECT_EQ (categorizer.suggest_one ({"ONLINE TO ****1234 - MAPLE BANK ONLI", ""})->account, "Assets:Checking");
    EXPECT_EQ (categorizer.suggest_one ({"MOBILE FROM ****5678 - MAPLE BANK ON", ""})->account,
               "Liabilities:Credit Card");
    EXPECT_EQ (categorizer.suggest_one ({"ONLINE TO ****9999 - MAPLE BANK ONLI", ""})->account, "Expenses:Shopping");
    // The number must be the same whole word: 1234 isn't part of 51234, and it must come just before the name.
    EXPECT_EQ (categorizer.suggest_one ({"ONLINE TO ****51234 - MAPLE BANK", ""})->account, "Expenses:Shopping");
    EXPECT_EQ (categorizer.suggest_one ({"1234 ONLINE MAPLE BANK", ""})->account, "Expenses:Shopping");
}

// Editing all the rules

TEST (CategorizeEdit, settings_become_rules_in_their_order)
{
    auto edit = edit_settings (R"({"version": 1, "threshold": 0.85,
        "businesses": {"Fuel": ["Shell Oil", "Exxon"], "Expenses:Dining": "Corner Cafe, Pizza Place"},
        "patterns": {"*ONLINE*STORE*": "Expenses:Shopping"},
        "keywords": {"Expenses:Shopping": "Store"},
        "methods": ["business"]})", accounts);
    EXPECT_DOUBLE_EQ (edit.threshold, 0.85);
    using K = RuleKind;
    EXPECT_EQ (edit.rules, (std::vector<EditRule> {
        {K::business, "Shell Oil", "Expenses:Auto:Fuel"}, {K::business, "Exxon", "Expenses:Auto:Fuel"},
        {K::business, "Corner Cafe", "Expenses:Dining"}, {K::business, "Pizza Place", "Expenses:Dining"},
        {K::pattern, "*ONLINE*STORE*", "Expenses:Shopping"}, {K::keyword, "Store", "Expenses:Shopping"}}));
    EXPECT_EQ (edit_settings ("", accounts), EditSettings {});
    EXPECT_THROW (edit_settings ("{oops", accounts), std::invalid_argument);
}

TEST (CategorizeEdit, an_account_not_in_the_book_is_kept_as_written)
{
    auto edit = edit_settings (R"({"businesses": {"Expenses:Gone": "Old Shop"}})", accounts);
    ASSERT_EQ (edit.rules.size (), 1u);
    EXPECT_EQ (edit.rules[0].account, "Expenses:Gone");
    auto problems = check_settings (edit, accounts);
    ASSERT_EQ (problems.size (), 1u);
    EXPECT_NE (problems[0].find ("Expenses:Gone"), std::string::npos);
}

TEST (CategorizeEdit, mistakes_are_found)
{
    using K = RuleKind;
    EditSettings edit {1.5, {{K::business, "Shell Oil", "Expenses:Auto:Fuel"},
                             {K::business, "SHELL  OIL", "Expenses:Dining"},
                             {K::business, "--", "Expenses:Dining"},
                             {K::pattern, "**", "Expenses:Dining"},
                             {K::pattern, "A*B", "Expenses:Dining"},
                             {K::pattern, "A*B", "Expenses:Shopping"},
                             {K::keyword, "Store", ""},
                             {K::keyword, "Fuel", "Expenses:Auto:Fuel"},
                             {K::keyword, "Fuel", "Expenses:Dining"}}};
    auto problems = check_settings (edit, accounts);
    // The threshold, the name listed twice, no letters, matching everything, the pattern listed
    // twice, no account. Keywords may be listed for several accounts.
    EXPECT_EQ (problems.size (), 6u);
    edit.threshold = 1;
    edit.rules = {{K::business, "Shell Oil", "Expenses:Auto:Fuel"}};
    EXPECT_TRUE (check_settings (edit, accounts).empty ());
}

TEST (CategorizeEdit, rules_are_written_back_keeping_the_rest)
{
    auto json = R"({"version": 1, "methods": ["business", "keyword"], "threshold": 0.9,
        "businesses": {"Fuel": "Shell Oil", "Expenses:Dining": ["Corner Cafe"]}, "keywords": {"Fuel": "Gas"}})";
    auto edit = edit_settings (json, accounts);
    edit.threshold = 0.8;
    edit.rules.erase (edit.rules.begin () + 1); // Corner Cafe
    edit.rules.push_back ({RuleKind::pattern, "CITY OF*WATER", "Expenses:Utilities:Water"});
    auto written = settings_json (json, edit);
    EXPECT_EQ (written, R"({
  "version": 1,
  "methods": ["business", "keyword"],
  "threshold": 0.8,
  "businesses": {
    "Expenses:Auto:Fuel": ["Shell Oil"]
  },
  "keywords": {
    "Expenses:Auto:Fuel": ["Gas"]
  },
  "patterns": {
    "CITY OF*WATER": "Expenses:Utilities:Water"
  }
}
)");
    // Read again, it is the same.
    EXPECT_EQ (edit_settings (written, accounts).rules.size (), 3u);
    EXPECT_EQ (settings_json (written, edit_settings (written, accounts)), written);
    // A section left empty goes.
    edit.rules.clear ();
    EXPECT_EQ (settings_json (json, edit).find ("businesses"), std::string::npos);
}

// Rules on the items of imported orders

TEST (CategorizeOrderItems, item_rules_are_read_inside_orders)
{
    auto s = settings (R"({ "orders": { "days": 3, "items": { "Expenses:Shopping": ["Example Protect"],
                                                                "Dining": "Coffee Beans, Tea" } } })");
    EXPECT_EQ (s.order_days, 3);
    ASSERT_EQ (s.order_items.size (), 3u);
    EXPECT_EQ (s.order_items[0].text, "Example Protect");
    EXPECT_EQ (s.order_items[0].joined, "exampleprotect");
    EXPECT_EQ (s.order_items[0].account, "Expenses:Shopping");
    EXPECT_EQ (s.order_items[2].account, "Expenses:Dining");
    // Item rules aren't business names.
    EXPECT_TRUE (s.businesses.empty ());
}

TEST (CategorizeOrderItems, an_item_rule_is_added_beside_the_other_order_settings)
{
    auto json = R"({"version": 1, "orders": {"days": 7, "sellers": {"Example Store": ["EXST"]}},
                    "businesses": {"Fuel": ["Shell Oil"]}})";
    auto change = add_rule_words (json, RuleKind::item, "Example Protect", "Expenses:Shopping", accounts);
    auto read = settings (change.json);
    EXPECT_EQ (read.order_days, 7);
    ASSERT_EQ (read.sellers.size (), 1u);
    ASSERT_EQ (read.order_items.size (), 1u);
    EXPECT_EQ (read.order_items[0].text, "Example Protect");
    EXPECT_EQ (read.businesses.size (), 1u);
    // In settings without "orders", it is made.
    read = settings (add_rule_words ("{}", RuleKind::item, "Tea", "Expenses:Dining", accounts).json);
    ASSERT_EQ (read.order_items.size (), 1u);
    EXPECT_EQ (read.order_items[0].account, "Expenses:Dining");
    // The words mean one account, as a business name does.
    change = add_rule_words (change.json, RuleKind::item, "example protect", "Expenses:Dining", accounts);
    EXPECT_EQ (change.moved_from, (std::vector<std::string> {"Expenses:Shopping"}));
    EXPECT_THROW (add_rule_words (R"({"orders": 5})", RuleKind::item, "Tea", "Expenses:Dining", accounts),
                  std::invalid_argument);
}

TEST (CategorizeOrderItems, item_rules_are_edited_and_written_back_into_orders)
{
    auto json = R"({"orders": {"days": 7, "items": {"Shopping": "Example Protect"}},
                    "businesses": {"Fuel": "Shell Oil"}})";
    auto edit = edit_settings (json, accounts);
    using K = RuleKind;
    EXPECT_EQ (edit.rules, (std::vector<EditRule> {{K::item, "Example Protect", "Expenses:Shopping"},
                                                   {K::business, "Shell Oil", "Expenses:Auto:Fuel"}}));
    // Listed twice for different accounts is a mistake, but the same words may be an item rule and a
    // business name.
    auto twice = edit;
    twice.rules.push_back ({K::item, "EXAMPLE PROTECT", "Expenses:Dining"});
    twice.rules.push_back ({K::business, "Example Protect", "Expenses:Dining"});
    EXPECT_EQ (check_settings (twice, accounts).size (), 1u);

    edit.rules.push_back ({K::item, "Tea", "Expenses:Dining"});
    auto written = settings_json (json, edit);
    auto read = settings (written);
    EXPECT_EQ (read.order_days, 7);
    ASSERT_EQ (read.order_items.size (), 2u);
    EXPECT_EQ (read.order_items[1].text, "Tea");
    EXPECT_EQ (settings_json (written, edit_settings (written, accounts)), written);
    // Without item rules, "items" goes, and "orders" too when nothing is left in it.
    edit.rules = {{K::business, "Shell Oil", "Expenses:Auto:Fuel"}};
    EXPECT_EQ (settings_json (json, edit).find ("items"), std::string::npos);
    EXPECT_NE (settings_json (json, edit).find ("\"days\": 7"), std::string::npos);
    EXPECT_EQ (settings_json (R"({"orders": {"items": {"Shopping": "Tea"}}})", edit).find ("orders"),
               std::string::npos);
}

// Keeping the file and the book's copy in step

TEST (CategorizeSync, nothing_anywhere)
{
    auto plan = plan_sync (std::nullopt, std::nullopt, std::nullopt, true);
    EXPECT_FALSE (plan.settings);
    EXPECT_FALSE (plan.write_book || plan.write_file);
}

TEST (CategorizeSync, a_new_file_goes_into_the_book)
{
    auto plan = plan_sync ("A", std::nullopt, std::nullopt, true);
    EXPECT_EQ (plan.settings, "A");
    EXPECT_TRUE (plan.write_book);
    EXPECT_FALSE (plan.write_file);
    EXPECT_EQ (plan.checksum, settings_checksum ("A"));
}

TEST (CategorizeSync, a_computer_without_the_file_gets_it_from_the_book)
{
    auto plan = plan_sync (std::nullopt, "B", std::nullopt, true);
    EXPECT_EQ (plan.settings, "B");
    EXPECT_TRUE (plan.write_file);
    EXPECT_FALSE (plan_sync (std::nullopt, "B", std::nullopt, false).write_file); // no path set
}

TEST (CategorizeSync, the_side_that_changed_wins)
{
    auto last = settings_checksum ("old");
    auto edited = plan_sync ("new", "old", last, true);
    EXPECT_EQ (edited.settings, "new");
    EXPECT_TRUE (edited.write_book);
    EXPECT_FALSE (edited.write_file || edited.keep_book_copy);

    auto elsewhere = plan_sync ("old", "new", last, true);
    EXPECT_EQ (elsewhere.settings, "new");
    EXPECT_TRUE (elsewhere.write_file);
    EXPECT_FALSE (elsewhere.write_book);

    auto same = plan_sync ("same", "same", last, true);
    EXPECT_FALSE (same.write_book || same.write_file);
    EXPECT_EQ (same.checksum, settings_checksum ("same"));
}

TEST (CategorizeSync, when_both_changed_the_file_wins_and_the_book_is_kept)
{
    auto plan = plan_sync ("mine", "theirs", settings_checksum ("old"), true);
    EXPECT_EQ (plan.settings, "mine");
    EXPECT_TRUE (plan.write_book);
    EXPECT_EQ (plan.keep_book_copy, "theirs");
    // Never synced on this computer: the same.
    EXPECT_EQ (plan_sync ("mine", "theirs", std::nullopt, true).keep_book_copy, "theirs");
}

// The methods

TEST (LocalCategorizer, same_entry_with_one_category_is_certain)
{
    RememberedEntries remembered;
    LocalCategorizer local {{}, accounts,
                            {{{"CITY WATER DEPT", ""}, "Expenses:Utilities:Water"},
                             {{"City Water  Dept", ""}, "Expenses:Utilities:Water"},
                             {{"GIFT", ""}, "Expenses:Gifts"},
                             {{"GIFT", ""}, "Income:Gifts"}},
                            remembered};
    auto answer = local.suggest_one ({"CITY WATER DEPT", ""});
    ASSERT_TRUE (answer);
    EXPECT_EQ (answer->account, "Expenses:Utilities:Water");
    EXPECT_DOUBLE_EQ (answer->certainty, 1.0);
    EXPECT_NE (answer->reason.find ('2'), std::string::npos) << answer->reason;
    EXPECT_FALSE (local.suggest_one ({"GIFT", ""})); // two categories
    EXPECT_FALSE (local.suggest_one ({"NEVER SEEN", ""}));
    EXPECT_FALSE (local.suggest_one ({" ", ""}));
}

TEST (LocalCategorizer, the_same_description_counts_whatever_the_memo)
{
    // Not used unless asked for.
    RememberedEntries remembered;
    LocalOptions options;
    options.methods = {"same-text", "same-description"};
    LocalCategorizer local {{}, accounts,
                            {{{"CITY WATER DEPT", "REF 0001"}, "Expenses:Utilities:Water"},
                             {{"CITY WATER DEPT", "REF 0002"}, "Expenses:Utilities:Water"}},
                            remembered, options};
    auto answer = local.suggest_one ({"CITY WATER DEPT", "REF 0003"});
    ASSERT_TRUE (answer);
    EXPECT_EQ (answer->account, "Expenses:Utilities:Water");
    EXPECT_EQ (answer->method, "same-description");
    EXPECT_DOUBLE_EQ (answer->certainty, 0.75);
    EXPECT_TRUE (LocalCategorizer::known_method ("same-description"));
}

TEST (LocalCategorizer, the_same_words_count_apart_from_numbers)
{
    RememberedEntries remembered;
    LocalCategorizer local {{}, accounts,
                            {{{"MEGA MART #0012 ANYTOWN", ""}, "Expenses:Weekly Expenses"},
                             {{"MEGA MART #0098 OTHERTOWN", ""}, "Expenses:Weekly Expenses"},
                             {{"GAS 12 STOP", ""}, "Expenses:Auto:Fuel"},
                             {{"GAS 34 STOP", ""}, "Expenses:Dining"}},
                            remembered};
    auto answer = local.suggest_one ({"MEGA MART #0457 ANYTOWN", ""});
    ASSERT_TRUE (answer);
    EXPECT_EQ (answer->account, "Expenses:Weekly Expenses");
    EXPECT_EQ (answer->method, "same-words");
    EXPECT_DOUBLE_EQ (answer->certainty, 0.95);
    EXPECT_FALSE (local.suggest_one ({"GAS 56 STOP", ""})); // two categories
}

TEST (LocalCategorizer, methods_run_in_the_order_given)
{
    RememberedEntries remembered;
    LocalOptions options;
    options.methods = {"business", "same-text"};
    LocalCategorizer local {settings (R"({"businesses": {"Expenses:Dining": "Corner Shop"}})"),
                            accounts, {{{"CORNER SHOP", ""}, "Expenses:Weekly Expenses"}}, remembered, options};
    EXPECT_EQ (local.suggest_one ({"Corner Shop", ""})->account, "Expenses:Dining");
    EXPECT_TRUE (LocalCategorizer::known_method ("same-words"));
    EXPECT_FALSE (LocalCategorizer::known_method ("guess"));
}

TEST (LocalCategorizer, business_names_are_certain)
{
    RememberedEntries remembered;
    LocalCategorizer local {settings (R"({"businesses": {"Fuel": "Shell Oil", "Expenses:Dining": "Shell Oil Cafe"}})"),
                            accounts, {}, remembered};
    auto answer = local.suggest_one ({"SHELLOIL 1234 ANYTOWN", ""});
    ASSERT_TRUE (answer);
    EXPECT_EQ (answer->account, "Expenses:Auto:Fuel");
    EXPECT_DOUBLE_EQ (answer->certainty, 1.0);
    EXPECT_NE (answer->reason.find ("Shell Oil"), std::string::npos);
    // The longer name wins.
    EXPECT_EQ (local.suggest_one ({"SHELL OIL CAFE", ""})->account, "Expenses:Dining");
}

TEST (LocalCategorizer, business_names_of_the_same_length_that_disagree_give_no_answer)
{
    RememberedEntries remembered;
    LocalCategorizer local {settings (R"({"businesses": {"Fuel": "AAAA", "Expenses:Dining": "BBBB"}})"),
                            accounts, {}, remembered};
    EXPECT_FALSE (local.suggest_one ({"AAAA BBBB", ""}));
}

TEST (LocalCategorizer, rules_for_the_account_imported_into_are_ignored)
{
    // A card payment, listed under both accounts: from each side it means the other.
    auto s = settings (R"({"businesses": {"Assets:Checking": "EPAY CARD CO", "Liabilities:Credit Card": "EPAY CARD CO"}})");
    RememberedEntries r1, r2, r3;
    LocalOptions into_checking, into_card;
    into_checking.importing_into = "Assets:Checking";
    into_card.importing_into = "Liabilities:Credit Card";
    EXPECT_EQ (LocalCategorizer (s, accounts, {}, r1, into_checking).suggest_one ({"EPAY CARD CO", ""})->account,
               "Liabilities:Credit Card");
    EXPECT_EQ (LocalCategorizer (s, accounts, {}, r2, into_card).suggest_one ({"EPAY CARD CO", ""})->account,
               "Assets:Checking");
    // Not knowing the account, the two disagree.
    EXPECT_FALSE (LocalCategorizer (s, accounts, {}, r3).suggest_one ({"EPAY CARD CO", ""}));
}

TEST (LocalCategorizer, patterns_are_certain)
{
    RememberedEntries remembered;
    LocalCategorizer local {settings (R"({"patterns": {"*AMZN*MKTP*": "Expenses:Shopping",
                                                       "AMZN*Prime": "Expenses:Shopping"}})"),
                            accounts, {}, remembered};
    auto answer = local.suggest_one ({"AMZN Mktp US*2X3Y", "Prime"});
    ASSERT_TRUE (answer);
    EXPECT_EQ (answer->account, "Expenses:Shopping"); // two patterns, one account
    EXPECT_DOUBLE_EQ (answer->certainty, 1.0);
}

TEST (LocalCategorizer, a_long_token_with_one_category_is_likely)
{
    RememberedEntries remembered;
    LocalCategorizer local {{}, accounts,
                            {{{"ELECTRIC CO ACH 00987654", "MARCH"}, "Expenses:Utilities:Electric"},
                             {{"ELECTRIC CO ACH 00987654", "APRIL"}, "Expenses:Utilities:Electric"},
                             {{"PAYMENT 5551234", ""}, "Liabilities:Credit Card"},
                             {{"TRANSFER 5551234", ""}, "Assets:Checking"},
                             {{"SHORT 123456", ""}, "Expenses:Dining"}},
                            remembered};
    auto answer = local.suggest_one ({"ELEC CO PMT 00987654", "MAY"});
    ASSERT_TRUE (answer);
    EXPECT_EQ (answer->account, "Expenses:Utilities:Electric");
    EXPECT_DOUBLE_EQ (answer->certainty, 0.9);
    EXPECT_NE (answer->reason.find ("00987654"), std::string::npos) << answer->reason;
    EXPECT_FALSE (local.suggest_one ({"OTHER 5551234", ""})); // seen with two categories
    EXPECT_FALSE (local.suggest_one ({"OTHER 123456", ""}));  // only 6 characters
}

TEST (LocalCategorizer, long_tokens_that_disagree_give_no_answer)
{
    RememberedEntries remembered;
    LocalCategorizer local {{}, accounts,
                            {{{"AAAAAAA1", ""}, "Expenses:Dining"}, {{"BBBBBBB2", ""}, "Expenses:Shopping"}},
                            remembered};
    EXPECT_FALSE (local.suggest_one ({"AAAAAAA1 BBBBBBB2", ""}));
}

TEST (LocalCategorizer, keywords_are_a_hint_below_the_threshold)
{
    RememberedEntries remembered;
    LocalCategorizer local {settings (R"({"keywords": {"Expenses:Weekly Expenses": "Groceries"}})"),
                            accounts, {}, remembered};
    auto answer = local.suggest_one ({"HAPPY GROCERIES #9", ""});
    ASSERT_TRUE (answer);
    EXPECT_EQ (answer->account, "Expenses:Weekly Expenses");
    EXPECT_DOUBLE_EQ (answer->certainty, 0.7);
    EXPECT_LT (answer->certainty, local.threshold ());
    EXPECT_EQ (remembered.size (), 0u); // only answers that reach the threshold are remembered
}

TEST (LocalCategorizer, stops_at_the_first_method_that_reaches_the_threshold)
{
    // The same entry (1.0) comes before the business name, which would say otherwise.
    RememberedEntries remembered;
    LocalCategorizer local {settings (R"({"businesses": {"Expenses:Dining": "Corner Shop"}})"),
                            accounts, {{{"CORNER SHOP", ""}, "Expenses:Weekly Expenses"}}, remembered};
    auto answer = local.suggest_one ({"Corner Shop", ""});
    ASSERT_TRUE (answer);
    EXPECT_EQ (answer->account, "Expenses:Weekly Expenses");

    // With a threshold above 0.9, a long token isn't enough, and the keyword's 0.7 is lower.
    RememberedEntries remembered2;
    LocalCategorizer strict {settings (R"({"threshold": 0.95, "keywords": {"Expenses:Dining": "Diner"}})"),
                             accounts, {{{"DINER 7654321 X", ""}, "Expenses:Shopping"}}, remembered2};
    answer = strict.suggest_one ({"DINER 7654321 Y", ""});
    ASSERT_TRUE (answer);
    EXPECT_EQ (answer->account, "Expenses:Shopping");
    EXPECT_DOUBLE_EQ (answer->certainty, 0.9);
}

TEST (LocalCategorizer, suggests_a_whole_list)
{
    RememberedEntries remembered;
    LocalCategorizer local {settings (R"({"businesses": {"Expenses:Dining": "Joe's Diner"}})"),
                            accounts, {}, remembered};
    Categorizer& categorizer = local;
    auto answers = categorizer.suggest ({{"JOE'S DINER", ""}, {"UNKNOWN", ""}});
    ASSERT_EQ (answers.size (), 2u);
    EXPECT_TRUE (answers[0]);
    EXPECT_FALSE (answers[1]);
}

// Remembered entries

TEST (LocalCategorizer, remembers_answers_that_reach_the_threshold)
{
    TempDir dir;
    auto file = dir.path () / "remembered" / "book.json";
    auto s = settings (R"({"patterns": {"MEGA*MART": "Expenses:Weekly Expenses"}})");
    {
        RememberedEntries remembered {file};
        LocalCategorizer local {s, accounts, {}, remembered};
        ASSERT_TRUE (local.suggest_one ({"MEGA MART 0042", "x.y"}));
        EXPECT_EQ (remembered.size (), 1u);
        remembered.save ();
    }
    ASSERT_TRUE (fs::exists (file));

    // Next time, with the pattern gone from the settings... the settings changed, so it's forgotten.
    {
        RememberedEntries remembered {file};
        EXPECT_EQ (remembered.size (), 1u);
        LocalCategorizer local {settings ("{}"), accounts, {}, remembered};
        EXPECT_EQ (remembered.size (), 0u);
        EXPECT_FALSE (local.suggest_one ({"MEGA MART 0042", "x.y"}));
    }

    // With the same settings, it is answered from the list, with the first reason.
    {
        RememberedEntries remembered {file};
        LocalCategorizer local {s, accounts, {}, remembered};
        remembered.remember (strip ("ODD ENTRY"), {"Expenses:Gifts", 1.0, "earlier"});
        auto answer = local.suggest_one ({"Odd  Entry", ""});
        ASSERT_TRUE (answer);
        EXPECT_EQ (answer->account, "Expenses:Gifts");
        EXPECT_EQ (answer->reason, "earlier");
    }
}

TEST (LocalCategorizer, the_remembered_list_comes_first)
{
    RememberedEntries remembered;
    remembered.use_settings ("");
    remembered.remember (strip ("CORNER SHOP"), {"Expenses:Dining", 1.0, "earlier"});
    LocalCategorizer local {{}, accounts, {}, remembered};
    // Remembered entries are checked before anything else.
    EXPECT_EQ (local.suggest_one ({"CORNER SHOP", ""})->account, "Expenses:Dining");
}

TEST (LocalCategorizer, drops_remembered_entries_that_no_longer_fit)
{
    RememberedEntries remembered;
    remembered.use_settings ("");
    remembered.remember (strip ("CORNER SHOP"), {"Expenses:Dining", 1.0, "earlier"});
    remembered.remember (strip ("OLD PLACE"), {"Expenses:Closed Account", 1.0, "earlier"});
    remembered.remember (strip ("STILL GOOD"), {"Expenses:Shopping", 0.9, "earlier"});
    // The user has since given CORNER SHOP another category in the register.
    LocalCategorizer local {{}, accounts,
                            {{{"CORNER SHOP", ""}, "Expenses:Weekly Expenses"},
                             {{"STILL GOOD", ""}, "Expenses:Shopping"}},
                            remembered};
    EXPECT_EQ (remembered.size (), 1u);
    EXPECT_EQ (local.suggest_one ({"CORNER SHOP", ""})->account, "Expenses:Weekly Expenses");
}

TEST (LocalCategorizer, the_users_choice_replaces_a_remembered_answer)
{
    RememberedEntries remembered;
    LocalCategorizer local {settings (R"({"patterns": {"QUICK*STOP": "Expenses:Auto:Fuel"}})"),
                            accounts, {}, remembered};
    ASSERT_EQ (local.suggest_one ({"QUICK STOP 12", ""})->account, "Expenses:Auto:Fuel");
    local.chosen ({"QUICK STOP 12", ""}, "Expenses:Weekly Expenses");
    auto answer = local.suggest_one ({"QUICK STOP 12", ""});
    EXPECT_EQ (answer->account, "Expenses:Weekly Expenses");
    EXPECT_DOUBLE_EQ (answer->certainty, 1.0);

    // A choice also counts for similar entries in the rest of the import.
    local.chosen ({"NEW PLACE 7778889", ""}, "Expenses:Dining");
    EXPECT_EQ (local.suggest_one ({"NEW PLACE 7778889", ""})->account, "Expenses:Dining");
    EXPECT_EQ (local.suggest_one ({"OTHER TEXT 7778889", ""})->account, "Expenses:Dining");
}

TEST (LocalCategorizer, a_damaged_remembered_file_is_treated_as_empty)
{
    TempDir dir;
    auto file = dir.path () / "book.json";
    std::ofstream {file} << "{ not json";
    RememberedEntries remembered {file};
    EXPECT_EQ (remembered.size (), 0u);
    remembered.save ();
    EXPECT_NO_THROW (RememberedEntries {file});
}
