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

#ifndef UTIL_SNIPPETS_HPP
#define UTIL_SNIPPETS_HPP

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

namespace Util
{
struct ExpandedSnippet
{
    QString text; // the text to insert
    int cursor;   // where the cursor goes, as an offset into text
};

/**
 * Turns snippet content into plain text. Understands Sublime Text and CP Editor placeholders:
 *   $0, ${0}, $(cursor)   the cursor position
 *   ${1:default}, ${1}, $1 other fields: the default text is kept, the first one is used for
 *                          the cursor when there is no $0
 *   \$                     a literal dollar sign
 * Every line after the first one gets `indent` in front, so the snippet keeps the current indentation.
 */
ExpandedSnippet expandSnippet(const QString &content, const QString &indent = QString());

/**
 * Reads a .sublime-snippet file. Returns false when it has no <content>.
 * `trigger` is the <tabTrigger>, or empty when the file has none.
 */
bool parseSublimeSnippet(const QString &xml, QString *trigger, QString *content);

/**
 * C++ keywords and common standard library names, offered while typing.
 */
const QStringList &cppCompletionWords();

/**
 * Standard competitive programming snippets (name, content), added once to the C++ snippets.
 */
QList<QPair<QString, QString>> defaultCppSnippets();
} // namespace Util

#endif // UTIL_SNIPPETS_HPP
