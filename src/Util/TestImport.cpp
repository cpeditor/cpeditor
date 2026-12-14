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

#include "Util/TestImport.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <algorithm>

namespace Util
{
namespace
{
QString tr(const char *text)
{
    return QCoreApplication::translate("Util::TestImport", text);
}

QString readText(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.readAll()).replace("\r\n", "\n");
}

// ---------------------------------------------------------------------------------------------------------------
// Folders and ZIPs: pair input and output files by name

enum class Role
{
    None,
    Input,
    Output
};

const QRegularExpression &roleWordRe()
{
    // "in", "input00", "inputs/", "out", "ans", "answers" ... as a word of the path (digits may follow)
    static const QRegularExpression re(
        R"((?<![a-z])(inputs?|outputs?|answers?|expected|results?|in|inp|out|ans|res)(?=[^a-z]|$))");
    return re;
}

const QStringList &inputExts()
{
    static const QStringList exts = {"in", "inp", "input"};
    return exts;
}

const QStringList &outputExts()
{
    static const QStringList exts = {"out", "ans", "a", "ok", "res", "expected", "output", "answer", "sol"};
    return exts;
}

// Files that are never test data: code, pictures, documents, archives, build output
bool isSkippedFile(const QString &relative)
{
    static const QStringList skippedExts = {
        "c",    "cc",  "cpp", "cxx", "h",    "hpp",  "py",   "java", "kt",    "js",   "ts",  "go",      "rs",
        "rb",   "cs",  "php", "sh",  "bat",  "exe",  "o",    "obj",  "class", "jar",  "pdf", "png",     "jpg",
        "jpeg", "gif", "bmp", "svg", "md",   "html", "htm",  "xml",  "json",  "yaml", "yml", "zip",     "tar",
        "gz",   "rar", "7z",  "doc", "docx", "ppt",  "pptx", "xls",  "xlsx",  "tex",  "log", "ds_store"};
    static const QRegularExpression toolNames(
        R"((^|/)(checker|validator|generator|gen|interactor|solution|main|readme|makefile|cmakelists)(\.[a-z0-9]+)?$)");
    const QString lower = relative.toLower();
    return skippedExts.contains(QFileInfo(lower).suffix()) || toolNames.match(lower).hasMatch();
}

Role roleOf(const QString &relativePath)
{
    const QFileInfo info(relativePath);
    const QString ext = info.suffix().toLower();
    if (inputExts().contains(ext))
        return Role::Input;
    if (outputExts().contains(ext))
        return Role::Output;

    Role role = Role::None;
    auto it = roleWordRe().globalMatch(relativePath.toLower());
    while (it.hasNext())
    {
        const QString word = it.next().captured(1);
        role = word.startsWith("in") ? Role::Input : Role::Output; // the last word wins (file name over folder)
    }
    return role;
}

// The name without its role, so that "1.in" and "1.out", "in/3.txt" and "out/3.txt" get the same key
QString pairKey(const QString &relativePath)
{
    QString key = relativePath.toLower();
    const QString ext = QFileInfo(key).suffix();
    if (inputExts().contains(ext) || outputExts().contains(ext))
        key.chop(ext.size() + 1);
    key.replace(roleWordRe(), "#");
    return key;
}

// Names an output's input could have when the input has no "in" in its name:
// "H.out.txt" -> "H.txt", "01.a" -> "01", "data.ans" -> "data.txt" / "data", "x_output.txt" -> "x.txt"
QStringList inputCandidates(const QString &outputRelative)
{
    const QString lower = outputRelative.toLower();
    QStringList candidates;
    const QString ext = QFileInfo(lower).suffix();
    if (outputExts().contains(ext))
    {
        const QString base = lower.left(lower.size() - ext.size() - 1);
        candidates << base << base + ".txt" << base + ".in" << base + ".dat";
    }
    static const QRegularExpression token(R"([._-]?(outputs?|answers?|expected|results?|out|ans|res)(?=[._/-]|$))");
    QString stripped = lower;
    stripped.replace(token, "");
    if (stripped != lower)
        candidates << stripped << stripped + ".txt";
    candidates.removeDuplicates();
    return candidates;
}

bool naturalLess(const QString &a, const QString &b)
{
    int i = 0;
    int j = 0;
    while (i < a.size() && j < b.size())
    {
        if (a[i].isDigit() && b[j].isDigit())
        {
            int ei = i;
            int ej = j;
            while (ei < a.size() && a[ei].isDigit())
                ++ei;
            while (ej < b.size() && b[ej].isDigit())
                ++ej;
            const qulonglong x = a.mid(i, ei - i).toULongLong();
            const qulonglong y = b.mid(j, ej - j).toULongLong();
            if (x != y)
                return x < y;
            i = ei;
            j = ej;
            continue;
        }
        if (a[i] != b[j])
            return a[i] < b[j];
        ++i;
        ++j;
    }
    return a.size() - i < b.size() - j;
}

QList<QPair<QString, QString>> pairFiles(const QString &root, const QStringList &files, QString *note)
{
    QMap<QString, QString> inputs;  // key -> path
    QMap<QString, QString> outputs; // key -> path
    QMap<QString, QString> others;  // lower-case relative path -> path (no role in the name)
    QMap<QString, QString> outputRelative;
    int skipped = 0;
    for (const auto &path : files)
    {
        const QString relative = QDir(root).relativeFilePath(path);
        if (isSkippedFile(relative))
        {
            ++skipped;
            continue;
        }
        switch (roleOf(relative))
        {
        case Role::Input:
            inputs.insert(pairKey(relative), path);
            break;
        case Role::Output:
            outputs.insert(pairKey(relative), path);
            outputRelative.insert(pairKey(relative), relative);
            break;
        case Role::None:
            others.insert(relative.toLower(), path);
            break;
        }
    }

    // Outputs whose input has no role in its name ("H.txt" + "H.out.txt", Polygon "01" + "01.a")
    for (auto it = outputs.cbegin(); it != outputs.cend(); ++it)
    {
        if (inputs.contains(it.key()))
            continue;
        for (const auto &candidate : inputCandidates(outputRelative.value(it.key())))
        {
            if (others.contains(candidate))
            {
                inputs.insert(it.key(), others.take(candidate));
                break;
            }
        }
    }

    // Natural order: test2 before test10
    QStringList keys = inputs.keys();
    std::sort(keys.begin(), keys.end(), naturalLess);

    QList<QPair<QString, QString>> tests;
    int withoutOutput = 0;
    for (const auto &key : keys)
    {
        const QString output = outputs.value(key);
        if (output.isEmpty())
            ++withoutOutput;
        tests.push_back({readText(inputs.value(key)), output.isEmpty() ? QString() : readText(output)});
    }
    QStringList notes;
    if (withoutOutput > 0)
        notes << tr("%1 input files had no matching output file; their expected output is empty.").arg(withoutOutput);
    if (!others.isEmpty())
        notes << tr("%1 files could not be recognised as input or output and were skipped.").arg(others.size());
    if (note != nullptr)
        *note = notes.join(' ');
    Q_UNUSED(skipped)
    return tests;
}

// ---------------------------------------------------------------------------------------------------------------
// Text of a statement (PDF, image): find the sample blocks

enum class Marker
{
    None,
    Input,
    Output,
    Stop
};

Marker markerOf(const QString &rawLine)
{
    const QString line = rawLine.trimmed();
    static const QRegularExpression input(
        R"(^(sample|example|exemple|ejemplo)?\s*(test\s*)?(input|in|stdin|standard input)\s*(#?\s*\d+)?\s*[:.]?$)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression output(
        R"(^(sample|example|exemple|ejemplo)?\s*(test\s*)?(output|out|stdout|standard output|answer)\s*(#?\s*\d+)?\s*[:.]?$)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression stop(
        R"(^(note|notes|explanation|explanations|constraints?|hints?|scoring|subtasks?|examples?|samples?|problem\b|limits?|time limit|memory limit|interaction)\b.*$|^[A-Z]\.\s+\S)",
        QRegularExpression::CaseInsensitiveOption);
    if (input.match(line).hasMatch())
        return Marker::Input;
    if (output.match(line).hasMatch())
        return Marker::Output;
    if (stop.match(line).hasMatch())
        return Marker::Stop;
    return Marker::None;
}

// A sentence of the statement rather than sample data
bool isProse(const QString &line)
{
    static const QRegularExpression word(R"([A-Za-z]{3,})");
    int words = 0;
    auto it = word.globalMatch(line);
    while (it.hasNext())
    {
        it.next();
        ++words;
    }
    const QString t = line.trimmed();
    return words >= 6 && (t.endsWith('.') || t.endsWith(':') || t.contains(", ") || words >= 10);
}

// "Definition of letters (sample-A-1.in):" or "Input image (x.png):"
bool isLabel(const QString &line)
{
    const QString t = line.trimmed();
    static const QRegularExpression fileName(R"(\(\s*[\w.-]+\.\w+\s*\)\s*:?$)");
    return t.endsWith(':') || fileName.match(t).hasMatch();
}

QString joinBlock(QStringList lines)
{
    while (!lines.isEmpty() && lines.first().trimmed().isEmpty())
        lines.removeFirst();
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty())
        lines.removeLast();
    for (auto &line : lines)
    {
        while (line.endsWith(' ') || line.endsWith('\t'))
            line.chop(1);
    }
    return lines.isEmpty() ? QString() : lines.join('\n') + '\n';
}

