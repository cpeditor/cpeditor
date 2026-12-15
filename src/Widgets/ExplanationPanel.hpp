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

#ifndef WIDGETS_EXPLANATIONPANEL_HPP
#define WIDGETS_EXPLANATIONPANEL_HPP

#include <QStringList>
#include <QWidget>
#include <functional>
#include <memory>

class QCheckBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QTextBrowser;

namespace Util
{
struct AiCall;
}

namespace Widgets
{
class AiServicePicker;

// The "Explanation" tab next to Messages: explanations from the AI and from the problem page
class ExplanationPanel : public QWidget
{
  public:
    struct Context
    {
        QString problemName;
        QString statement; // from Competitive Companion or an imported file
        QStringList sampleInputs, sampleOutputs;
        QString code; // the code in the editor (sent only when you tick "my code" or ask about your code)
        QString failingTests; // tests with a wrong answer, TLE or runtime error, with their outputs
        int timeLimitMs = 2000;
        int memoryLimitMb = 256;
    };

    explicit ExplanationPanel(std::function<Context()> provider, QWidget *parent = nullptr);
    ~ExplanationPanel() override;
    ExplanationPanel(const ExplanationPanel &) = delete;
    ExplanationPanel &operator=(const ExplanationPanel &) = delete;
    ExplanationPanel(ExplanationPanel &&) = delete;
    ExplanationPanel &operator=(ExplanationPanel &&) = delete;

    // A new problem: forget the conversation, show the problem page's own sample explanation (if any)
    void problemLoaded();
    // Text from elsewhere, e.g. the AI's explanation of the tests it generated
    void addSection(const QString &title, const QString &markdown);
    void stop();

    // The sample explanation written on the problem page ("Note" on Codeforces...), or empty
    static QString sampleNote(const QString &statement);

  private:
    enum class Mode
    {
        Question,
        Problem,
        Topics,
        Code,
        Wrong,
        Hint
    };
    void ask(Mode mode);
    void setBusy(bool on);
    void render();

    std::function<Context()> provider;
    AiServicePicker *picker = nullptr;
    QLineEdit *questionEdit = nullptr;
    QPushButton *askButton = nullptr, *stopButton = nullptr;
    QList<QPushButton *> presetButtons;
    QCheckBox *sendStatement = nullptr, *sendPhoto = nullptr, *sendCode = nullptr;
    QLabel *photoLabel = nullptr, *status = nullptr;
    QProgressBar *busy = nullptr;
    QTextBrowser *view = nullptr;

    QByteArray photo; // PNG
    QStringList sections; // Markdown, oldest first
    QStringList history;  // the last questions and answers, for follow-up questions
    std::shared_ptr<Util::AiCall> call;
};
} // namespace Widgets

#endif // WIDGETS_EXPLANATIONPANEL_HPP
