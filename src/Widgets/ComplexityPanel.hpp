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

#ifndef WIDGETS_COMPLEXITYPANEL_HPP
#define WIDGETS_COMPLEXITYPANEL_HPP

#include <QPointF>
#include <QVector>
#include <QWidget>
#include <functional>
#include <memory>

class QCheckBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTextBrowser;
class QToolButton;

namespace Util
{
struct AiCall;
}

namespace Widgets
{
// A model such as O(n log n): its name and its growth (computed in logarithms to avoid overflow)
struct GrowthModel
{
    QString name;
    std::function<double(double)> logGrowth; // log(f(n))
};

// A time or memory chart drawn with QPainter in Sublime Mariana colours
class ComplexityChart : public QWidget
{
  public:
    ComplexityChart(QString title, QString unit, QWidget *parent = nullptr);

    // measured: (n, value); fitted: value at n (empty for none); limit <= 0 for none
    void setData(const QVector<QPointF> &measured, const QString &fitName, std::function<double(double)> fitted,
                 double limit, double maxN, const QPointF &reference);
    void setLogAxes(bool on);
    void clear();
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

  private:
    double toX(double n, const QRectF &plot) const;
    double toY(double v, const QRectF &plot) const;
    QRectF plotRect() const;

    QString title;
    QString unit;
    QVector<QPointF> points;
    QString fitName;
    std::function<double(double)> fitted;
    double limit = 0;
    double minN = 1;
    double maxN = 1;
    double minV = 0;
    double maxV = 1;
    QPointF reference; // the point the reference lines O(n), O(n log n)... go through
    bool logAxes = true;
    int hovered = -1;
};

class ComplexityPanel : public QWidget
{
  public:
    struct Context
    {
        QString code;      // the code in the editor (runs locally)
        QString statement; // for the AI mode
        QString language;
        QString compileCommand;
        QStringList sampleInputs;
        int timeLimitMs = 2000;
        int memoryLimitMb = 256;
    };

    explicit ComplexityPanel(std::function<Context()> provider, QWidget *parent = nullptr);
    ~ComplexityPanel() override;
    ComplexityPanel(const ComplexityPanel &) = delete;
    ComplexityPanel &operator=(const ComplexityPanel &) = delete;
    ComplexityPanel(ComplexityPanel &&) = delete;
    ComplexityPanel &operator=(ComplexityPanel &&) = delete;

    void stop();
    void applySettings();

  private:
    void analyse();
    void explainWithAi();
    void analyseWithAi();
    void askAi(const QString &system, const QString &text, QTextBrowser *output, const std::function<void(bool)> &busy);
    void setRunning(bool on);
    void status(const QString &message);

    std::function<Context()> provider;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    bool running = false;
    bool stopRequested = false;

    QLineEdit *maxNEdit = nullptr;
    QCheckBox *logBox = nullptr;
    QPushButton *analyseButton = nullptr, *stopButton = nullptr, *aiButton = nullptr;
    QProgressBar *progress = nullptr;
    QLabel *summary = nullptr;
    QLabel *hints = nullptr;
    ComplexityChart *timeChart = nullptr, *memoryChart = nullptr;
    QTextBrowser *aiText = nullptr;
    QWidget *modeBar = nullptr;
    QToolButton *localMode = nullptr, *aiMode = nullptr;
    QStackedWidget *pages = nullptr;
    QPushButton *aiAnalyseButton = nullptr, *aiStopButton = nullptr;
    QLabel *aiStatus = nullptr;
    QProgressBar *aiBusy = nullptr;
    QTextBrowser *aiPageText = nullptr;
    std::shared_ptr<Util::AiCall> aiCall;
    QString lastReport; // measurements, for the AI explanation
};
} // namespace Widgets

#endif // WIDGETS_COMPLEXITYPANEL_HPP