QString readBlock(const QStringList &lines, int from, int *end)
{
    QStringList block;
    int i = from;
    // A label such as "Definition of letters (sample-A-1.in):" may come first
    while (i < lines.size() && lines[i].trimmed().isEmpty())
        ++i;
    if (i < lines.size() && isLabel(lines[i]) && markerOf(lines[i]) == Marker::None)
        ++i;
    for (; i < lines.size(); ++i)
    {
        const QString &line = lines[i];
        if (markerOf(line) != Marker::None || isProse(line) || (isLabel(line) && !block.isEmpty()))
            break;
        block.push_back(line);
    }
    if (end != nullptr)
        *end = i;
    return joinBlock(block);
}

bool looksLikeData(const QString &block)
{
    if (block.trimmed().isEmpty())
        return false;
    for (const auto &line : block.split('\n'))
    {
        if (isProse(line))
            return false;
    }
    return true;
}
} // namespace

QList<QPair<QString, QString>> testsFromFolder(const QString &dir, QString *note)
{
    QStringList files;
    QDirIterator it(dir, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext())
    {
        const QString path = it.next();
        const QString relative = QDir(dir).relativeFilePath(path);
        if (relative.startsWith("__MACOSX") || relative.contains("/.") || relative.startsWith('.'))
            continue;
        if (QFileInfo(path).size() > 256LL * 1024 * 1024)
            continue;
        files.push_back(path);
    }
    return pairFiles(dir, files, note);
}

