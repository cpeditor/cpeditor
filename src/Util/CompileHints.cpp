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

#include "Util/CompileHints.hpp"
#include "Util/Snippets.hpp"
#include <QCoreApplication>
#include <QRegularExpression>

namespace Util
{
namespace
{
QString tr(const char *text)
{
    return QCoreApplication::translate("Util::CompileHints", text);
}

struct Rule
{
    QRegularExpression pattern;
    // Builds the hint from the match; %L in the text is the line number
    QString (*hint)(const QRegularExpressionMatch &m);
};

QString isStdName(const QString &name)
{
    return Util::cppCompletionWords().contains(name) ? name : QString();
}

const QList<Rule> &rules()
{
    using M = QRegularExpressionMatch;
    static const QList<Rule> list = {
        {
            QRegularExpression(R"(expected '\}' at end of input|expected '\}'$)"),
            [](const M &) {
                return tr("A closing '}' is missing: a function, loop or class is never closed. Count the { and }.");
            },
        },
        {
            QRegularExpression(R"(expected (?:',' or )?';')"),
            [](const M &) {
                return tr("Line %L: a ';' is missing, usually at the end of this line or the line above.");
            },
        },
        {
            QRegularExpression(R"(expected '\)')"),
            [](const M &) { return tr("Line %L: a ')' is missing. Count the brackets on this line."); },
        },
        {
            QRegularExpression(R"(expected primary-expression before '(.+?)'|expected expression)"),
            [](const M &) {
                return tr("Line %L: something is missing in this expression (an extra comma, an operator with nothing "
                          "after it, or a type written where a value should be).");
            },
        },
        {
            QRegularExpression(R"('(\w+)' was not declared in this scope|use of undeclared identifier '(\w+)')"),
            [](const M &m) {
                const QString name = m.captured(1).isEmpty() ? m.captured(2) : m.captured(1);
                if (!isStdName(name).isEmpty())
                    return tr("Line %L: '%1' is a standard name. Add '#include <bits/stdc++.h>' and "
                              "'using namespace std;' at the top.")
                        .arg(name);
                return tr("Line %L: '%1' is not declared here. Check the spelling, declare it before this line, or "
                          "check "
                          "that it is not declared inside another { } block.")
                    .arg(name);
            },
        },
        {
            QRegularExpression(R"('(\w+)' does not name a type|unknown type name '(\w+)')"),
            [](const M &m) {
                const QString name = m.captured(1).isEmpty() ? m.captured(2) : m.captured(1);
                return tr("Line %L: '%1' is not a known type. Check the spelling, or add '#include <bits/stdc++.h>' "
                          "and 'using namespace std;'. Outside a function you can only declare things.")
                    .arg(name);
            },
        },
        {
            QRegularExpression(R"('(\w+)' is not a member of 'std'|no member named '(\w+)' in namespace 'std')"),
            [](const M &m) {
                const QString name = m.captured(1).isEmpty() ? m.captured(2) : m.captured(1);
                return tr("Line %L: std::%1 does not exist or needs an #include. Check the spelling, or use "
                          "'#include <bits/stdc++.h>'.")
                    .arg(name);
            },
        },
        {
            QRegularExpression(R"(no matching function for call to '(?:std::)?(max|min)\()"),
            [](const M &) {
                return tr("Line %L: max/min need both values of the same type (e.g. int and long long). Write "
                          "max<long long>(a, b) or cast one side.");
            },
        },
        {
            QRegularExpression(R"(no matching (?:member )?function for call to)"),
            [](const M &) {
                return tr("Line %L: the function is called with the wrong number or types of arguments. Compare the "
                          "call with the function's definition.");
            },
        },
        {
            QRegularExpression(R"(no match for 'operator(.+?)'|invalid operands to binary expression)"),
            [](const M &) {
                return tr("Line %L: this operator does not work for these types (e.g. cout << vector, or comparing a "
                          "pair with an int). Work with the elements instead.");
            },
        },
        {
            QRegularExpression(R"(request for member '(\w+)' in .*pointer type|member reference type .* is a pointer)"),
            [](const M &) { return tr("Line %L: this is a pointer, so use '->' instead of '.' (e.g. node->next)."); },
        },
        {
            QRegularExpression(R"(has no member named '(\w+)'|no member named '(\w+)' in)"),
            [](const M &m) {
                const QString name = m.captured(1).isEmpty() ? m.captured(2) : m.captured(1);
                return tr("Line %L: this type has no '%1'. Check the spelling (size, push_back, ...) and the "
                          "variable's type.")
                    .arg(name);
            },
        },
        {
            QRegularExpression(R"(cannot convert|invalid conversion from|could not convert|no viable conversion)"),
            [](const M &) {
                return tr("Line %L: wrong type here, e.g. a vector where an int is expected, or a function returning "
                          "the wrong type.");
            },
        },
        {
            QRegularExpression(R"(redefinition of|redeclaration of|conflicting declaration)"),
            [](const M &) { return tr("Line %L: this name is declared twice in the same place. Rename one of them."); },
        },
        {
            QRegularExpression(R"(lvalue required as left operand of assignment|expression is not assignable)"),
            [](const M &) {
                return tr("Line %L: you are assigning to something that is not a variable. Did you mean '==' instead "
                          "of '='?");
            },
        },
        {
            QRegularExpression(R"(suggest parentheses around assignment used as truth value|using the result of an )"
                               R"(assignment as a condition)"),
            [](const M &) { return tr("Line %L: '=' inside a condition assigns. Use '==' to compare."); },
        },
        {
            QRegularExpression(R"(control reaches end of non-void function|non-void function does not return a value)"),
            [](const M &) {
                return tr("Line %L: this function can finish without 'return'. Add a return at the end.");
            },
        },
        {
            QRegularExpression(R"(comparison of integer expressions of different signedness|comparison of integers of )"
                               R"(different signs)"),
            [](const M &) {
                return tr("Line %L: comparing an int with .size() (unsigned). Write (int)v.size() to avoid bugs when "
                          "the vector is empty.");
            },
        },
        {
            QRegularExpression(R"(missing terminating (["']) character)"),
            [](const M &m) {
                return tr("Line %L: a string or char is never closed. Add the closing %1.").arg(m.captured(1));
            },
        },
        {
            QRegularExpression(R"(stray '.+?' in program|non-ASCII characters are not allowed)"),
            [](const M &) {
                return tr("Line %L: an invalid character, often from copying code from a web page. Retype this line.");
            },
        },
        {
            QRegularExpression(R"(expected unqualified-id)"),
            [](const M &) {
                return tr("Line %L: something is out of place, often an extra '}' or ';', or code outside a function.");
            },
        },
        {
            QRegularExpression(R"(overflow in (?:expression|conversion)|integer overflow)"),
            [](const M &) { return tr("Line %L: the value overflows int. Use long long, e.g. 1LL * a * b."); },
        },
        {
            QRegularExpression(R"(variable length array|variable-sized object)"),
            [](const M &) {
                return tr("Line %L: arrays whose size is known only at run time are not standard. Use vector<int> "
                          "a(n).");
            },
        },
        {
            QRegularExpression(R"(jump to case label|crosses initialization|cannot jump from switch statement)"),
            [](const M &) {
                return tr("Line %L: a variable is declared inside a case without braces. Put the case body in { }.");
            },
        },
        {
            QRegularExpression(R"(array subscript .* (?:above|outside|is past) array bounds|array index \d+ is past)"),
            [](const M &) { return tr("Line %L: the index goes past the end of the array."); },
        },
        {
            QRegularExpression(R"(expected '(.+?)' before)"),
            [](const M &m) { return tr("Line %L: '%1' is missing before this point.").arg(m.captured(1)); },
        },
    };
    return list;
}
} // namespace

QStringList compileErrorHints(const QString &compilerOutput, int limit)
{
    QStringList hints;
    auto add = [&hints](const QString &hint) {
        if (!hint.isEmpty() && !hints.contains(hint))
            hints.push_back(hint);
    };

    // Linker errors have no line number
    if (compilerOutput.contains("undefined reference to `main'") ||
        compilerOutput.contains("\"_main\", referenced from"))
        add(tr("There is no main() function. For LeetCode keep the main() part of the file: only class Solution is "
               "copied when you submit."));

    static const QRegularExpression undefinedRef(R"(undefined reference to `([^'(]+))");
    auto refs = undefinedRef.globalMatch(compilerOutput);
    while (refs.hasNext())
    {
        const QString name = refs.next().captured(1);
        if (name != "main")
            add(tr("'%1' is declared but never defined (it has no body).").arg(name));
    }

    static const QRegularExpression diagnostic(R"(^.*?:(\d+):(?:\d+:)?\s*(?:fatal )?(error|warning):\s*(.*)$)",
                                               QRegularExpression::MultilineOption);
    auto it = diagnostic.globalMatch(compilerOutput);
    while (it.hasNext() && hints.size() < limit)
    {
        const auto d = it.next();
        const QString line = d.captured(1);
        const QString message = d.captured(3);
        for (const auto &rule : rules())
        {
            const auto m = rule.pattern.match(message);
            if (m.hasMatch())
            {
                add(rule.hint(m).replace("%L", line));
                break;
            }
        }
    }

    while (hints.size() > limit)
        hints.removeLast();
    return hints;
}
} // namespace Util
