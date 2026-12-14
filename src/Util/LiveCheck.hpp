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

#ifndef UTIL_LIVECHECK_HPP
#define UTIL_LIVECHECK_HPP

#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

namespace Util
{
struct CompilerDiagnostic
{
    int line = 1;   // 1-based, in your file
    int column = 0; // 0-based
    bool error = true;
    QString message;
};

/**
 * Reads GCC / Clang messages for the file sourceName.
 * Errors inside headers are shown on the #include line of your file that leads to them.
 * Messages without a line (e.g. "g++-15: error: unrecognized command-line option") go to driverErrors.
 */
QList<CompilerDiagnostic> parseCompilerDiagnostics(const QString &output, const QString &sourceName,
                                                   QStringList *driverErrors = nullptr);

/**
 * The environment for running the compiler from the app. On macOS, apps opened from the Finder do not get the
 * Terminal's PATH and SDKROOT, so Homebrew GCC may not find the system headers: they are added here.
 */
QProcessEnvironment compilerEnvironment();
} // namespace Util

#endif // UTIL_LIVECHECK_HPP