QList<QPair<QString, QString>> samplesFromText(const QString &text)
{
    const QStringList lines = QString(text).replace("\r\n", "\n").replace('\r', '\n').split('\n');
    QList<QPair<QString, QString>> tests;

    for (int i = 0; i < lines.size(); ++i)
    {
        if (markerOf(lines[i]) != Marker::Input)
            continue;
        int afterInput = i + 1;
        const QString input = readBlock(lines, i + 1, &afterInput);
        // The output marker must come next
        int j = afterInput;
        while (j < lines.size() && lines[j].trimmed().isEmpty())
            ++j;
        if (j >= lines.size() || markerOf(lines[j]) != Marker::Output)
            continue;
        int afterOutput = j + 1;
        const QString output = readBlock(lines, j + 1, &afterOutput);
        // Skip the statement's "Input" / "Output" sections: they are sentences, not data
        if (looksLikeData(input))
            tests.push_back({input, output});
        i = afterOutput - 1;
    }
    return tests;
}

QString cleanColumn(const QString &text)
{
    const QStringList lines = QString(text).replace("\r\n", "\n").replace('\r', '\n').split('\n');
    return readBlock(lines, 0, nullptr);
}

QList<QPair<QString, QString>> samplesFromLines(QList<TextLine> lines)
{
    std::sort(lines.begin(), lines.end(), [](const TextLine &a, const TextLine &b) {
        if (qAbs(a.top - b.top) > 0.006)
            return a.top < b.top;
        return a.left < b.left;
    });

    // Side by side: an input header and an output header on the same row
    QList<QPair<QString, QString>> tests;
    for (int i = 0; i < lines.size(); ++i)
    {
        if (markerOf(lines[i].text) != Marker::Input)
            continue;
        const TextLine &in = lines[i];
        for (const auto &out : lines)
        {
            if (markerOf(out.text) != Marker::Output || out.left <= in.right)
                continue;
            if (qAbs((out.top + out.bottom) / 2 - (in.top + in.bottom) / 2) > (in.bottom - in.top))
                continue;
            // Rows below the headers, until the next input header
            double limit = 1e9;
            for (const auto &other : lines)
            {
                if (markerOf(other.text) == Marker::Input && other.top > in.bottom && other.top < limit)
                    limit = other.top;
            }
            QStringList left;
            QStringList right;
            for (const auto &line : lines)
            {
                if (line.top <= in.bottom - 0.002 || line.top >= limit)
                    continue;
                (line.left < out.left - 0.01 ? left : right).push_back(line.text);
            }
            const QString input = cleanColumn(left.join('\n'));
            if (looksLikeData(input))
                tests.push_back({input, cleanColumn(right.join('\n'))});
            break;
        }
    }
    if (!tests.isEmpty())
        return tests;

    // One under the other: rebuild the text row by row
    QStringList rows;
    double rowTop = -1;
    for (const auto &line : lines)
    {
        if (rows.isEmpty() || qAbs(line.top - rowTop) > 0.006)
        {
            rows.push_back(line.text);
            rowTop = line.top;
        }
        else
        {
            rows.last() += ' ' + line.text;
        }
    }
    return samplesFromText(rows.join('\n'));
}

