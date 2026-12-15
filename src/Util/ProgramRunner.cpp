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

#include "Util/ProgramRunner.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>

namespace Util
{
namespace
{
// The newest Homebrew g++-NN, or empty
QString newestHomebrewGcc()
{
    QString best;
    int bestVersion = -1;
    static const QRegularExpression versioned(R"(^g\+\+-(\d+)$)");
    for (const auto &dir : {QString("/opt/homebrew/bin"), QString("/usr/local/bin")})
    {
        for (const auto &entry : QDir(dir).entryList(QDir::Files | QDir::Executable | QDir::System))
        {
            const auto m = versioned.match(entry);
            if (m.hasMatch() && m.captured(1).toInt() > bestVersion)
            {
                bestVersion = m.captured(1).toInt();
                best = QDir(dir).filePath(entry);
            }
        }
    }
    return best;
}
} // namespace

QString resolveCompiler(const QString &program, const QString &preferred)
{
    if (!preferred.isEmpty() && QFileInfo(preferred).isExecutable())
        return preferred;
    if (QFileInfo(program).isAbsolute() && QFileInfo(program).isExecutable())
        return program;

    QString found;
    if (!program.isEmpty())
    {
        found = QStandardPaths::findExecutable(program);
        if (found.isEmpty()) // Mac apps do not see Homebrew's PATH
            found = QStandardPaths::findExecutable(program, {"/opt/homebrew/bin", "/usr/local/bin"});
    }
    // On macOS "g++", "c++" and "gcc" are Apple clang, which has no <bits/stdc++.h>: prefer Homebrew GCC
    static const QStringList generic = {"g++", "c++", "gcc", "cc"};
    if (!found.isEmpty() && !generic.contains(program))
        return found;
    const QString brew = newestHomebrewGcc();
    return brew.isEmpty() ? found : brew;
}

namespace
{
QString sandboxProfile(const QString &workDir)
{
    const QString dir = QFileInfo(workDir).canonicalFilePath();
    return QString(R"((version 1)
(allow default)
(deny network*)
(deny file-write*)
(allow file-write* (subpath "%1") (literal "/dev/null") (literal "/dev/zero") (regex #"^/dev/tty"))
(deny file-read* (subpath "/Users"))
(allow file-read* (subpath "%1"))
)")
        .arg(dir);
}
} // namespace

RunResult runProgram(const QString &program, const RunOptions &options)
{
    RunResult result;
    QString executable = program;
    QStringList arguments = options.arguments;

#ifdef Q_OS_MACOS
    if (options.sandbox && QFileInfo::exists("/usr/bin/sandbox-exec") && !options.workDir.isEmpty())
    {
        arguments.prepend(executable);
        arguments.prepend(sandboxProfile(options.workDir));
        arguments.prepend("-p");
        executable = "/usr/bin/sandbox-exec";
    }
    if (options.measure && QFileInfo::exists("/usr/bin/time"))
    {
        arguments.prepend(executable);
        arguments.prepend("-l");
        executable = "/usr/bin/time";
    }
#endif

    QProcess process;
    if (!options.environment.isEmpty())
        process.setProcessEnvironment(options.environment);
    if (!options.workDir.isEmpty())
        process.setWorkingDirectory(options.workDir);
    if (!options.inputFile.isEmpty())
        process.setStandardInputFile(options.inputFile);

    QElapsedTimer timer;
    timer.start();
    process.start(executable, arguments);
    if (!process.waitForStarted(5000))
        return result;
    result.started = true;

    if (options.inputFile.isEmpty())
    {
        process.write(options.input);
        process.closeWriteChannel();
    }

    QByteArray out;
    QByteArray err;
    while (process.state() != QProcess::NotRunning)
    {
        process.waitForFinished(30);
        out += process.readAllStandardOutput();
        err += process.readAllStandardError();
        QCoreApplication::processEvents(); // keep the window responsive and let Stop be clicked
        if (options.cancelled && options.cancelled())
        {
            result.cancelled = true;
            process.kill();
            process.waitForFinished(2000);
            return result;
        }
        if (timer.elapsed() > options.timeoutMs)
        {
            result.timedOut = true;
            process.kill();
            process.waitForFinished(2000);
            result.seconds = result.wallSeconds = timer.elapsed() / 1000.0;
            return result;
        }
        if (out.size() > 256 * 1024 * 1024) // output limit
        {
            process.kill();
            process.waitForFinished(2000);
            break;
        }
    }
    result.wallSeconds = static_cast<double>(timer.nsecsElapsed()) / 1e9;
    out += process.readAllStandardOutput();
    err += process.readAllStandardError();

    result.finished = process.exitStatus() == QProcess::NormalExit;
    result.exitCode = process.exitCode();
    result.output = out;
    result.seconds = result.wallSeconds;

    if (options.measure)
    {
        // /usr/bin/time -l appends: "  0.12 real  0.10 user  0.01 sys" and "  12345678  maximum resident set size"
        static const QRegularExpression times(R"(([\d.]+)\s+real\s+([\d.]+)\s+user\s+([\d.]+)\s+sys)");
        static const QRegularExpression rss(R"((\d+)\s+maximum resident set size)");
        const QString text = QString::fromLocal8Bit(err);
        const auto tm = times.match(text);
        if (tm.hasMatch())
        {
            result.seconds = tm.captured(2).toDouble() + tm.captured(3).toDouble();
            err.truncate(text.left(tm.capturedStart()).toLocal8Bit().size());
        }
        const auto rm = rss.match(text);
        if (rm.hasMatch())
            result.megabytes = rm.captured(1).toDouble() / (1024.0 * 1024.0); // bytes on macOS
    }
    result.errors = err;
    return result;
}

bool compileCpp(const QString &compileCommand, const QString &preferredCompiler, const QString &source,
                const QString &binary, QString *errors, const std::function<bool()> &cancelled)
{
    QStringList args = QProcess::splitCommand(compileCommand);
    const QString program = args.isEmpty() ? QString("g++") : args.takeFirst();
    const QString compiler = resolveCompiler(program, preferredCompiler);
    if (compiler.isEmpty())
    {
        if (errors != nullptr)
            *errors = QCoreApplication::translate("Util::ProgramRunner",
                                                  "No C++ compiler was found. Set it in Preferences > Extensions > "
                                                  "Live Error Checking > Compiler.");
        return false;
    }
    // Faster programs for measuring and generating; keep your own flags too
    args << "-O2" << source << "-o" << binary;

    RunOptions options;
    options.arguments = args;
    options.timeoutMs = 120000;
    options.cancelled = cancelled;
    options.workDir = QFileInfo(binary).absolutePath();
    options.environment = compilerEnvironment();
    const RunResult r = runProgram(compiler, options);
    if (!r.started || r.cancelled || r.timedOut || r.exitCode != 0 || !QFileInfo::exists(binary))
    {
        if (errors != nullptr)
            *errors = r.started ? QString::fromLocal8Bit(r.errors) : QString("Could not start %1").arg(compiler);
        return false;
    }
    return true;
}

bool sameOutput(const QString &a, const QString &b)
{
    auto normalize = [](const QString &text) {
        QStringList lines = QString(text).replace("\r\n", "\n").split('\n');
        for (auto &line : lines)
        {
            while (line.endsWith(' ') || line.endsWith('\t') || line.endsWith('\r'))
                line.chop(1);
        }
        while (!lines.isEmpty() && lines.last().isEmpty())
            lines.removeLast();
        return lines;
    };
    return normalize(a) == normalize(b);
}

// PATH with Homebrew and the macOS SDK, so Homebrew GCC finds the system headers when CP Editor is opened from Finder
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
