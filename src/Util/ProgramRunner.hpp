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

#ifndef UTIL_PROGRAMRUNNER_HPP
#define UTIL_PROGRAMRUNNER_HPP

#include <QByteArray>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <functional>

namespace Util
{
/**
 * The C++ compiler to use: the program of your compile command when it can be found, otherwise Homebrew's
 * newest g++-NN (/opt/homebrew/bin, /usr/local/bin). preferred (e.g. a path you picked) wins when it exists.
 * Empty when nothing was found.
 */
QString resolveCompiler(const QString &program, const QString &preferred = QString());

struct RunResult
{
    bool started = false;
    bool finished = false; // exited by itself (not killed)
    bool timedOut = false;
    bool cancelled = false;
    int exitCode = -1;
    QByteArray output;
    QByteArray errors;
    double seconds = 0;     // CPU time (user + system) when measured, otherwise wall time
    double wallSeconds = 0; // wall time, measured precisely by CP Editor
    double megabytes = 0;   // peak memory when measured
};

struct RunOptions
{
    QStringList arguments;
    QString inputFile; // fed to standard input (preferred for large inputs)
    QByteArray input;  // used when inputFile is empty
    int timeoutMs = 10000;
    bool measure = false;            // time and peak memory through /usr/bin/time -l (macOS)
    bool sandbox = false;            // macOS sandbox: no network, no writing outside workDir, no reading /Users
    QString workDir;                 // working directory (and the only writable place in the sandbox)
    QProcessEnvironment environment; // empty: CP Editor's own
    std::function<bool()> cancelled; // polled while waiting; return true to stop
};

RunResult runProgram(const QString &program, const RunOptions &options);

/**
 * Compiles source (a file) to binary with the given compile command (as in Preferences, without file names).
 * Adds -O2. Returns false with the compiler's messages in errors.
 */
bool compileCpp(const QString &compileCommand, const QString &preferredCompiler, const QString &source,
                const QString &binary, QString *errors, const std::function<bool()> &cancelled = {});

// Output comparison that ignores trailing spaces and blank lines at the end
bool sameOutput(const QString &a, const QString &b);
// The environment for the compiler: Homebrew in PATH and SDKROOT for the macOS headers
QProcessEnvironment compilerEnvironment();
} // namespace Util

#endif // UTIL_PROGRAMRUNNER_HPP