namespace
{
// Apple's document reader (Swift helper bundled in the app, macOS 26+): understands tables
bool runDocumentReader(const QString &path, QList<QPair<QString, QString>> *tests, QList<TextLine> *lines)
{
    const QString helper = QCoreApplication::applicationDirPath() + "/cpeditor-docreader";
    if (!QFileInfo::exists(helper))
        return false;
    QProcess process;
    process.start(helper, {path});
    if (!process.waitForFinished(90000) || process.exitCode() != 0)
    {
        process.kill();
        return false;
    }
    const auto doc = QJsonDocument::fromJson(process.readAllStandardOutput()).object();

    // Tables whose first row names the input and output columns
    for (const auto &tableValue : doc["tables"].toArray())
    {
        const auto rows = tableValue.toArray();
        if (rows.size() < 2)
            continue;
        const auto header = rows.first().toArray();
        int inputColumn = -1;
        int outputColumn = -1;
        for (int c = 0; c < header.size(); ++c)
        {
            const auto marker = markerOf(header[c].toString());
            if (marker == Marker::Input && inputColumn < 0)
                inputColumn = c;
            else if (marker == Marker::Output && outputColumn < 0)
                outputColumn = c;
        }
        if (inputColumn < 0 || outputColumn < 0)
            continue;
        for (int r = 1; r < rows.size(); ++r)
        {
            const auto row = rows[r].toArray();
            const QString input = cleanColumn(row.at(inputColumn).toString());
            if (looksLikeData(input))
                tests->push_back({input, cleanColumn(row.at(outputColumn).toString())});
        }
    }

    for (const auto &lineValue : doc["lines"].toArray())
    {
        const auto o = lineValue.toObject();
        lines->push_back({o["text"].toString(), o["left"].toDouble(), o["top"].toDouble(), o["right"].toDouble(),
                          o["bottom"].toDouble()});
    }
    return true;
}

QList<QPair<QString, QString>> samplesFromScan(const QString &path, bool useDocumentReader, QString *error)
{
    QList<QPair<QString, QString>> tests;
    QList<TextLine> lines;
    if (useDocumentReader && runDocumentReader(path, &tests, &lines))
    {
        if (!tests.isEmpty())
            return tests;
        if (!lines.isEmpty())
            return samplesFromLines(lines);
    }
    // The helper is missing or failed: the built-in Vision reader (images only)
    lines.clear();
    if (!extractImageText(path, &lines, error))
        return {};
    return samplesFromLines(lines);
}
} // namespace

