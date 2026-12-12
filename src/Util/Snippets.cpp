/*
 * Copyright (C) 2019-2026 CP Editor contributors
 *
 * This file is part of CP Editor.
 *
 * CP Editor is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "Util/Snippets.hpp"
#include <QRegularExpression>

namespace Util
{
namespace
{
struct Expander
{
    QString out;
    QString indent;
    int zeroPos = -1;    // $0 / $(cursor)
    int firstField = -1; // number of the lowest other field seen
    int firstFieldPos = -1;

    void field(int number)
    {
        if (number == 0)
        {
            if (zeroPos < 0)
                zeroPos = out.size();
        }
        else if (firstField < 0 || number < firstField)
        {
            firstField = number;
            firstFieldPos = out.size();
        }
    }

    // Expands content[from, to)
    void run(const QString &s, int from, int to)
    {
        int i = from;
        while (i < to)
        {
            const QChar c = s[i];
            if (c == '\\' && i + 1 < to && (s[i + 1] == '$' || s[i + 1] == '\\' || s[i + 1] == '}'))
            {
                out += s[i + 1];
                i += 2;
                continue;
            }
            if (c == '\n')
            {
                out += '\n';
                out += indent;
                ++i;
                continue;
            }
            if (c == '\r')
            {
                ++i;
                continue;
            }
            if (c != '$' || i + 1 >= to)
            {
                out += c;
                ++i;
                continue;
            }

            const QChar n = s[i + 1];
            if (s.mid(i, 9) == "$(cursor)")
            {
                field(0);
                i += 9;
            }
            else if (n.isDigit())
            {
                int j = i + 1;
                while (j < to && s[j].isDigit())
                    ++j;
                field(s.mid(i + 1, j - i - 1).toInt());
                i = j;
            }
            else if (n == '{')
            {
                // Find the matching brace
                int depth = 0, j = i + 1;
                for (; j < to; ++j)
                {
                    if (s[j] == '\\')
                    {
                        ++j;
                        continue;
                    }
                    if (s[j] == '{')
                        ++depth;
                    else if (s[j] == '}' && --depth == 0)
                        break;
                }
                if (j >= to)
                {
                    out += c;
                    ++i;
                    continue;
                }
                const int innerStart = i + 2, innerEnd = j;
                int k = innerStart;
                while (k < innerEnd && s[k].isDigit())
                    ++k;
                if (k > innerStart)
                {
                    field(s.mid(innerStart, k - innerStart).toInt());
                    if (k < innerEnd && s[k] == ':')
                        run(s, k + 1, innerEnd); // keep the default text
                }
                // ${VARIABLE...}: Sublime variables are not supported, they become empty
                i = j + 1;
            }
            else if (n.isLetter() || n == '_')
            {
                // $VARIABLE: becomes empty
                int j = i + 1;
                while (j < to && (s[j].isLetterOrNumber() || s[j] == '_'))
                    ++j;
                i = j;
            }
            else
            {
                out += c;
                ++i;
            }
        }
    }
};
} // namespace

ExpandedSnippet expandSnippet(const QString &content, const QString &indent)
{
    Expander e;
    e.indent = indent;
    e.run(content, 0, content.size());
    int cursor = e.zeroPos >= 0 ? e.zeroPos : (e.firstFieldPos >= 0 ? e.firstFieldPos : e.out.size());
    return {e.out, cursor};
}

static QString unescapeXml(QString s)
{
    s.replace("&lt;", "<").replace("&gt;", ">").replace("&quot;", "\"").replace("&apos;", "'");
    return s.replace("&amp;", "&");
}

bool parseSublimeSnippet(const QString &xml, QString *trigger, QString *content)
{
    static const QRegularExpression cdata(R"(<content>\s*<!\[CDATA\[(.*?)\]\]>\s*</content>)",
                                          QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression plain(R"(<content>(.*?)</content>)",
                                          QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression tab(R"(<tabTrigger>\s*(.*?)\s*</tabTrigger>)",
                                        QRegularExpression::DotMatchesEverythingOption);

    QString body;
    auto m = cdata.match(xml);
    if (m.hasMatch())
        body = m.captured(1);
    else
    {
        m = plain.match(xml);
        if (!m.hasMatch())
            return false;
        body = unescapeXml(m.captured(1));
    }

    // CDATA usually starts with a line break and ends with one: Sublime drops them
    if (body.startsWith("\r\n"))
        body.remove(0, 2);
    else if (body.startsWith('\n'))
        body.remove(0, 1);
    while (body.endsWith('\n') || body.endsWith('\r') || body.endsWith(' ') || body.endsWith('\t'))
        body.chop(1);

    *content = body;
    auto t = tab.match(xml);
    *trigger = t.hasMatch() ? unescapeXml(t.captured(1)) : QString();
    return true;
}

const QStringList &cppCompletionWords()
{
    static const QStringList words = [] {
        QStringList w = QString(
                            // Keywords
                            "alignas alignof and asm auto bool break case catch char char16_t char32_t class const "
                            "const_cast constexpr consteval constinit continue decltype default delete do double "
                            "dynamic_cast else enum explicit export extern false float for friend goto if inline int "
                            "long mutable namespace new noexcept not nullptr operator or override private protected "
                            "public register reinterpret_cast return short signed sizeof static static_assert "
                            "static_cast struct switch template this thread_local throw true try typedef typeid "
                            "typename union unsigned using virtual void volatile wchar_t while xor final concept "
                            "requires co_await co_return co_yield "
                            // Preprocessor
                            "include define ifdef ifndef endif pragma undef "
                            // Types and containers
                            "std string vector array deque list forward_list map multimap unordered_map "
                            "unordered_multimap set multiset unordered_set unordered_multiset stack queue "
                            "priority_queue pair tuple bitset optional variant function size_t int64_t uint64_t "
                            "int32_t uint32_t int8_t uint8_t ptrdiff_t string_view stringstream istringstream "
                            "ostringstream complex valarray numeric_limits greater less greater_equal less_equal "
                            "hash mt19937 mt19937_64 random_device uniform_int_distribution "
                            "uniform_real_distribution chrono steady_clock high_resolution_clock iterator "
                            "reverse_iterator const_iterator tree_order_statistics_node_update "
                            // Functions and members
                            "cin cout cerr clog endl getline ios_base sync_with_stdio tie fixed setprecision setw "
                            "setfill scanf printf puts gets freopen push_back emplace_back pop_back push_front "
                            "emplace_front pop_front emplace push pop top front back begin end rbegin rend cbegin "
                            "cend size empty clear insert erase find count contains lower_bound upper_bound "
                            "equal_range resize reserve assign swap substr length append replace compare at data "
                            "first second make_pair make_tuple get tie sort stable_sort partial_sort nth_element "
                            "reverse rotate unique next_permutation prev_permutation binary_search accumulate "
                            "partial_sum adjacent_difference iota fill fill_n copy copy_if transform for_each "
                            "count_if find_if all_of any_of none_of max_element min_element minmax_element "
                            "max min abs labs llabs fabs sqrt sqrtl cbrt pow powl exp log log2 log10 floor ceil "
                            "round hypot __gcd gcd lcm __builtin_popcount __builtin_popcountll __builtin_clz "
                            "__builtin_clzll __builtin_ctz __builtin_ctzll memset memcpy strlen to_string stoi "
                            "stol stoll stoull stod stold isdigit isalpha isalnum islower isupper tolower toupper "
                            "set_union set_intersection set_difference merge shuffle iter_swap distance advance "
                            "next prev back_inserter inserter move forward make_shared make_unique "
                            // Constants
                            "INT_MAX INT_MIN LLONG_MAX LLONG_MIN UINT_MAX ULLONG_MAX LONG_MAX LONG_MIN DBL_MAX "
                            "EOF NULL M_PI")
                            .split(' ', Qt::SkipEmptyParts);
        w.removeDuplicates();
        w.sort(Qt::CaseInsensitive);
        return w;
    }();
    return words;
}
} // namespace Util
