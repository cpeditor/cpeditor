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

#ifndef UTIL_TESTIMPORT_HPP
#define UTIL_TESTIMPORT_HPP

#include "Util/MacTextExtract.hpp"
#include <QList>
#include <QPair>
#include <QString>

namespace Util
{
struct ImportedTests
{
    QList<QPair<QString, QString>> tests; // (input, expected output)
    QString error;                        // why nothing could be imported
    QString note;                         // extra information for the user
    QString statement;                    // PDFs and text files: the text, for the test generator
    QString statementFile;                // PDFs and images: the file a picture of the statement comes from
};

/**
 * Test cases from a ZIP file, a folder, a PDF, an image (PNG/JPG...) or a text file.
 * Folders and ZIPs: input and output files are paired by name (1.in / 1.out, input00.txt / output00.txt,
 * in/1.txt / out/1.txt, sample-A-1.in / sample-A-1.ans ...).
 * PDFs, images and text: the "Sample Input" / "Sample Output" (or "Example", "Input:", "Output:") blocks.
 */
ImportedTests importTests(const QString &path, bool useDocumentReader = true);

// Exposed for reuse and testing
QList<QPair<QString, QString>> testsFromFolder(const QString &dir, QString *note);
QList<QPair<QString, QString>> samplesFromText(const QString &text);
QList<QPair<QString, QString>> samplesFromLines(QList<TextLine> lines);
QString cleanColumn(const QString &text);
} // namespace Util

#endif // UTIL_TESTIMPORT_HPP
