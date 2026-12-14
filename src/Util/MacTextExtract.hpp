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

#ifndef UTIL_MACTEXTEXTRACT_HPP
#define UTIL_MACTEXTEXTRACT_HPP

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>

namespace Util
{
// A line of recognised text with its box, in page coordinates scaled to 0..1, y growing downwards
struct TextLine
{
    QString text;
    double left = 0;
    double top = 0;
    double right = 0;
    double bottom = 0;
};

/**
 * Reads a PDF with macOS PDFKit.
 * fullText: the text of every page, in reading order.
 * columnSamples: raw (left, right) column texts found under side-by-side headers such as
 * "Sample Input | Sample Output" or "standard input | standard output".
 * Returns false (with error) when the file cannot be read or this is not macOS.
 */
bool extractPdfText(const QString &path, QString *fullText, QList<QPair<QString, QString>> *columnSamples,
                    QString *error);

/**
 * Recognises the text in an image (PNG, JPG...) with the macOS Vision framework.
 */
bool extractImageText(const QString &path, QList<TextLine> *lines, QString *error);

/**
 * Renders one page (0-based) of a PDF as a PNG, at most maxWidth pixels wide (for sending a statement picture).
 */
bool renderPdfPage(const QString &path, int page, int maxWidth, QByteArray *png, QString *error);

// A secret kept in the macOS Keychain (login keychain, this Mac only). Empty / false on other systems.
QString keychainGet(const QString &service, const QString &account);
bool keychainSet(const QString &service, const QString &account, const QString &secret);
bool keychainRemove(const QString &service, const QString &account);

/**
 * While an object of this class exists, macOS keeps CP Editor at full speed even in the background
 * (no App Nap). Created only while compiling or running tests, so macOS can save battery the rest of the time.
 * Does nothing on other systems.
 */
class PowerActivity
{
  public:
    explicit PowerActivity(const char *reason);
    ~PowerActivity();
    PowerActivity(const PowerActivity &) = delete;
    PowerActivity &operator=(const PowerActivity &) = delete;
    PowerActivity(PowerActivity &&) = delete;
    PowerActivity &operator=(PowerActivity &&) = delete;

  private:
    void *token = nullptr;
};
} // namespace Util

#endif // UTIL_MACTEXTEXTRACT_HPP