ImportedTests importTests(const QString &path, bool useDocumentReader)
{
    ImportedTests result;
    const QFileInfo info(path);
    const QString ext = info.suffix().toLower();

    if (info.isDir())
    {
        result.tests = testsFromFolder(path, &result.note);
        if (result.tests.isEmpty())
            result.error = tr("No input files were found (names like 1.in, input1.txt or in/1.txt).");
        return result;
    }

    if (ext == "zip")
    {
        QTemporaryDir dir;
        if (!dir.isValid())
        {
            result.error = tr("Could not create a temporary folder.");
            return result;
        }
        QString unzip = QStandardPaths::findExecutable("unzip");
        if (unzip.isEmpty() && QFileInfo::exists("/usr/bin/unzip"))
            unzip = "/usr/bin/unzip";
        if (unzip.isEmpty())
        {
            result.error = tr("The unzip tool was not found.");
            return result;
        }
        QProcess process;
        process.start(unzip, {"-qq", "-o", path, "-d", dir.path()});
        if (!process.waitForFinished(120000) || process.exitCode() > 1)
        {
            result.error = tr("The ZIP file could not be unpacked.");
            return result;
        }
        result.tests = testsFromFolder(dir.path(), &result.note);
        if (result.tests.isEmpty())
            result.error = tr("No input files were found in the ZIP (names like 1.in, input1.txt or in/1.txt).");
        return result;
    }

    if (ext == "pdf")
    {
        QString text;
        QList<QPair<QString, QString>> columns;
        if (!extractPdfText(path, &text, &columns, &result.error))
            return result;
        result.statement = text.trimmed().size() >= 20 ? text : QString();
        result.statementFile = path;
        for (const auto &column : columns)
        {
            const QString input = cleanColumn(column.first);
            if (looksLikeData(input))
                result.tests.push_back({input, cleanColumn(column.second)});
        }
        if (result.tests.isEmpty())
            result.tests = samplesFromText(text);
        if (result.tests.isEmpty() && text.trimmed().size() < 20)
        {
            // A scanned PDF (pictures of pages): read it like an image
            result.tests = samplesFromScan(path, useDocumentReader, &result.error);
            result.note = tr("This PDF has no text, so it was read with text recognition: check the tests.");
        }
        if (result.tests.isEmpty() && result.error.isEmpty())
            result.error = tr("No \"Sample Input\" / \"Sample Output\" blocks were found in the PDF.");
        return result;
    }

    static const QStringList imageExts = {"png", "jpg", "jpeg", "heic", "tif", "tiff", "bmp", "gif", "webp"};
    if (imageExts.contains(ext))
    {
        result.statementFile = path;
        result.tests = samplesFromScan(path, useDocumentReader, &result.error);
        if (!result.tests.isEmpty())
            result.note = tr("Read with text recognition: check the tests, especially dots and symbols.");
        else if (result.error.isEmpty())
            result.error = tr("No \"Sample Input\" / \"Sample Output\" blocks were found in the image.");
        return result;
    }

    // Plain text: a statement with samples
    result.statement = readText(path);
    result.tests = samplesFromText(result.statement);
    if (result.tests.isEmpty())
        result.error = tr("No \"Sample Input\" / \"Sample Output\" blocks were found in the file.");
    return result;
}
} // namespace Util
