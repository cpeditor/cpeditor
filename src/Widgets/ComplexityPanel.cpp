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

#include "Widgets/ComplexityPanel.hpp"
#include "Util/AiClient.hpp"
#include "Util/MacTextExtract.hpp"
#include "Util/ProgramRunner.hpp"
#include "Util/TestGenerator.hpp"
#include "Widgets/AiPermission.hpp"
#include "generated/SettingsHelper.hpp"
#include <QCheckBox>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QTemporaryDir>
#include <QStackedWidget>
#include <QTextBrowser>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace Widgets
{
namespace
{
// Sublime Mariana
const QColor BACKGROUND("#303841");
const QColor GRID("#4f5b66");
const QColor TEXT("#d8dee9");
const QColor DIM_TEXT("#a6acb9");
const QColor TEAL("#5fb4b4");
const QColor GREEN("#99c794");
const QColor YELLOW("#fac863");
const QColor ORANGE("#f99157");
const QColor PURPLE("#c594c5");
const QColor RED("#ec5f67");

double log2Safe(double n)
{
    return std::log2(std::max(2.0, n));
}

const QList<GrowthModel> &timeModels()
{
    static const QList<GrowthModel> models = {
        {"O(1)", [](double) { return 0.0; }},
        {"O(log n)", [](double n) { return std::log(log2Safe(n)); }},
        {"O(n)", [](double n) { return std::log(n); }},
        {"O(n log n)", [](double n) { return std::log(n) + std::log(log2Safe(n)); }},
        {QString::fromUtf8("O(n²)"), [](double n) { return 2 * std::log(n); }},
        {QString::fromUtf8("O(n³)"), [](double n) { return 3 * std::log(n); }},
        {QString::fromUtf8("O(2ⁿ)"), [](double n) { return n * std::log(2.0); }},
    };
    return models;
}

const QList<GrowthModel> &memoryModels()
{
    static const QList<GrowthModel> models = {
        {"O(1)", [](double) { return 0.0; }},
        {"O(n)", [](double n) { return std::log(n); }},
        {"O(n log n)", [](double n) { return std::log(n) + std::log(log2Safe(n)); }},
        {QString::fromUtf8("O(n²)"), [](double n) { return 2 * std::log(n); }},
    };
    return models;
}

struct Fit
{
    QString name;
    double logC = 0;
    std::function<double(double)> logGrowth;
    bool valid = false;

    double at(double n) const
    {
        return valid ? std::exp(logC + logGrowth(n)) : 0;
    }
};

// Least squares in logarithms: value = c * f(n)
Fit fitModels(const QVector<QPointF> &points, const QList<GrowthModel> &models, double maxN)
{
    Fit best;
    double bestResidual = 1e300;
    for (const auto &model : models)
    {
        if (model.name.contains(QString::fromUtf8("2ⁿ")) && maxN > 64)
            continue;
        double sum = 0;
        for (const auto &p : points)
            sum += std::log(p.y()) - model.logGrowth(p.x());
        const double logC = sum / points.size();
        double residual = 0;
        for (const auto &p : points)
        {
            const double d = std::log(p.y()) - model.logGrowth(p.x()) - logC;
            residual += d * d;
        }
        if (residual < bestResidual)
        {
            bestResidual = residual;
            best = {model.name, logC, model.logGrowth, true};
        }
    }
    return best;
}

QString number(double n)
{
    return QLocale(QLocale::English).toString(static_cast<qint64>(std::llround(n)));
}

QString seconds(double s)
{
    if (s < 1)
        return QString::number(s * 1000, 'f', s < 0.01 ? 1 : 0) + " ms";
    return QString::number(s, 'f', s < 10 ? 2 : 1) + " s";
}

QString megabytes(double mb)
{
    return QString::number(mb, 'f', mb < 10 ? 1 : 0) + " MB";
}

QString coloured(const QString &text, const QColor &colour)
{
    return QString("<span style=\"color:%1; font-weight:600;\">%2</span>").arg(colour.name(), text.toHtmlEscaped());
}

QList<double> sizesUpTo(double maxN)
{
    QList<double> sizes;
    if (maxN <= 30)
    {
        for (double n : {maxN - 9, maxN - 6, maxN - 3, maxN})
        {
            if (n >= 1 && !sizes.contains(std::floor(n)))
                sizes.push_back(std::floor(n));
        }
        return sizes;
    }
    if (maxN < 2000)
    {
        for (double n : {maxN / 8, maxN / 4, maxN / 2, maxN})
        {
            if (n >= 1 && !sizes.contains(std::floor(n)))
                sizes.push_back(std::floor(n));
        }
        return sizes;
    }
    const QList<double> steps = maxN > 1e7 ? QList<double>{1} : QList<double>{1, 2, 5};
    for (double power = 1000; power < maxN; power *= 10)
    {
        for (double step : steps)
        {
            if (power * step < maxN * 0.9)
                sizes.push_back(power * step);
        }
    }
    sizes.push_back(maxN);
    return sizes;
}

// What the constraints allow: about 2e8 simple steps per second
QString neededComplexity(double maxN, double timeLimitSeconds)
{
    const double budget = std::log(2e8 * timeLimitSeconds);
    const double ln = std::log(std::max(2.0, maxN));
    const double lg = std::log(log2Safe(maxN));
    const QList<QPair<QString, double>> classes = {
        {"O(n!)", std::lgamma(maxN + 1)},
        {QString::fromUtf8("O(2ⁿ·n)"), maxN * std::log(2.0) + ln},
        {QString::fromUtf8("O(n³)"), 3 * ln},
        {QString::fromUtf8("O(n² log n)"), 2 * ln + lg},
        {QString::fromUtf8("O(n²)"), 2 * ln},
        {QString::fromUtf8("O(n√n)"), 1.5 * ln},
        {QString::fromUtf8("O(n log² n)"), ln + 2 * lg},
        {"O(n log n)", ln + lg},
        {"O(n)", ln},
        {QString::fromUtf8("O(√n)"), 0.5 * ln},
        {"O(log n)", lg},
    };
    for (const auto &c : classes)
    {
        if (c.second <= budget)
            return c.first;
    }
    return "O(1)";
}

QString stripComments(QString code)
{
    static const QRegularExpression block(R"(/\*.*?\*/)", QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression line(R"(//[^\n]*)");
    static const QRegularExpression strings(R"("(?:\\.|[^"\\\n])*")");
    code.replace(block, " ");
    code.replace(line, "");
    code.replace(strings, "\"\"");
    return code;
}

QStringList staticHints(const QString &source, double maxN)
{
    QStringList hints;
    const QString code = stripComments(source);

    // Deepest loop nesting (braced bodies, and loops written directly inside another loop's header line)
    int maxNesting = 0;
    {
        QList<int> loopBodies; // brace depth of each open loop body
        int depth = 0;
        int pendingLoops = 0; // loops seen whose body has not started yet
        int parens = 0;
        static const QRegularExpression loopWord(R"(\b(for|while)\s*\()");
        for (int i = 0; i < code.size(); ++i)
        {
            const QChar c = code[i];
            if (c == '(')
                ++parens;
            else if (c == ')')
                parens = std::max(0, parens - 1);
            else if (c == '{')
            {
                ++depth;
                for (; pendingLoops > 0; --pendingLoops)
                    loopBodies.push_back(depth);
            }
            else if (c == '}')
            {
                while (!loopBodies.isEmpty() && loopBodies.last() == depth)
                    loopBodies.removeLast();
                --depth;
            }
            else if (c == ';' && parens == 0)
            {
                pendingLoops = 0; // single-statement loop bodies end here
            }
            else if ((c == 'f' || c == 'w') && (i == 0 || !code[i - 1].isLetterOrNumber()))
            {
                const auto m = loopWord.match(code, i, QRegularExpression::NormalMatch,
                                              QRegularExpression::AnchorAtOffsetMatchOption);
                if (m.hasMatch())
                {
                    // The loop header, up to its closing parenthesis
                    int close = static_cast<int>(m.capturedEnd());
                    for (int level = 1; close < code.size() && level > 0; ++close)
                    {
                        if (code[close] == '(')
                            ++level;
                        else if (code[close] == ')')
                            --level;
                    }
                    const QString header = code.mid(m.capturedEnd(), close - m.capturedEnd() - 1);
                    static const QRegularExpression testLoop(R"(^\s*\w+\s*--\s*(>\s*0\s*)?$)");
                    // Range-for loops (often O(total size), e.g. adjacency lists) and "while (t--)" are not counted
                    if ((m.captured(1) == "for" && !header.contains(';')) || testLoop.match(header).hasMatch())
                        continue;
                    ++pendingLoops;
                    maxNesting = std::max(maxNesting, static_cast<int>(loopBodies.size()) + pendingLoops);
                }
            }
        }
    }
    if (maxNesting >= 3)
        hints << QObject::tr("Loops are nested %1 deep: that can be O(n^%1). With n = %2 this is too slow unless the "
                             "inner loops are short.")
                     .arg(maxNesting)
                     .arg(number(maxN));
    else if (maxNesting == 2 && maxN > 20000)
        hints << QString::fromUtf8("Two nested loops: if both go up to n, that is O(n²) — too slow for n = %1.")
                     .arg(number(maxN));

    // Recursion
    static const QRegularExpression function(R"(\b(\w+)\s*\(([^()]*)\)\s*(?:const\s*)?\{)");
    auto functions = function.globalMatch(code);
    while (functions.hasNext())
    {
        const auto m = functions.next();
        const QString name = m.captured(1);
        static const QStringList keywords = {"main", "if", "for", "while", "switch", "catch", "do", "return"};
        if (keywords.contains(name))
            continue;
        // The body: up to the matching brace
        int depth = 0;
        int end = static_cast<int>(m.capturedEnd()) - 1;
        for (; end < code.size(); ++end)
        {
            if (code[end] == '{')
                ++depth;
            else if (code[end] == '}' && --depth == 0)
                break;
        }
        const QString body = code.mid(m.capturedEnd(), end - m.capturedEnd());
        const int calls =
            static_cast<int>(body.count(QRegularExpression("\\b" + QRegularExpression::escape(name) + "\\s*\\(")));
        if (calls == 0)
            continue;
        const bool memo = body.contains(QRegularExpression(R"(\b(dp|memo|cache|vis|visited|seen|used)\w*\s*\[)")) ||
                          body.contains(".count(") || body.contains(".find(");
        if (calls >= 2 && !memo)
            hints << QString::fromUtf8("%1() calls itself %2 times without memoization: that can be exponential "
                                       "(O(2ⁿ)). Store results in a dp/memo array.")
                         .arg(name)
                         .arg(calls);
        if (maxN >= 1e5)
            hints << QObject::tr("%1() is recursive: depth up to %2 can overflow the stack. Turn on Preferences > "
                                 "Compiler Extras > Bigger Stack, or use an explicit stack.")
                         .arg(name, number(maxN));

        // Vectors passed by value to a recursive or frequently called function
        static const QRegularExpression byValue(
            R"((?:^|,)\s*(?:const\s+)?(vector|string|map|set)\s*(<[^&]*?>)?\s+(\w+)\s*(?=,|$))");
        auto params = byValue.globalMatch(m.captured(2));
        while (params.hasNext())
        {
            const auto p = params.next();
            hints << QObject::tr("%1() takes %2 \"%3\" by value: it is copied on every call (O(n) each). Use "
                                 "const %2& %3.")
                         .arg(name, p.captured(1), p.captured(3));
        }
    }

    // Slow operations inside loops (approximate: anywhere after a loop keyword on the same or a following line)
    static const QRegularExpression eraseInsert(R"(\b(for|while)\b[^;{]*[;{][^}]*\.(erase|insert)\s*\(\s*\w*\.?begin)");
    if (eraseInsert.match(code).hasMatch())
        hints << QObject::tr("vector erase/insert in the middle inside a loop is O(n) each time: O(n^2) in total. "
                             "Use a set, a deque, or mark elements instead.");
    static const QRegularExpression endlInLoop(R"(\b(for|while)\b[^}]*\bendl\b)");
    if (endlInLoop.match(code).hasMatch())
        hints << QObject::tr("endl inside a loop flushes the output every time (slow). Use '\\n'.");
    static const QRegularExpression strlenLoop(R"(\bfor\s*\([^;]*;[^;]*\bstrlen\s*\()");
    if (strlenLoop.match(code).hasMatch())
        hints << QObject::tr("strlen() in a loop condition is O(n) on every step. Store the length first.");
    if (code.contains(QRegularExpression(R"(\bcin\s*>>)")) && !code.contains("sync_with_stdio") && maxN >= 1e5)
        hints << QObject::tr("Reading a lot with cin: add ios::sync_with_stdio(false); cin.tie(nullptr); at the "
                             "start of main().");

    // Memory: big global arrays and n x n vectors
    static const QRegularExpression array(
        R"(\b(bool|char|short|int|long long|long|unsigned|float|double|ll|ull|ld)\s+(\w+)((?:\s*\[\s*[\w+\-*\s]+\s*\])+)\s*[;=,])");
    auto arrays = array.globalMatch(code);
    while (arrays.hasNext())
    {
        const auto m = arrays.next();
        const QString type = m.captured(1);
        const double elementSize = type == "char" || type == "bool" ? 1
                                   : type == "short"                ? 2
                                   : type.contains("long") || type == "ll" || type == "ull" || type == "double"
                                       ? 8
                                       : (type == "ld" ? 16 : 4);
        double count = 1;
        bool known = true;
        static const QRegularExpression dim(R"(\[\s*([\w+\-*\s]+?)\s*\])");
        auto dims = dim.globalMatch(m.captured(3));
        while (dims.hasNext())
        {
            bool ok = false;
            const qint64 d = Util::evaluate(dims.next().captured(1).remove(QRegularExpression("[lLuU]+$")), {}, &ok);
            if (!ok)
            {
                known = false;
                break;
            }
            count *= static_cast<double>(d);
        }
        const double mb = count * elementSize / (1024.0 * 1024.0);
        if (known && mb >= 64)
            hints << QObject::tr("Array %1 takes %2 (%3 elements). Check the memory limit.")
                         .arg(m.captured(2), megabytes(mb), number(count));
    }
    static const QRegularExpression square(
        R"(vector\s*<\s*vector\s*<[^>]*>\s*>\s*(\w+)\s*\(\s*(\w+)\s*,\s*vector\s*<[^>]*>\s*\(\s*(\w+))");
    auto squares = square.globalMatch(code);
    while (squares.hasNext())
    {
        const auto m = squares.next();
        if (m.captured(2) == m.captured(3) && maxN > 5000)
            hints << QString::fromUtf8("%1 is an %2 × %2 table: O(n²) memory, %3 for n = %4.")
                         .arg(m.captured(1), m.captured(2), megabytes(maxN * maxN * 4 / (1024.0 * 1024.0)),
                              number(maxN));
    }

    hints.removeDuplicates();
    return hints;
}
} // namespace

// --------------------------------------------------------------------------------------------------------------
// Chart

ComplexityChart::ComplexityChart(QString title, QString unit, QWidget *parent)
    : QWidget(parent), title(std::move(title)), unit(std::move(unit))
{
    setMouseTracking(true);
    setMinimumHeight(190);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

QSize ComplexityChart::sizeHint() const
{
    return {420, 220};
}

void ComplexityChart::clear()
{
    points.clear();
    fitted = nullptr;
    fitName.clear();
    limit = 0;
    hovered = -1;
    update();
}

void ComplexityChart::setLogAxes(bool on)
{
    logAxes = on;
    update();
}

void ComplexityChart::setData(const QVector<QPointF> &measured, const QString &name,
                              std::function<double(double)> curve, double limitValue, double largestN,
                              const QPointF &referencePoint)
{
    points = measured;
    fitName = name;
    fitted = std::move(curve);
    limit = limitValue;
    reference = referencePoint;
    maxN = std::max(1.0, largestN);
    minN = maxN;
    double top = limit > 0 ? limit * 1.25 : 0;
    double bottom = 1e300;
    for (const auto &p : points)
    {
        minN = std::min(minN, p.x());
        top = std::max(top, p.y());
        if (p.y() > 0)
            bottom = std::min(bottom, p.y());
    }
    if (fitted)
    {
        const double predicted = fitted(maxN);
        if (std::isfinite(predicted))
            top = std::max(top, std::min(predicted, std::max(top, 1e-6) * 4));
    }
    minN = std::max(1.0, std::min(minN, maxN / 2));
    maxV = std::max(top, 1e-6) * 1.1;
    minV = bottom < 1e299 ? bottom / 2 : maxV / 1000;
    hovered = -1;
    update();
}

QRectF ComplexityChart::plotRect() const
{
    return QRectF(56, 40, std::max(10, width() - 56 - 14), std::max(10, height() - 40 - 26));
}

double ComplexityChart::toX(double n, const QRectF &plot) const
{
    double t = 0;
    if (logAxes && maxN > minN)
        t = (std::log(std::max(n, minN)) - std::log(minN)) / (std::log(maxN) - std::log(minN));
    else
        t = maxN > 0 ? n / maxN : 0;
    return plot.left() + t * plot.width();
}

double ComplexityChart::toY(double v, const QRectF &plot) const
{
    double t = 0;
    if (logAxes && maxV > minV && minV > 0)
        t = (std::log(std::max(v, minV / 10)) - std::log(minV)) / (std::log(maxV) - std::log(minV));
    else
        t = maxV > 0 ? v / maxV : 0;
    return plot.bottom() - t * plot.height();
}

void ComplexityChart::paintEvent(QPaintEvent * /*event*/)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(BACKGROUND);
    p.drawRoundedRect(rect(), 8, 8);

    QFont font = p.font();
    font.setPointSizeF(std::max(8.0, font.pointSizeF() - 1));
    p.setFont(font);
    QFont bold = font;
    bold.setBold(true);

    p.setPen(TEXT);
    p.setFont(bold);
    p.drawText(QRectF(12, 4, width() - 24, 18), Qt::AlignLeft | Qt::AlignVCenter,
               title + (fitName.isEmpty() ? QString() : "  " + fitName));
    p.setFont(font);

    // Legend
    struct Item
    {
        QColor colour;
        QString text;
        bool dashed;
    };
    const QList<Item> legend = {{TEAL, tr("measured"), false},
                                {GREEN, "O(n)", false},
                                {YELLOW, "O(n log n)", false},
                                {ORANGE, QString::fromUtf8("O(n²)"), false},
                                {PURPLE, QString::fromUtf8("O(2ⁿ)"), false},
                                {RED, tr("limit"), true}};
    double lx = 12;
    for (const auto &item : legend)
    {
        QPen pen(item.colour, 2);
        if (item.dashed)
            pen.setStyle(Qt::DashLine);
        p.setPen(pen);
        p.drawLine(QPointF(lx, 29), QPointF(lx + 14, 29));
        p.setPen(DIM_TEXT);
        const double w = p.fontMetrics().horizontalAdvance(item.text);
        p.drawText(QPointF(lx + 18, 33), item.text);
        lx += 18 + w + 12;
    }

    const QRectF plot = plotRect();
    if (points.isEmpty())
    {
        p.setPen(DIM_TEXT);
        p.drawText(plot, Qt::AlignCenter, tr("Click Analyse to measure your code"));
        return;
    }

    auto format = [this](double v) { return unit == "s" ? seconds(v) : megabytes(v); };

    // Grid and labels
    p.setPen(QPen(GRID, 1));
    for (int i = 0; i <= 4; ++i)
    {
        const double v = logAxes && minV > 0 ? minV * std::pow(maxV / minV, i / 4.0) : maxV * i / 4.0;
        const double y = toY(v, plot);
        p.setPen(QPen(GRID, 1, Qt::DotLine));
        p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        p.setPen(DIM_TEXT);
        p.drawText(QRectF(0, y - 8, plot.left() - 4, 16), Qt::AlignRight | Qt::AlignVCenter, format(v));
    }
    QList<double> ticks;
    if (logAxes)
    {
        for (double t = std::pow(10, std::ceil(std::log10(minN))); t <= maxN * 1.0001; t *= 10)
            ticks.push_back(t);
    }
    else
    {
        for (int i = 1; i <= 4; ++i)
            ticks.push_back(maxN * i / 4.0);
    }
    for (double t : ticks)
    {
        const double x = toX(t, plot);
        p.setPen(QPen(GRID, 1, Qt::DotLine));
        p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
        p.setPen(DIM_TEXT);
        const QString label = t >= 1000 && std::fmod(std::log10(t), 1.0) == 0
                                  ? QString("1e%1").arg(static_cast<int>(std::log10(t)))
                                  : number(t);
        p.drawText(QRectF(x - 40, plot.bottom() + 4, 80, 16), Qt::AlignHCenter | Qt::AlignTop, label);
    }
    p.setPen(QPen(GRID, 1));
    p.drawLine(plot.bottomLeft(), plot.bottomRight());
    p.drawLine(plot.bottomLeft(), plot.topLeft());

    p.save();
    p.setClipRect(plot.adjusted(-1, -1, 1, 1));

    // Reference lines through the first measured point
    auto curve = [&](const std::function<double(double)> &value, const QPen &pen) {
        QPainterPath path;
        bool started = false;
        for (int i = 0; i <= 80; ++i)
        {
            const double n = logAxes ? minN * std::pow(maxN / minN, i / 80.0) : minN + (maxN - minN) * i / 80.0;
            const double v = value(n);
            if (!std::isfinite(v) || v > maxV * 100)
                break;
            const QPointF point(toX(n, plot), toY(v, plot));
            if (started)
                path.lineTo(point);
            else
                path.moveTo(point);
            started = true;
        }
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    };
    if (reference.y() > 0)
    {
        const double n0 = reference.x();
        const double v0 = reference.y();
        curve([=](double n) { return v0 * n / n0; }, QPen(GREEN, 1.4));
        curve([=](double n) { return v0 * n * log2Safe(n) / (n0 * log2Safe(n0)); }, QPen(YELLOW, 1.4));
        curve([=](double n) { return v0 * (n / n0) * (n / n0); }, QPen(ORANGE, 1.4));
        curve([=](double n) { return n - n0 > 1000 ? INFINITY : v0 * std::pow(2.0, n - n0); }, QPen(PURPLE, 1.4));
    }

    if (limit > 0)
    {
        p.setPen(QPen(RED, 1.6, Qt::DashLine));
        const double y = toY(limit, plot);
        p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        p.setPen(RED);
        const QRectF label = y - 16 < plot.top() ? QRectF(plot.left() + 4, y + 2, plot.width() - 8, 14)
                                                 : QRectF(plot.left() + 4, y - 16, plot.width() - 8, 14);
        p.drawText(label, Qt::AlignLeft | Qt::AlignVCenter, tr("limit %1").arg(format(limit)));
    }

    if (fitted)
        curve(fitted, QPen(TEAL, 2.2));

    for (int i = 0; i < points.size(); ++i)
    {
        const QPointF c(toX(points[i].x(), plot), toY(points[i].y(), plot));
        p.setPen(QPen(Qt::white, 1.2));
        p.setBrush(TEAL);
        const double r = i == hovered ? 6 : 4;
        p.drawEllipse(c, r, r);
    }
    if (fitted)
    {
        // The prediction at the largest n
        const double v = fitted(maxN);
        if (std::isfinite(v))
        {
            const QPointF c(toX(maxN, plot), std::max(plot.top() + 4, toY(v, plot)));
            p.setPen(QPen(TEAL, 2));
            p.setBrush(BACKGROUND);
            p.drawEllipse(c, 5, 5);
        }
    }
    p.restore();
}

void ComplexityChart::mouseMoveEvent(QMouseEvent *event)
{
    const QRectF plot = plotRect();
    int best = -1;
    double bestDistance = 14;
    for (int i = 0; i < points.size(); ++i)
    {
        const QPointF c(toX(points[i].x(), plot), toY(points[i].y(), plot));
        const double d = QLineF(c, event->position()).length();
        if (d < bestDistance)
        {
            bestDistance = d;
            best = i;
        }
    }
    if (best != hovered)
    {
        hovered = best;
        update();
    }
    if (best >= 0)
        QToolTip::showText(event->globalPosition().toPoint(),
                           QString("n = %1\n%2 = %3")
                               .arg(number(points[best].x()), unit == "s" ? tr("time") : tr("memory"),
                                    unit == "s" ? seconds(points[best].y()) : megabytes(points[best].y())),
                           this);
    else
        QToolTip::hideText();
}

void ComplexityChart::leaveEvent(QEvent * /*event*/)
{
    hovered = -1;
    update();
}

// --------------------------------------------------------------------------------------------------------------
// Panel

ComplexityPanel::ComplexityPanel(std::function<Context()> contextProvider, QWidget *parent)
    : QWidget(parent), provider(std::move(contextProvider))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(2, 2, 2, 2);
    outer->setSpacing(4);

    // Local (measured on this Mac) / AI (read by the AI); the switch shows only when AI mode is on
    modeBar = new QWidget(this);
    auto *modeLayout = new QHBoxLayout(modeBar);
    modeLayout->setContentsMargins(0, 0, 0, 0);
    modeLayout->setSpacing(0);
    localMode = new QToolButton(modeBar);
    localMode->setText(tr("Local"));
    localMode->setToolTip(tr("Runs your code on growing inputs on this Mac and draws the graphs"));
    aiMode = new QToolButton(modeBar);
    aiMode->setText(tr("AI"));
    aiMode->setToolTip(tr("The AI reads your code and the limits: complexity, whether it fits, what to change"));
    for (auto *button : {localMode, aiMode})
    {
        button->setCheckable(true);
        button->setAutoExclusive(true);
        button->setMinimumWidth(64);
        modeLayout->addWidget(button);
    }
    localMode->setChecked(true);
    modeLayout->addStretch();
    outer->addWidget(modeBar);
    pages = new QStackedWidget(this);
    outer->addWidget(pages, 1);
    auto *localPage = new QWidget(pages);
    auto *layout = new QVBoxLayout(localPage);
    layout->setContentsMargins(0, 0, 0, 0);
    pages->addWidget(localPage);

    auto *controls = new QHBoxLayout();
    controls->addWidget(new QLabel(tr("n up to"), this));
    maxNEdit = new QLineEdit(this);
    maxNEdit->setPlaceholderText(tr("auto"));
    maxNEdit->setToolTip(tr("The largest n to predict for (e.g. 2e5). Empty: worked out from the samples (2e5 for "
                            "sizes)."));
    maxNEdit->setMaximumWidth(80);
    controls->addWidget(maxNEdit);
    logBox = new QCheckBox(tr("Log axes"), this);
    logBox->setChecked(true);
    controls->addWidget(logBox);
    controls->addStretch();
    analyseButton = new QPushButton(tr("Analyse"), this);
    analyseButton->setToolTip(tr("Runs your code on growing inputs on this Mac and measures time and memory"));
    stopButton = new QPushButton(tr("Stop"), this);
    stopButton->setEnabled(false);
    aiButton = new QPushButton(tr("Explain with AI"), this);
    aiButton->setToolTip(tr("Sends your code and the measurements to the AI chosen in Preferences > Extensions > AI"));
    controls->addWidget(analyseButton);
    controls->addWidget(stopButton);
    controls->addWidget(aiButton);
    layout->addLayout(controls);

    progress = new QProgressBar(this);
    progress->setMaximumHeight(6);
    progress->setTextVisible(false);
    progress->setVisible(false);
    layout->addWidget(progress);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *content = new QWidget(scroll);
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    summary = new QLabel(tr("Measures your code's time and memory on growing inputs and predicts TLE / MLE at the "
                            "largest n. Needs a sample input."),
                         content);
    summary->setWordWrap(true);
    summary->setTextFormat(Qt::RichText);
    summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    contentLayout->addWidget(summary);
    timeChart = new ComplexityChart(tr("Time"), "s", content);
    memoryChart = new ComplexityChart(tr("Memory"), "MB", content);
    contentLayout->addWidget(timeChart);
    contentLayout->addWidget(memoryChart);
    hints = new QLabel(content);
    hints->setWordWrap(true);
    hints->setTextFormat(Qt::RichText);
    hints->setTextInteractionFlags(Qt::TextSelectableByMouse);
    contentLayout->addWidget(hints);
    aiText = new QTextBrowser(content);
    aiText->setVisible(false);
    aiText->setMinimumHeight(160);
    contentLayout->addWidget(aiText);
    contentLayout->addStretch();
    scroll->setWidget(content);
    layout->addWidget(scroll, 1);

    // AI page
    auto *aiPage = new QWidget(pages);
    auto *aiLayout = new QVBoxLayout(aiPage);
    aiLayout->setContentsMargins(0, 0, 0, 0);
    auto *aiControls = new QHBoxLayout();
    aiStatus = new QLabel(tr("Reads your code, the statement and the limits; nothing runs on your Mac."), aiPage);
    aiStatus->setStyleSheet("color: gray;");
    aiStatus->setWordWrap(true);
    aiAnalyseButton = new QPushButton(tr("Analyse with AI"), aiPage);
    aiAnalyseButton->setToolTip(tr("Sends your code, the statement and the limits to the AI chosen in the "
                                   "Explanation tab or the test generator"));
    aiStopButton = new QPushButton(tr("Stop"), aiPage);
    aiStopButton->setEnabled(false);
    aiControls->addWidget(aiStatus, 1);
    aiControls->addWidget(aiAnalyseButton);
    aiControls->addWidget(aiStopButton);
    aiLayout->addLayout(aiControls);
    aiBusy = new QProgressBar(aiPage);
    aiBusy->setRange(0, 0);
    aiBusy->setMaximumHeight(4);
    aiBusy->setTextVisible(false);
    aiBusy->setVisible(false);
    aiLayout->addWidget(aiBusy);
    aiPageText = new QTextBrowser(aiPage);
    aiPageText->setPlaceholderText(tr("Time and memory complexity, whether it fits the limits, the slow part and "
                                      "the fix."));
    aiLayout->addWidget(aiPageText, 1);
    pages->addWidget(aiPage);
    connect(localMode, &QToolButton::toggled, this, [this](bool on) { pages->setCurrentIndex(on ? 0 : 1); });
    connect(aiAnalyseButton, &QPushButton::clicked, this, [this] { analyseWithAi(); });
    connect(aiStopButton, &QPushButton::clicked, this, [this] {
        if (aiCall)
            aiCall->stop();
    });

    connect(analyseButton, &QPushButton::clicked, this, [this] { analyse(); });
    connect(stopButton, &QPushButton::clicked, this, [this] { stop(); });
    connect(aiButton, &QPushButton::clicked, this, [this] { explainWithAi(); });
    connect(logBox, &QCheckBox::toggled, this, [this](bool on) {
        timeChart->setLogAxes(on);
        memoryChart->setLogAxes(on);
    });
    applySettings();
}

ComplexityPanel::~ComplexityPanel()
{
    if (aiCall)
        aiCall->stop();
    *alive = false;
    stopRequested = true;
}

void ComplexityPanel::stop()
{
    if (running)
    {
        stopRequested = true;
        status(tr("Stopping..."));
    }
}

void ComplexityPanel::applySettings()
{
    const bool ai = SettingsHelper::isComplexityAIExplanation();
    aiButton->setVisible(ai);
    modeBar->setVisible(ai);
    if (!ai)
        localMode->setChecked(true);
}

void ComplexityPanel::status(const QString &message)
{
    summary->setText(message.toHtmlEscaped());
}

void ComplexityPanel::setRunning(bool on)
{
    running = on;
    stopRequested = false;
    analyseButton->setEnabled(!on);
    stopButton->setEnabled(on);
    aiButton->setEnabled(!on);
    progress->setVisible(on);
}

void ComplexityPanel::analyse()
{
    if (running)
        return;
    const Context ctx = provider();
    if (ctx.language != "C++")
    {
        status(tr("The complexity tool works with C++."));
        return;
    }
    QStringList samples;
    for (const auto &input : ctx.sampleInputs)
    {
        if (!input.trimmed().isEmpty())
            samples.push_back(input);
    }
    const Util::InputFormat format = Util::inferFormat(samples);
    if (!format.isValid())
    {
        status(samples.isEmpty() ? tr("Add a sample input first: inputs of every size are made from it.")
                                 : tr("The input format could not be worked out from the samples."));
        return;
    }
    Util::Constraints constraints = Util::guessConstraints(format, samples);
    const QStringList sizes = format.sizeVariables();
    QString mainVar = sizes.isEmpty() ? format.scalarInts().value(0) : sizes.first();
    bool mainIsString = false;
    if (mainVar.isEmpty())
    {
        // A string problem: its length grows
        for (const auto &step : format.steps)
        {
            for (int k = 0; k < step.names.size() && mainVar.isEmpty(); ++k)
            {
                if (step.kinds[k] == Util::ValueKind::Str)
                {
                    mainVar = step.names[k];
                    mainIsString = true;
                }
            }
        }
    }
    if (mainVar.isEmpty())
    {
        status(tr("The input has no number or string to grow (like n), so there is nothing to measure."));
        return;
    }

    bool ok = false;
    const QString guessedMax = mainIsString ? constraints.lengths.value(mainVar, {"1", "2e5"}).hi
                                            : constraints.values.value(mainVar, {"1", "2e5"}).hi;
    const qint64 maxN = Util::evaluate(maxNEdit->text().trimmed().isEmpty() ? guessedMax : maxNEdit->text(), {}, &ok);
    if (!ok || maxN < 1)
    {
        status(tr("\"%1\" is not a number I can read (try 2e5).").arg(maxNEdit->text()));
        return;
    }
    // Every size-like value grows up to maxN
    auto &ranges = mainIsString ? constraints.lengths : constraints.values;
    for (auto it = ranges.begin(); it != ranges.end(); ++it)
    {
        if (it->hi == guessedMax || it.key() == mainVar)
            it->hi = QString::number(maxN);
    }
    constraints.sumVariable.clear();

    auto aliveFlag = alive;
    auto cancelled = [aliveFlag, this] { return !*aliveFlag || stopRequested; };

    setRunning(true);
    aiText->setVisible(false);
    hints->clear();
    timeChart->clear();
    memoryChart->clear();
    Util::PowerActivity power("Measuring complexity");

    QTemporaryDir dir;
    const QString source = dir.filePath("solution.cpp");
    const QString binary = dir.filePath("solution");
    {
        QFile file(source);
        if (file.open(QIODevice::WriteOnly))
            file.write(ctx.code.toUtf8());
    }
    status(tr("Compiling with -O2..."));
    progress->setRange(0, 0);
    QString errors;
    const bool compiled = Util::compileCpp(ctx.compileCommand, SettingsHelper::getTestGeneratorCompiler(), source, binary,
                                           &errors, cancelled);
    if (!*aliveFlag)
        return;
    if (!compiled)
    {
        status(stopRequested ? tr("Stopped.") : tr("Your code does not compile:\n%1").arg(errors.left(800)));
        setRunning(false);
        return;
    }

    const double timeLimit = ctx.timeLimitMs / 1000.0;
    const double perRunLimit = std::min(15.0, std::max(2.0, timeLimit * 3));
    const QString inputFile = dir.filePath("input.txt");

    auto runOn = [&](const QString &input, Util::RunResult *best) -> bool {
        QFile file(inputFile);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        file.write(input.toUtf8());
        file.close();
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            Util::RunOptions options;
            options.inputFile = inputFile;
            options.timeoutMs = static_cast<int>(perRunLimit * 1000);
            options.measure = true;
            options.workDir = dir.path();
            options.cancelled = cancelled;
            const auto r = Util::runProgram(binary, options);
            if (!*aliveFlag || r.cancelled)
                return false;
            if (attempt == 0 || r.wallSeconds < best->wallSeconds)
                *best = r;
            if (r.timedOut || r.exitCode != 0 || r.wallSeconds > 0.05)
                break; // only quick runs are repeated, to remove noise
        }
        return true;
    };

    // Baseline: starting the program and reading a tiny input
    QString error;
    Util::RunResult base;
    status(tr("Measuring the baseline..."));
    if (!runOn(Util::generateInput(format, constraints, Util::Shape::Smallest, 1, &error), &base))
    {
        if (*aliveFlag)
        {
            status(tr("Stopped."));
            setRunning(false);
        }
        return;
    }

    const QList<double> nList = sizesUpTo(static_cast<double>(maxN));
    progress->setRange(0, static_cast<int>(nList.size()));
    QVector<QPointF> timePoints;
    QVector<QPointF> memoryPoints;
    QVector<QPointF> timeFitPoints;
    QVector<QPointF> memoryFitPoints;
    QString stoppedAt;
    bool tooSlow = false;
    for (int i = 0; i < nList.size() && !stopRequested; ++i)
    {
        const double n = nList[i];
        status(tr("Running with n = %1...").arg(number(n)));
        const QString input =
            Util::generateInput(format, constraints, Util::Shape::Random, 1000 + i, &error, static_cast<qint64>(n));
        if (input.isEmpty())
        {
            stoppedAt = tr("could not make an input: %1").arg(error);
            break;
        }
        Util::RunResult r;
        if (!runOn(input, &r))
            break;
        if (r.timedOut)
        {
            tooSlow = true;
            stoppedAt = tr("n = %1 took more than %2").arg(number(n), seconds(perRunLimit));
            timePoints.push_back({n, perRunLimit});
            break;
        }
        if (r.exitCode != 0)
        {
            stoppedAt = tr("n = %1 crashed (exit code %2%3)")
                            .arg(number(n))
                            .arg(r.exitCode)
                            .arg(r.exitCode == 139 || r.exitCode == 11 || r.exitCode == 138
                                     ? tr(": stack overflow or bad memory access")
                                     : QString());
            break;
        }
        const double t = std::max(0.0, r.wallSeconds - base.wallSeconds);
        const double mb = std::max(0.0, r.megabytes - base.megabytes);
        timePoints.push_back({n, r.wallSeconds});
        memoryPoints.push_back({n, r.megabytes});
        if (t >= 0.003)
            timeFitPoints.push_back({n, t});
        if (mb >= 0.5)
            memoryFitPoints.push_back({n, mb});
        progress->setValue(i + 1);
    }
    if (!*aliveFlag)
        return;

    // Fits and predictions
    const double N = static_cast<double>(maxN);
    QStringList lines;
    QString report;
    const QString needed = neededComplexity(N, timeLimit);
    lines << tr("<b>Needed:</b> %1 or better for n = %2 in %3.")
                 .arg(needed.toHtmlEscaped(), number(N), seconds(timeLimit));
    report += QString("Needed (from n <= %1, %2): %3\n").arg(number(N), seconds(timeLimit), needed);

    Fit timeFit;
    if (timeFitPoints.size() >= 2)
        timeFit = fitModels(timeFitPoints, timeModels(), N);
    double predictedTime = timePoints.isEmpty() ? 0 : timePoints.last().y();
    QString timeClass = tr("too fast to measure");
    if (timeFit.valid)
    {
        timeClass = timeFit.name;
        predictedTime = base.wallSeconds + timeFit.at(N);
    }
    else if (!timePoints.isEmpty() && timePoints.last().x() < N && !tooSlow)
    {
        predictedTime = timePoints.last().y() * N / timePoints.last().x(); // at most linear growth seen
    }
    QString timeVerdict;
    if (tooSlow || predictedTime > timeLimit)
        timeVerdict = coloured(tr("TLE likely"), RED);
    else if (predictedTime > timeLimit * 0.6)
        timeVerdict = coloured(tr("close to the limit"), YELLOW);
    else
        timeVerdict = coloured(tr("OK"), GREEN);
    lines << tr("<b>Time:</b> %1 · at n = %2: about %3 of %4 → %5")
                 .arg(timeClass.toHtmlEscaped(), number(N),
                      tooSlow ? "> " + seconds(perRunLimit) : seconds(predictedTime), seconds(timeLimit), timeVerdict);

    Fit memoryFit;
    if (memoryFitPoints.size() >= 2)
        memoryFit = fitModels(memoryFitPoints, memoryModels(), N);
    double predictedMemory = memoryPoints.isEmpty() ? 0 : memoryPoints.last().y();
    QString memoryClass = memoryPoints.isEmpty() ? tr("not measured") : tr("O(1) (under 1 MB extra)");
    if (memoryFit.valid)
    {
        memoryClass = memoryFit.name;
        predictedMemory = base.megabytes + memoryFit.at(N);
    }
    const double memoryLimit = ctx.memoryLimitMb;
    QString memoryVerdict = coloured(tr("OK"), GREEN);
    if (predictedMemory > memoryLimit)
        memoryVerdict = coloured(tr("MLE likely"), RED);
    else if (predictedMemory > memoryLimit * 0.8)
        memoryVerdict = coloured(tr("close to the limit"), YELLOW);
    if (!memoryPoints.isEmpty() && base.megabytes > 0)
        lines << tr("<b>Memory:</b> %1 · at n = %2: about %3 of %4 MB → %5")
                     .arg(memoryClass.toHtmlEscaped(), number(N), megabytes(predictedMemory))
                     .arg(memoryLimit)
                     .arg(memoryVerdict);
    else if (memoryPoints.isEmpty())
        lines << tr("<b>Memory:</b> not measured.");
    else
        lines << tr("<b>Memory:</b> not available on this system (needs macOS /usr/bin/time).");
    if (!stoppedAt.isEmpty())
        lines << coloured(tr("Stopped early: %1.").arg(stoppedAt), YELLOW);
    if (stopRequested)
        lines << tr("Stopped.");

    summary->setText(lines.join("<br>"));
    report += QString("Time: %1, predicted %2 at n = %3 (limit %4)\nMemory: %5, predicted %6 at n = %3 (limit %7 MB)\n")
                  .arg(timeClass, seconds(predictedTime), number(N), seconds(timeLimit), memoryClass,
                       megabytes(predictedMemory))
                  .arg(memoryLimit);
    for (const auto &p : timePoints)
        report += QString("n = %1: %2\n").arg(number(p.x()), seconds(p.y()));

    const double baseTime = base.wallSeconds;
    const double baseMemory = base.megabytes;
    timeChart->setLogAxes(logBox->isChecked());
    memoryChart->setLogAxes(logBox->isChecked());
    timeChart->setData(timePoints, timeFit.valid ? timeFit.name : QString(),
                       timeFit.valid ? std::function<double(double)>(
                                           [timeFit, baseTime](double n) { return baseTime + timeFit.at(n); })
                                     : nullptr,
                       timeLimit, N, timePoints.isEmpty() ? QPointF() : timePoints.first());
    memoryChart->setData(memoryPoints, memoryFit.valid ? memoryFit.name : QString(),
                         memoryFit.valid ? std::function<double(double)>([memoryFit, baseMemory](double n) {
                             return baseMemory + memoryFit.at(n);
                         })
                                         : nullptr,
                         memoryLimit, N, memoryPoints.isEmpty() ? QPointF() : memoryPoints.first());

    const QStringList found = staticHints(ctx.code, N);
    if (!found.isEmpty())
    {
        QString html = tr("<b>Hints from your code:</b><ul style=\"margin-left:-20px;\">");
        for (const auto &h : found)
            html += "<li>" + h.toHtmlEscaped() + "</li>";
        hints->setText(html + "</ul>");
        report += "Hints: " + found.join(" | ") + "\n";
    }
    lastReport = report;
    setRunning(false);
}

void ComplexityPanel::askAi(const QString &system, const QString &text, QTextBrowser *output,
                            const std::function<void(bool)> &busy)
{
    if (aiCall)
        return;
    QString message = text;
    const QString service = Util::currentAiProvider();
    const QString model = Util::currentAiModel(service);
    if (SettingsHelper::isAIAskBeforeSending())
    {
        const auto permission = askAiPermission(this, model, message, QByteArray());
        if (!permission.allowed)
            return;
        message = permission.text;
    }
    const QString key = aiKey(this, service);
    if (key.isEmpty())
        return;
    Util::AiRequest request;
    request.provider = service;
    request.key = key;
    request.model = model;
    request.reasoningEffort = "low";
    request.system = system;
    request.user = message;
    output->setVisible(true);
    output->setPlainText(tr("Asking %1 (%2)...").arg(Util::aiProvider(service).name, model));
    busy(true);
    aiCall = Util::askAIWithFallback(
        request, this, [output](const QString &note) { output->setPlainText(note); },
        [this, output, busy](const Util::AiReply &reply, const QString &, const QString &) {
            aiCall.reset();
            busy(false);
            if (reply.ok)
                output->setMarkdown(reply.text);
            else
                output->setPlainText(reply.error);
        });
}

void ComplexityPanel::explainWithAi()
{
    const Context ctx = provider();
    QString text = QString("Explain the time and space complexity of this C++ solution. If it is too slow or uses too "
                           "much memory for the limits, say exactly what to change.\n\n");
    if (!lastReport.isEmpty())
        text += "Measurements on my Mac:\n" + lastReport + "\n";
    text += QString("Time limit: %1 ms, memory limit: %2 MB.\n\nCode:\n```cpp\n%3\n```\n")
                .arg(ctx.timeLimitMs)
                .arg(ctx.memoryLimitMb)
                .arg(ctx.code);
    askAi("You are an expert competitive programmer. Answer in under 200 words, in Markdown: the time complexity, the "
          "space complexity, the line(s) that dominate, and the fix if it is too slow.",
          text, aiText, [this](bool on) {
              setRunning(on);
              progress->setRange(0, on ? 0 : 1);
          });
}

void ComplexityPanel::analyseWithAi()
{
    const Context ctx = provider();
    if (ctx.code.trimmed().isEmpty())
    {
        aiPageText->setPlainText(tr("Your code is empty: nothing was sent."));
        return;
    }
    QString text = "Analyse the complexity of my C++ solution for this problem.\n\n";
    if (!ctx.statement.trimmed().isEmpty())
        text += "Problem statement:\n" + ctx.statement.trimmed().left(10000) + "\n\n";
    else if (!ctx.sampleInputs.isEmpty())
        text += "Sample input:\n" + ctx.sampleInputs.first().left(2000) + "\n\n";
    text += QString("Time limit: %1 ms, memory limit: %2 MB.\n\nMy code:\n```cpp\n%3\n```\n")
                .arg(ctx.timeLimitMs)
                .arg(ctx.memoryLimitMb)
                .arg(ctx.code.left(20000));
    askAi("You are an expert competitive programmer. Answer in Markdown, under 220 words, with these bold headings: "
          "**Time complexity**, **Memory complexity**, **Fits the limits?** (yes or no, with the largest input from "
          "the constraints, the number of operations and the time limit), **Slow part** (the lines), **How to fix** "
          "(only if it does not fit). Write maths as plain text (n^2, 10^5).",
          text, aiPageText, [this](bool on) {
              aiBusy->setVisible(on);
              aiAnalyseButton->setEnabled(!on);
              aiStopButton->setEnabled(on);
          });
}
} // namespace Widgets
