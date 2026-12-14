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

#ifndef UTIL_TESTGENERATOR_HPP
#define UTIL_TESTGENERATOR_HPP

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace Util
{
enum class ValueKind
{
    Int,
    Str
};

// One part of a test case's input, worked out from the sample tests
struct FormatStep
{
    enum Type
    {
        Scalars, // a few values on one line: "n m", "s"
        Vec,     // an array whose length is a variable read before: "a_1 ... a_n"
        Grid,    // rows of characters: n lines of m characters
        Rows     // lines of several numbers: m lines "u v"
    } type = Scalars;

    QStringList names;      // Scalars
    QList<ValueKind> kinds; // Scalars
    QString name;           // Vec, Grid, Rows
    QString size;           // Vec: length variable; Grid, Rows: row count variable
    ValueKind elem = ValueKind::Int;
    bool perLine = false; // Vec: one value per line
    int width = 0;        // Rows: values per line; Grid: fixed row length (0 = widthVar)
    QString widthVar;     // Rows (matrix) / Grid: row length variable
};

struct InputFormat
{
    bool multi = false; // the first line is the number of test cases
    QList<FormatStep> steps;

    bool isValid() const
    {
        return !steps.isEmpty();
    }
    QStringList sizeVariables() const; // scalar variables used as lengths or row counts
    QStringList scalarInts() const;    // all integer scalar variables, in reading order
    QString describe() const;          // "t test cases; each: n, array a[n]"
};

// Works out the input format from the sample inputs. Invalid when the samples are unclear.
InputFormat inferFormat(const QStringList &sampleInputs);

// A range written as expressions: "1", "2e5", "10^9", "2*10^5", "n", "n-1"
struct Range
{
    QString lo;
    QString hi;
};

struct Constraints
{
    Range tests{"1", "10"};          // number of test cases (multi)
    QMap<QString, Range> values;     // integer scalars, and array / rows element ranges (by step name)
    QMap<QString, Range> lengths;    // string scalars, word arrays, fixed-width grids
    QMap<QString, QString> alphabet; // strings and grids: "a-z", "01", ".#"
    QString sumVariable;             // multi: sum of this size variable over all test cases ...
    QString sumLimit;                // ... is at most this
};

// Whether an input can be read with this format (to check inputs made by an AI generator)
bool inputMatchesFormat(const InputFormat &format, const QString &input);

// Reasonable defaults from the samples (sizes up to 2e5, values up to 1e9, alphabets seen in the samples)
Constraints guessConstraints(const InputFormat &format, const QStringList &sampleInputs);

enum class Shape
{
    Smallest,
    Largest,
    AllEqual,
    Sorted,
    ReverseSorted,
    ManyTiny,
    Random
};

QString shapeName(Shape shape);

/**
 * One test input. mainSize >= 0 forces the first size variable to that value and uses a single test case
 * (for measuring complexity). Returns an empty string and sets error when a range cannot be evaluated.
 */
QString generateInput(const InputFormat &format, const Constraints &constraints, Shape shape, quint64 seed,
                      QString *error, qint64 mainSize = -1);

// "2e5" -> 200000, "10^9", "2*10^5", "n-1" (with vars) ... ok=false when it cannot be read
qint64 evaluate(const QString &expression, const QMap<QString, qint64> &vars, bool *ok);
} // namespace Util

#endif // UTIL_TESTGENERATOR_HPP
