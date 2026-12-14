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

// Other systems: reading PDFs and images needs macOS (PDFKit and Vision)

#include "Util/MacTextExtract.hpp"

namespace Util
{
bool extractPdfText(const QString & /*path*/, QString * /*fullText*/,
                    QList<QPair<QString, QString>> * /*columnSamples*/, QString *error)
{
    *error = QStringLiteral("Reading PDFs is only available on macOS.");
    return false;
}

bool extractImageText(const QString & /*path*/, QList<TextLine> * /*lines*/, QString *error)
{
    *error = QStringLiteral("Reading images is only available on macOS.");
    return false;
}
bool renderPdfPage(const QString & /*path*/, int /*page*/, int /*maxWidth*/, QByteArray * /*png*/, QString *error)
{
    *error = QStringLiteral("Reading PDFs is only available on macOS.");
    return false;
}

QString keychainGet(const QString & /*service*/, const QString & /*account*/)
{
    return QString();
}

bool keychainSet(const QString & /*service*/, const QString & /*account*/, const QString & /*secret*/)
{
    return false;
}

bool keychainRemove(const QString & /*service*/, const QString & /*account*/)
{
    return false;
}

PowerActivity::PowerActivity(const char * /*reason*/)
{
}

PowerActivity::~PowerActivity() = default;
} // namespace Util
