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

#include "Util/TestGenerator.hpp"
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <climits>
#include <cmath>
#include <functional>
#include <random>

namespace Util
{
namespace
{
const QRegularExpression &intRe()
{
    static const QRegularExpression re(R"(^-?\d+$)");
    return re;
}

bool isInt(const QString &token)
{
    return intRe().match(token).hasMatch();
}

QList<QStringList> splitLines(const QString &input)
{
    QList<QStringList> lines;
    for (const auto &line : QString(input).replace('\r', "").split('\n'))
    {
        const QString t = line.trimmed();
        if (!t.isEmpty())
            lines.push_back(t.split(QRegularExpression(R"(\s+)")));
    }
    return lines;
}

QStringList tokens(const QString &input)
{
    return input.split(QRegularExpression(R"(\s+)"), Qt::SkipEmptyParts);
}

class Names
{
  public:
    QString take(const QStringList &pool)
    {
        for (const auto &name : pool)
        {
            if (!used.contains(name))
            {
                used.insert(name);
                return name;
            }
        }
        int i = 1;
        while (used.contains(QString("v%1").arg(i)))
            ++i;
        used.insert(QString("v%1").arg(i));
        return QString("v%1").arg(i);
    }

  private:
    QSet<QString> used{"t", "x", "row", "i", "j"};
};

const QStringList scalarPool{"n", "m", "k", "q", "a", "b", "c", "d", "l", "r", "p", "y", "z", "w", "h"};
const QStringList arrayPool{"a", "b", "c", "p", "h", "w", "arr", "brr"};
const QStringList stringPool{"s", "u", "str", "s2", "s3"};

// Infers the steps of one test case (a block of lines). Returns false when unsure.
bool inferBlock(const QList<QStringList> &lines, QList<FormatStep> *steps)
{
    Names names;
    QList<QPair<QString, qint64>> vars;
    auto varWithValue = [&vars](qint64 value) -> QString {
        for (int i = vars.size() - 1; i >= 0; --i)
        {
            if (vars[i].second == value)
                return vars[i].first;
        }
        return QString();
    };

    int i = 0;
    while (i < lines.size())
    {
        const QStringList &tk = lines[i];
        const bool allInt = std::all_of(tk.begin(), tk.end(), isInt);
        const bool noInt = std::none_of(tk.begin(), tk.end(), isInt);

        int run = 1;
        while (i + run < lines.size() && lines[i + run].size() == tk.size() &&
               std::all_of(lines[i + run].begin(), lines[i + run].end(), isInt) == allInt &&
               std::none_of(lines[i + run].begin(), lines[i + run].end(), isInt) == noInt)
            ++run;

        // Several lines whose count was read before: grid, matrix, edges, one value per line
        const QString runVar = run >= 2 ? varWithValue(run) : QString();
        if (!runVar.isEmpty() && (allInt || (noInt && tk.size() == 1)))
        {
            FormatStep step;
            step.size = runVar;
            if (noInt)
            {
                step.type = FormatStep::Grid;
                step.name = names.take({"g", "grid", "a"});
                const QString widthVar = varWithValue(tk[0].size());
                if (!widthVar.isEmpty() && widthVar != runVar)
                    step.widthVar = widthVar;
                else
                    step.width = static_cast<int>(tk[0].size());
            }
            else if (tk.size() == 1)
            {
                step.type = FormatStep::Vec;
                step.name = names.take(arrayPool);
                step.perLine = true;
            }
            else
            {
                step.type = FormatStep::Rows;
                const QString widthVar = varWithValue(tk.size());
                const bool matrix = !widthVar.isEmpty() && widthVar != runVar;
                step.name = names.take(matrix ? QStringList{"a", "grid", "mat"} : QStringList{"e", "edges", "qs"});
                step.width = static_cast<int>(tk.size());
                if (matrix)
                    step.widthVar = widthVar;
            }
            steps->push_back(step);
            i += run;
            continue;
        }

        // One line whose length was read before: an array
        const QString lenVar = tk.size() >= 2 ? varWithValue(tk.size()) : QString();
        if (!lenVar.isEmpty() && (allInt || noInt))
        {
            FormatStep step;
            step.type = FormatStep::Vec;
            step.name = names.take(allInt ? arrayPool : QStringList{"words", "v"});
            step.size = lenVar;
            step.elem = allInt ? ValueKind::Int : ValueKind::Str;
            steps->push_back(step);
            ++i;
            continue;
        }

        // A few values: scalars
        if (tk.size() <= 4)
        {
            FormatStep step;
            step.type = FormatStep::Scalars;
            for (const auto &t : tk)
            {
                const bool integer = isInt(t);
                const QString name = names.take(integer ? scalarPool : stringPool);
                step.names.push_back(name);
                step.kinds.push_back(integer ? ValueKind::Int : ValueKind::Str);
                if (integer)
                    vars.push_back({name, t.toLongLong()});
            }
            steps->push_back(step);
            ++i;
            continue;
        }
        return false;
    }
    return !steps->isEmpty();
}

// Reads the tokens of one test case with the steps; records variable values. Returns -1 when they do not fit.
int simulate(const QList<FormatStep> &steps, const QStringList &tk, int pos, QMap<QString, qint64> *values = nullptr,
             QMap<QString, QStringList> *data = nullptr)
{
    QMap<QString, qint64> local;
    auto &vals = values != nullptr ? *values : local;
    auto take = [&](qint64 count, ValueKind kind, const QString &name) -> bool {
        if (count < 0 || count > 2000000 || pos + count > tk.size())
            return false;
        for (qint64 k = 0; k < count; ++k)
        {
            if (kind == ValueKind::Int && !isInt(tk[pos + static_cast<int>(k)]))
                return false;
            if (data != nullptr)
                (*data)[name].push_back(tk[pos + static_cast<int>(k)]);
        }
        pos += static_cast<int>(count);
        return true;
    };

    for (const auto &step : steps)
    {
        switch (step.type)
        {
        case FormatStep::Scalars:
            for (int k = 0; k < step.names.size(); ++k)
            {
                if (pos >= tk.size() || (step.kinds[k] == ValueKind::Int && !isInt(tk[pos])))
                    return -1;
                if (step.kinds[k] == ValueKind::Int)
                    vals[step.names[k]] = tk[pos].toLongLong();
                if (data != nullptr)
                    (*data)[step.names[k]].push_back(tk[pos]);
                ++pos;
            }
            break;
        case FormatStep::Vec:
            if (!take(vals.value(step.size, -1), step.elem, step.name))
                return -1;
            break;
        case FormatStep::Grid:
            if (!take(vals.value(step.size, -1), ValueKind::Str, step.name))
                return -1;
            break;
        case FormatStep::Rows: {
            const qint64 rows = vals.value(step.size, -1);
            const qint64 width = step.widthVar.isEmpty() ? step.width : vals.value(step.widthVar, -1);
            if (rows < 0 || width < 0 || !take(rows * width, ValueKind::Int, step.name))
                return -1;
            break;
        }
        }
    }
    return pos;
}

bool fits(const InputFormat &format, const QString &input)
{
    const QStringList tk = tokens(input);
    if (tk.isEmpty())
        return false;
    int pos = 0;
    qint64 count = 1;
    if (format.multi)
    {
        if (!isInt(tk[0]))
            return false;
        count = tk[0].toLongLong();
        pos = 1;
        if (count < 1 || count > 100000)
            return false;
    }
    for (qint64 c = 0; c < count; ++c)
    {
        pos = simulate(format.steps, tk, pos);
        if (pos < 0)
            return false;
    }
    return pos == tk.size();
}

bool firstUsedAsSize(const QList<FormatStep> &steps)
{
    if (steps.isEmpty() || steps[0].type != FormatStep::Scalars || steps[0].kinds.value(0) != ValueKind::Int)
        return false;
    const QString name = steps[0].names[0];
    return std::any_of(steps.begin(), steps.end(), [&name](const FormatStep &s) {
        return (s.type == FormatStep::Vec && s.size == name && !s.perLine) ||
               (s.type == FormatStep::Rows && (s.size == name || s.widthVar == name));
    });
}
} // namespace

bool inputMatchesFormat(const InputFormat &format, const QString &input)
{
    return format.isValid() && fits(format, input);
}

QStringList InputFormat::sizeVariables() const
{
    QStringList result;
    for (const auto &step : steps)
    {
        if (step.type != FormatStep::Scalars)
        {
            if (!step.size.isEmpty() && !result.contains(step.size))
                result.push_back(step.size);
            if (!step.widthVar.isEmpty() && !result.contains(step.widthVar))
                result.push_back(step.widthVar);
        }
    }
    // Keep the reading order
    QStringList ordered;
    for (const auto &name : scalarInts())
    {
        if (result.contains(name))
            ordered.push_back(name);
    }
    return ordered;
}

QStringList InputFormat::scalarInts() const
{
    QStringList result;
    for (const auto &step : steps)
    {
        if (step.type == FormatStep::Scalars)
        {
            for (int k = 0; k < step.names.size(); ++k)
            {
                if (step.kinds[k] == ValueKind::Int)
                    result.push_back(step.names[k]);
            }
        }
    }
    return result;
}

QString InputFormat::describe() const
{
    QStringList parts;
    for (const auto &step : steps)
    {
        switch (step.type)
        {
        case FormatStep::Scalars: {
            QStringList items;
            for (int k = 0; k < step.names.size(); ++k)
                items << (step.kinds[k] == ValueKind::Int ? step.names[k] : step.names[k] + " (string)");
            parts << items.join(", ");
            break;
        }
        case FormatStep::Vec:
            parts
                << QString("%1array %2[%3]").arg(step.elem == ValueKind::Str ? "word " : "").arg(step.name, step.size);
            break;
        case FormatStep::Grid:
            parts << QString("grid %1 (%2 rows)").arg(step.name, step.size);
            break;
        case FormatStep::Rows:
            parts << (step.widthVar.isEmpty()
                          ? QString("%1 lines of %2 numbers (%3)").arg(step.size).arg(step.width).arg(step.name)
                          : QString("matrix %1[%2][%3]").arg(step.name, step.size, step.widthVar));
            break;
        }
    }
    return (multi ? QString("t test cases; each: ") : QString()) + parts.join(" · ");
}

InputFormat inferFormat(const QStringList &sampleInputs)
{
    QStringList samples;
    for (const auto &s : sampleInputs)
    {
        if (!s.trimmed().isEmpty())
            samples.push_back(s);
    }
    if (samples.isEmpty())
        return {};

    const auto lines = splitLines(samples[0]);
    QList<InputFormat> candidates;

    InputFormat single;
    const bool singleOk = inferBlock(lines, &single.steps);

    QList<InputFormat> multis;
    if (lines.size() > 1 && lines[0].size() == 1 && isInt(lines[0][0]))
    {
        const QList<QStringList> rest = lines.mid(1);
        for (int k = 1; k <= rest.size(); ++k)
        {
            InputFormat multi;
            multi.multi = true;
            if (inferBlock(rest.mid(0, k), &multi.steps) && fits(multi, samples[0]))
            {
                multis.push_back(multi);
                break;
            }
        }
    }

    if (singleOk && fits(single, samples[0]) && firstUsedAsSize(single.steps))
        candidates << single << multis;
    else
    {
        candidates << multis;
        if (singleOk && fits(single, samples[0]))
            candidates << single;
    }

    for (const auto &candidate : candidates)
    {
        if (std::all_of(samples.begin(), samples.end(), [&candidate](const QString &s) { return fits(candidate, s); }))
            return candidate;
    }
    return {};
}

// ---------------------------------------------------------------------------------------------------------------
// Expressions

qint64 evaluate(const QString &expression, const QMap<QString, qint64> &vars, bool *ok)
{
    QString e = expression;
    e.replace(QChar(0x00B7), '*').replace(QChar(0x00D7), '*').replace(' ', "").replace("**", "^");
    int pos = 0;
    bool good = true;

    std::function<double()> parseSum;
    auto parseAtom = [&]() -> double {
        if (pos < e.size() && e[pos] == '(')
        {
            ++pos;
            const double v = parseSum();
            if (pos < e.size() && e[pos] == ')')
                ++pos;
            else
                good = false;
            return v;
        }
        if (pos < e.size() && (e[pos].isDigit() || e[pos] == '.'))
        {
            int start = pos;
            while (pos < e.size() && (e[pos].isDigit() || e[pos] == '.'))
                ++pos;
            if (pos < e.size() && (e[pos] == 'e' || e[pos] == 'E') && pos + 1 < e.size() &&
                (e[pos + 1].isDigit() || e[pos + 1] == '+' || e[pos + 1] == '-'))
            {
                ++pos;
                if (e[pos] == '+' || e[pos] == '-')
                    ++pos;
                while (pos < e.size() && e[pos].isDigit())
                    ++pos;
            }
            return e.mid(start, pos - start).toDouble();
        }
        if (pos < e.size() && (e[pos].isLetter() || e[pos] == '_'))
        {
            int start = pos;
            while (pos < e.size() && (e[pos].isLetterOrNumber() || e[pos] == '_'))
                ++pos;
            const QString name = e.mid(start, pos - start);
            if (!vars.contains(name))
            {
                good = false;
                return 0;
            }
            return static_cast<double>(vars.value(name));
        }
        good = false;
        return 0;
    };
    auto parsePower = [&]() -> double {
        double base = parseAtom();
        if (pos < e.size() && e[pos] == '^')
        {
            ++pos;
            const double exponent = parseAtom();
            base = std::pow(base, exponent);
        }
        return base;
    };
    auto parseUnary = [&]() -> double {
        if (pos < e.size() && e[pos] == '-')
        {
            ++pos;
            return -parsePower();
        }
        if (pos < e.size() && e[pos] == '+')
            ++pos;
        return parsePower();
    };
    auto parseProduct = [&]() -> double {
        double v = parseUnary();
        while (pos < e.size() && (e[pos] == '*' || e[pos] == '/'))
        {
            const QChar op = e[pos++];
            const double r = parseUnary();
            if (op == '*')
                v *= r;
            else if (r != 0)
                v = std::floor(v / r);
            else
                good = false;
        }
        return v;
    };
    parseSum = [&]() -> double {
        double v = parseProduct();
        while (pos < e.size() && (e[pos] == '+' || e[pos] == '-'))
        {
            const QChar op = e[pos++];
            const double r = parseProduct();
            v = op == '+' ? v + r : v - r;
        }
        return v;
    };

    const double value = e.isEmpty() ? 0 : parseSum();
    good = good && !e.isEmpty() && pos == e.size() && std::isfinite(value) && std::fabs(value) < 9.2e18;
    if (ok != nullptr)
        *ok = good;
    return good ? static_cast<qint64>(std::llround(value)) : 0;
}

// ---------------------------------------------------------------------------------------------------------------
// Constraints

namespace
{
QString alphabetOf(const QStringList &strings)
{
    QSet<QChar> chars;
    for (const auto &s : strings)
    {
        for (const auto &c : s)
            chars.insert(c);
    }
    if (chars.isEmpty())
        return "a-z";
    bool lower = true;
    bool upper = true;
    bool digit = true;
    for (const auto &c : chars)
    {
        lower = lower && c >= 'a' && c <= 'z';
        upper = upper && c >= 'A' && c <= 'Z';
        digit = digit && c.isDigit();
    }
    if (lower)
        return chars.size() <= 2 ? QString(chars.values().first()) + QString(chars.values().last()) : "a-z";
    if (upper)
        return "A-Z";
    if (digit)
        return chars.size() <= 2 ? "01" : "0-9";
    QList<QChar> list = chars.values();
    std::sort(list.begin(), list.end());
    QString result;
    for (const auto &c : list)
        result += c;
    return result;
}

QString expandAlphabet(const QString &alphabet)
{
    QString result;
    for (int i = 0; i < alphabet.size(); ++i)
    {
        if (i + 2 < alphabet.size() && alphabet[i + 1] == '-')
        {
            for (ushort c = alphabet[i].unicode(); c <= alphabet[i + 2].unicode(); ++c)
                result += QChar(c);
            i += 2;
        }
        else
        {
            result += alphabet[i];
        }
    }
    return result.isEmpty() ? QString("abcdefghijklmnopqrstuvwxyz") : result;
}
} // namespace

Constraints guessConstraints(const InputFormat &format, const QStringList &sampleInputs)
{
    Constraints c;
    if (!format.isValid())
        return c;

    // Collect every value of every variable over all samples
    QMap<QString, QStringList> data;
    QList<QMap<QString, qint64>> blockValues;
    for (const auto &input : sampleInputs)
    {
        const QStringList tk = tokens(input);
        int pos = 0;
        qint64 count = 1;
        if (format.multi && !tk.isEmpty())
        {
            count = tk[0].toLongLong();
            pos = 1;
        }
        for (qint64 k = 0; k < count && pos >= 0; ++k)
        {
            QMap<QString, qint64> values;
            pos = simulate(format.steps, tk, pos, &values, &data);
            blockValues.push_back(values);
        }
    }

    QStringList sizes = format.sizeVariables();
    auto minMax = [&data](const QString &name, qint64 *lo, qint64 *hi) {
        *lo = LLONG_MAX;
        *hi = LLONG_MIN;
        for (const auto &v : data.value(name))
        {
            const qint64 x = v.toLongLong();
            *lo = std::min(*lo, x);
            *hi = std::max(*hi, x);
        }
        return *lo <= *hi;
    };
    auto valueRange = [](qint64 lo) -> Range {
        if (lo < 0)
            return {"-1e9", "1e9"};
        return {lo == 0 ? "0" : "1", "1e9"};
    };
    // Every value of `name` is at most the value of size variable `sizeVar` in the same test case
    auto boundedBy = [&](const QString &name, const QString &sizeVar) -> bool {
        if (sizeVar.isEmpty())
            return false;
        qint64 lo = 0;
        qint64 hi = 0;
        if (!minMax(name, &lo, &hi) || lo < 0)
            return false;
        qint64 largestSize = 0;
        for (const auto &values : blockValues)
            largestSize = std::max(largestSize, values.value(sizeVar, 0));
        return hi <= largestSize;
    };

    // Values of edge / query lines usually index 1..n, where n is read first: that n is a size too
    QMap<QString, QString> rowBound;
    for (const auto &step : format.steps)
    {
        if (step.type != FormatStep::Rows || !step.widthVar.isEmpty())
            continue;
        for (const auto &name : format.scalarInts())
        {
            if (name != step.size && boundedBy(step.name, name))
            {
                rowBound[step.name] = name;
                if (!sizes.contains(name))
                    sizes.push_back(name);
                break;
            }
        }
    }

    for (const auto &step : format.steps)
    {
        switch (step.type)
        {
        case FormatStep::Scalars:
            for (int k = 0; k < step.names.size(); ++k)
            {
                const QString &name = step.names[k];
                if (step.kinds[k] == ValueKind::Str)
                {
                    c.lengths[name] = {"1", "2e5"};
                    c.alphabet[name] = alphabetOf(data.value(name));
                    continue;
                }
                qint64 lo = 0;
                qint64 hi = 0;
                minMax(name, &lo, &hi);
                if (sizes.contains(name))
                    c.values[name] = {lo <= 0 ? "1" : "1", "2e5"};
                else if (!sizes.isEmpty() && name != sizes.first() && boundedBy(name, sizes.first()))
                    c.values[name] = {lo == 0 ? "0" : "1", sizes.first()};
                else
                    c.values[name] = valueRange(lo);
            }
            break;
        case FormatStep::Vec:
            if (step.elem == ValueKind::Str)
            {
                c.lengths[step.name] = {"1", "10"};
                c.alphabet[step.name] = alphabetOf(data.value(step.name));
            }
            else
            {
                qint64 lo = 0;
                qint64 hi = 0;
                minMax(step.name, &lo, &hi);
                c.values[step.name] =
                    boundedBy(step.name, step.size) ? Range{lo == 0 ? "0" : "1", step.size} : valueRange(lo);
            }
            break;
        case FormatStep::Grid:
            c.alphabet[step.name] = alphabetOf(data.value(step.name));
            if (step.widthVar.isEmpty())
                c.lengths[step.name] = {QString::number(step.width), QString::number(step.width)};
            break;
        case FormatStep::Rows: {
            qint64 lo = 0;
            qint64 hi = 0;
            minMax(step.name, &lo, &hi);
            const QString bound = rowBound.value(step.name);
            c.values[step.name] = bound.isEmpty() ? valueRange(lo) : Range{lo == 0 ? "0" : "1", bound};
            break;
        }
        }
    }

    // Sizes of edge / row counts that are bounded by another size (m <= n*(n-1)/2 is too clever: use n)
    if (format.multi)
    {
        c.tests = {"1", "1e4"};
        if (!sizes.isEmpty())
        {
            c.sumVariable = sizes.first();
            c.sumLimit = "2e5";
        }
    }
    return c;
}

// ---------------------------------------------------------------------------------------------------------------
// Generation

QString shapeName(Shape shape)
{
    switch (shape)
    {
    case Shape::Smallest:
        return "smallest";
    case Shape::Largest:
        return "largest";
    case Shape::AllEqual:
        return "all equal";
    case Shape::Sorted:
        return "sorted";
    case Shape::ReverseSorted:
        return "reverse sorted";
    case Shape::ManyTiny:
        return "many tiny test cases";
    case Shape::Random:
        return "random";
    }
    return "random";
}

QString generateInput(const InputFormat &format, const Constraints &constraints, Shape shape, quint64 seed,
                      QString *error, qint64 mainSize)
{
    std::mt19937_64 rng(seed);
    auto between = [&rng](qint64 lo, qint64 hi) -> qint64 {
        if (hi <= lo)
            return lo;
        return std::uniform_int_distribution<qint64>(lo, hi)(rng);
    };

    // Output size safety: never write more than about 2 million values in one test
    const qint64 sizeCap = 2000000;
    const QStringList sizes = format.sizeVariables();
    const QString mainVar = sizes.isEmpty() ? format.scalarInts().value(0) : sizes.first();

    bool failed = false;
    auto eval = [&](const QString &expression, const QMap<QString, qint64> &vars, const QString &what) -> qint64 {
        bool ok = false;
        const qint64 v = evaluate(expression, vars, &ok);
        if (!ok && !failed)
        {
            failed = true;
            if (error != nullptr)
                *error = QString("cannot read \"%1\" (%2)").arg(expression, what);
        }
        return v;
    };

    qint64 testCount = 1;
    if (format.multi && mainSize < 0)
    {
        const qint64 lo = std::max<qint64>(1, eval(constraints.tests.lo, {}, "number of test cases"));
        const qint64 hi = std::max(lo, eval(constraints.tests.hi, {}, "number of test cases"));
        switch (shape)
        {
        case Shape::Smallest:
        case Shape::Largest:
            testCount = lo;
            break;
        case Shape::ManyTiny:
            testCount = std::min<qint64>(hi, 1000);
            break;
        default:
            testCount = between(lo, std::min<qint64>(hi, std::max<qint64>(lo, 5)));
            break;
        }
    }

    qint64 sumLeft = LLONG_MAX;
    if (format.multi && !constraints.sumVariable.isEmpty() && !constraints.sumLimit.isEmpty())
        sumLeft = eval(constraints.sumLimit, {}, "sum limit");

    const QString alphabetDefault = "abcdefghijklmnopqrstuvwxyz";
    QString out;
    if (format.multi)
        out += QString::number(testCount) + '\n';

    for (qint64 test = 0; test < testCount && !failed; ++test)
    {
        QMap<QString, qint64> vars;
        const qint64 testsLeft = testCount - test;
        for (const auto &step : format.steps)
        {
            if (failed)
                break;
            switch (step.type)
            {
            case FormatStep::Scalars: {
                QStringList line;
                for (int k = 0; k < step.names.size(); ++k)
                {
                    const QString &name = step.names[k];
                    if (step.kinds[k] == ValueKind::Str)
                    {
                        const Range len = constraints.lengths.value(name, {"1", "10"});
                        const qint64 lo = std::max<qint64>(1, eval(len.lo, vars, name + " length"));
                        const qint64 hi = std::min(sizeCap, std::max(lo, eval(len.hi, vars, name + " length")));
                        qint64 length = between(lo, std::min(hi, lo + 9));
                        if (shape == Shape::Smallest || shape == Shape::ManyTiny)
                            length = lo;
                        else if (shape == Shape::Largest)
                            length = hi;
                        else if (mainSize >= 0)
                            length = std::clamp(mainSize, lo, hi);
                        const QString chars = expandAlphabet(constraints.alphabet.value(name, "a-z"));
                        QString s;
                        s.reserve(static_cast<int>(length));
                        const QChar same = chars[static_cast<int>(between(0, chars.size() - 1))];
                        for (qint64 c = 0; c < length; ++c)
                        {
                            if (shape == Shape::Smallest || shape == Shape::AllEqual)
                                s += shape == Shape::Smallest ? chars[0] : same;
                            else
                                s += chars[static_cast<int>(between(0, chars.size() - 1))];
                        }
                        if (shape == Shape::Sorted || shape == Shape::ReverseSorted)
                        {
                            std::sort(s.begin(), s.end());
                            if (shape == Shape::ReverseSorted)
                                std::reverse(s.begin(), s.end());
                        }
                        line << s;
                        continue;
                    }
                    const Range range = constraints.values.value(name, {"1", "1e9"});
                    qint64 lo = eval(range.lo, vars, name);
                    qint64 hi = std::max(lo, eval(range.hi, vars, name));
                    qint64 value = 0;
                    if (mainSize >= 0 && (name == mainVar || (!sizes.isEmpty() && hi <= sizeCap)))
                    {
                        // Measuring: the main size, and every value bounded like a size (m, q, k <= n), grows
                        const qint64 upper =
                            name == mainVar && sizes.isEmpty() ? hi : std::max(lo, std::min(hi, sizeCap));
                        value = std::clamp(mainSize, lo, upper);
                    }
                    else if (sizes.contains(name))
                    {
                        lo = std::max<qint64>(lo, 0);
                        hi = std::min(hi, sizeCap);
                        if (name == constraints.sumVariable && sumLeft != LLONG_MAX)
                            hi = std::max(lo, std::min(hi, sumLeft - (testsLeft - 1) * lo));
                        if (shape == Shape::Smallest || shape == Shape::ManyTiny)
                            value = lo;
                        else if (shape == Shape::Largest)
                            value = hi;
                        else
                            value = between(lo, std::min(hi, lo + 9));
                        if (name == constraints.sumVariable && sumLeft != LLONG_MAX)
                            sumLeft -= value;
                    }
                    else
                    {
                        if (shape == Shape::Smallest)
                            value = lo;
                        else if (shape == Shape::Largest)
                            value = hi;
                        else
                            value = between(lo, hi);
                    }
                    vars[name] = value;
                    line << QString::number(value);
                }
                out += line.join(' ') + '\n';
                break;
            }
            case FormatStep::Vec: {
                const qint64 length = std::min(vars.value(step.size, 0), sizeCap);
                if (step.elem == ValueKind::Str)
                {
                    const Range len = constraints.lengths.value(step.name, {"1", "10"});
                    const qint64 lo = std::max<qint64>(1, eval(len.lo, vars, step.name + " length"));
                    const qint64 hi = std::max(lo, eval(len.hi, vars, step.name + " length"));
                    const QString chars = expandAlphabet(constraints.alphabet.value(step.name, "a-z"));
                    QStringList words;
                    for (qint64 w = 0; w < length; ++w)
                    {
                        const qint64 l =
                            shape == Shape::Smallest ? lo : (shape == Shape::Largest ? hi : between(lo, hi));
                        QString word;
                        for (qint64 c = 0; c < l; ++c)
                            word += chars[static_cast<int>(between(0, chars.size() - 1))];
                        words << word;
                    }
                    out += words.join(step.perLine ? '\n' : ' ') + '\n';
                    break;
                }
                const Range range = constraints.values.value(step.name, {"1", "1e9"});
                const qint64 lo = eval(range.lo, vars, step.name);
                const qint64 hi = std::max(lo, eval(range.hi, vars, step.name));
                std::vector<qint64> values(static_cast<size_t>(std::max<qint64>(0, length)));
                const qint64 same = between(lo, hi);
                for (auto &v : values)
                {
                    switch (shape)
                    {
                    case Shape::Smallest:
                        v = lo;
                        break;
                    case Shape::Largest:
                        v = hi;
                        break;
                    case Shape::AllEqual:
                        v = same;
                        break;
                    default:
                        v = between(lo, hi);
                        break;
                    }
                }
                if (shape == Shape::Sorted)
                    std::sort(values.begin(), values.end());
                else if (shape == Shape::ReverseSorted)
                    std::sort(values.rbegin(), values.rend());
                QString line;
                line.reserve(static_cast<int>(values.size() * 8));
                for (size_t idx = 0; idx < values.size(); ++idx)
                {
                    if (idx > 0)
                        line += step.perLine ? '\n' : ' ';
                    line += QString::number(values[idx]);
                }
                out += line + '\n';
                break;
            }
            case FormatStep::Grid: {
                const qint64 rows = std::min(vars.value(step.size, 0), sizeCap);
                qint64 width = step.widthVar.isEmpty() ? step.width : vars.value(step.widthVar, 0);
                if (step.widthVar.isEmpty())
                {
                    const Range len = constraints.lengths.value(
                        step.name, {QString::number(step.width), QString::number(step.width)});
                    width = std::max<qint64>(1, eval(len.hi, vars, step.name + " width"));
                }
                width = std::min(width, std::max<qint64>(1, sizeCap / std::max<qint64>(1, rows)));
                const QString chars = expandAlphabet(constraints.alphabet.value(step.name, ".#"));
                const QChar same = chars[static_cast<int>(between(0, chars.size() - 1))];
                for (qint64 r = 0; r < rows; ++r)
                {
                    QString row;
                    row.reserve(static_cast<int>(width));
                    for (qint64 col = 0; col < width; ++col)
                    {
                        if (shape == Shape::Smallest)
                            row += chars[0];
                        else if (shape == Shape::AllEqual)
                            row += same;
                        else
                            row += chars[static_cast<int>(between(0, chars.size() - 1))];
                    }
                    out += row + '\n';
                }
                break;
            }
            case FormatStep::Rows: {
                const qint64 rows = std::min(vars.value(step.size, 0), sizeCap);
                const qint64 width = step.widthVar.isEmpty() ? step.width : vars.value(step.widthVar, 0);
                const Range range = constraints.values.value(step.name, {"1", "1e9"});
                const qint64 lo = eval(range.lo, vars, step.name);
                const qint64 hi = std::max(lo, eval(range.hi, vars, step.name));
                for (qint64 r = 0; r < rows; ++r)
                {
                    QStringList line;
                    for (qint64 col = 0; col < width; ++col)
                    {
                        const qint64 v =
                            shape == Shape::Smallest ? lo : (shape == Shape::Largest ? hi : between(lo, hi));
                        line << QString::number(v);
                    }
                    out += line.join(' ') + '\n';
                }
                break;
            }
            }
        }
    }
    return failed ? QString() : out;
}
} // namespace Util
