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

#include "Util/LiveCheck.hpp"
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>

namespace Util
{
QList<CompilerDiagnostic> parseCompilerDiagnostics(const QString &output, const QString &sourceName,
                                                   QStringList *driverErrors)
{
    static const QRegularExpression diagnostic(
        R"(^(.*?):(\d+):(?:(\d+):)?\s*(fatal error|error|warning|note):\s*(.*)$)");
    static const QRegularExpression includedFrom(
        R"(^(?:In file included from|\s+from)\s+(.*?):(\d+)(?::\d+)?[:,]?\s*$)");
    static const QRegularExpression driver(R"(^([^\s:]+):\s*(fatal error|error):\s*(.*)$)");

    QList<CompilerDiagnostic> result;
    int includeLine = 0; // the line of your file that includes the header the next message is about
    bool lastWasOurs = false;
    for (const QString &raw : output.split('\n'))
    {
        const QString line = QString(raw).remove('\r');
        if (line.trimmed().isEmpty())
            continue;

        const auto inc = includedFrom.match(line);
        if (inc.hasMatch())
        {
            if (inc.captured(1).endsWith(sourceName))
                includeLine = inc.captured(2).toInt();
            continue;
        }

        const auto d = diagnostic.match(line);
        if (d.hasMatch())
        {
            const QString kind = d.captured(4);
            const bool ours = d.captured(1).endsWith(sourceName);
            if (kind == "note")
            {
                // Extra information for the message before it ("candidate: ...", "declared here")
                if (lastWasOurs && !result.isEmpty() && result.last().message.count('\n') < 2)
                    result.last().message += "\n" + d.captured(5);
                continue;
            }
            CompilerDiagnostic item;
            item.error = kind != "warning";
            if (ours)
            {
                item.line = d.captured(2).toInt();
                item.column = std::max(0, d.captured(3).toInt() - 1);
                item.message = d.captured(5);
            }
            else if (includeLine > 0)
            {
                item.line = includeLine;
                item.column = 0;
                item.message =
                    QString("%1 (in %2:%3)").arg(d.captured(5), QFileInfo(d.captured(1)).fileName(), d.captured(2));
            }
            else
            {
                // A header we cannot place: show it on the first line
                item.line = 1;
                item.message = QString("%1 (in %2)").arg(d.captured(5), QFileInfo(d.captured(1)).fileName());
            }
            lastWasOurs = true;
            result.push_back(item);
            includeLine = 0;
            continue;
        }

        lastWasOurs = false;
        const auto drv = driver.match(line);
        if (drv.hasMatch() && driverErrors != nullptr)
            driverErrors->push_back(line.trimmed());
    }
    return result;
}

QProcessEnvironment compilerEnvironment()
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
#ifdef Q_OS_MACOS
    // Homebrew tools
    QStringList path = env.value("PATH").split(':', Qt::SkipEmptyParts);
    for (const QString &dir : {QString("/usr/local/bin"), QString("/opt/homebrew/bin")})
    {
        if (!path.contains(dir) && QFileInfo(dir).isDir())
            path.prepend(dir);
    }
    env.insert("PATH", path.join(':'));
    // The macOS SDK (system headers) for Homebrew GCC
    if (!env.contains("SDKROOT"))
    {
        static QString sdk;
        static bool looked = false;
        if (!looked)
        {
            looked = true;
            QProcess xcrun;
            xcrun.start("/usr/bin/xcrun", {"--show-sdk-path"});
            if (xcrun.waitForFinished(5000) && xcrun.exitCode() == 0)
                sdk = QString::fromLocal8Bit(xcrun.readAllStandardOutput()).trimmed();
            if (sdk.isEmpty() && QFileInfo::exists("/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk"))
                sdk = "/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk";
        }
        if (!sdk.isEmpty())
            env.insert("SDKROOT", sdk);
    }
#endif
    return env;
}
} // namespace Util
