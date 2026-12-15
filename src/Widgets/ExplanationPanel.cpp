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

#include "Widgets/ExplanationPanel.hpp"
#include "Util/AiClient.hpp"
#include "Widgets/AiPermission.hpp"
#include "Widgets/AiServicePicker.hpp"
#include "generated/SettingsHelper.hpp"
#include <QCheckBox>
#include <QClipboard>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace Widgets
{
namespace
{
const char *const TEACHER =
    "You are an expert competitive programmer and a patient teacher. Answer clearly and briefly, in Markdown. "
    "Use C++ for code. Write maths as plain text (n^2, 10^5), not LaTeX.";

QString samples(const ExplanationPanel::Context &ctx)
{
    QString text;
    for (int i = 0; i < ctx.sampleInputs.size(); ++i)
    {
        text += QString("Sample input %1:\n%2\n").arg(i + 1).arg(ctx.sampleInputs[i].trimmed().left(3000));
        if (i < ctx.sampleOutputs.size() && !ctx.sampleOutputs[i].trimmed().isEmpty())
            text += QString("Sample output %1:\n%2\n").arg(i + 1).arg(ctx.sampleOutputs[i].trimmed().left(3000));
    }
    return text;
}
} // namespace

QString ExplanationPanel::sampleNote(const QString &statement)
{
    const QStringList lines = statement.split('\n');
    // Codeforces and many others: a "Note" heading near the end
    for (int i = lines.size() - 1; i >= 0; --i)
    {
        const QString line = lines[i].trimmed();
        if (line.compare("Note", Qt::CaseInsensitive) == 0 || line.compare("Notes", Qt::CaseInsensitive) == 0)
            return lines.mid(i + 1).join('\n').trimmed().left(4000);
    }
    // CodeChef, LeetCode, AtCoder: "Explanation" paragraphs
    static const QRegularExpression explanation(R"(^\s*(sample\s+)?explanation\b)",
                                                QRegularExpression::CaseInsensitiveOption);
    for (int i = 0; i < lines.size(); ++i)
    {
        if (explanation.match(lines[i]).hasMatch())
            return lines.mid(i).join('\n').trimmed().left(4000);
    }
    return QString();
}

ExplanationPanel::ExplanationPanel(std::function<Context()> contextProvider, QWidget *parent)
    : QWidget(parent), provider(std::move(contextProvider))
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(6);

    picker = new AiServicePicker(true, this);
    picker->onLog = [this](const QString &message) { status->setText(message); };
    layout->addWidget(picker);

    // One click explanations
    auto *presets = new QGridLayout();
    presets->setSpacing(4);
    const QList<QPair<QString, Mode>> items = {
        {tr("Explain problem"), Mode::Problem}, {tr("Topics && idea"), Mode::Topics},
        {tr("Hint only"), Mode::Hint},          {tr("Explain my code"), Mode::Code},
        {tr("Why wrong / TLE?"), Mode::Wrong},
    };
    const QStringList tips = {
        tr("The problem in simple words and the first sample step by step (no solution)"),
        tr("Topics (greedy, DP, graphs...), the key idea, the complexity the limits allow and common traps"),
        tr("One small hint toward the idea, without the solution"),
        tr("What your code does, its complexity and any bug (sends your code)"),
        tr("Why your code fails the tests marked WA / TLE / RE (sends your code and those tests)"),
    };
    for (int i = 0; i < items.size(); ++i)
    {
        auto *button = new QPushButton(items[i].first, this);
        button->setToolTip(tips[i]);
        const Mode mode = items[i].second;
        connect(button, &QPushButton::clicked, this, [this, mode] { ask(mode); });
        presets->addWidget(button, i / 3, i % 3);
        presetButtons.push_back(button);
    }
    layout->addLayout(presets);

    // Your own question
    auto *askRow = new QHBoxLayout();
    questionEdit = new QLineEdit(this);
    questionEdit->setPlaceholderText(tr("Ask anything: edge cases, a sample, your code... (Enter)"));
    questionEdit->setClearButtonEnabled(true);
    askButton = new QPushButton(tr("Ask"), this);
    stopButton = new QPushButton(tr("Stop"), this);
    stopButton->setEnabled(false);
    askRow->addWidget(questionEdit, 1);
    askRow->addWidget(askButton);
    askRow->addWidget(stopButton);
    layout->addLayout(askRow);

    auto *sendRow = new QHBoxLayout();
    sendRow->setSpacing(8);
    sendRow->addWidget(new QLabel(tr("Send:"), this));
    sendStatement = new QCheckBox(tr("statement"), this);
    sendStatement->setChecked(true);
    sendStatement->setToolTip(tr("The statement, the samples and the limits"));
    sendPhoto = new QCheckBox(tr("photo"), this);
    sendPhoto->setChecked(true);
    sendCode = new QCheckBox(tr("my code"), this);
    sendRow->addWidget(sendStatement);
    sendRow->addWidget(sendPhoto);
    sendRow->addWidget(sendCode);
    sendRow->addStretch();
    auto *attachButton = new QPushButton(tr("Attach..."), this);
    attachButton->setToolTip(tr("A picture or PDF of the statement"));
    auto *pasteButton = new QPushButton(tr("Paste Photo"), this);
    pasteButton->setToolTip(tr("Paste a screenshot you copied (Cmd+Ctrl+Shift+4)"));
    sendRow->addWidget(attachButton);
    sendRow->addWidget(pasteButton);
    layout->addLayout(sendRow);
    photoLabel = new QLabel(this);
    photoLabel->setStyleSheet("color: gray;");
    photoLabel->setVisible(false);
    layout->addWidget(photoLabel);

    busy = new QProgressBar(this);
    busy->setRange(0, 0);
    busy->setMaximumHeight(4);
    busy->setTextVisible(false);
    busy->setVisible(false);
    layout->addWidget(busy);

    view = new QTextBrowser(this);
    view->setOpenExternalLinks(true);
    view->setPlaceholderText(tr("Explanations appear here: from the buttons above, from your questions, from the "
                                "problem page (its sample notes) and from the AI test generator."));
    layout->addWidget(view, 1);

    auto *bottom = new QHBoxLayout();
    status = new QLabel(this);
    status->setStyleSheet("color: gray;");
    status->setWordWrap(true);
    auto *clearButton = new QPushButton(tr("Clear"), this);
    bottom->addWidget(status, 1);
    bottom->addWidget(clearButton);
    layout->addLayout(bottom);

    connect(askButton, &QPushButton::clicked, this, [this] { ask(Mode::Question); });
    connect(questionEdit, &QLineEdit::returnPressed, this, [this] { ask(Mode::Question); });
    connect(stopButton, &QPushButton::clicked, this, [this] { stop(); });
    connect(clearButton, &QPushButton::clicked, this, [this] {
        sections.clear();
        history.clear();
        render();
        status->clear();
    });
    auto showPhoto = [this](const QString &name) {
        photoLabel->setVisible(!photo.isEmpty());
        photoLabel->setText(tr("photo: %1 (%2 KB)  —  untick \"photo\" to not send it")
                                .arg(name)
                                .arg(qMax<qint64>(1, photo.size() / 1024)));
    };
    connect(attachButton, &QPushButton::clicked, this, [this, showPhoto] {
        const QString file = QFileDialog::getOpenFileName(this, tr("Attach Photo"), QString(),
                                                          tr("Pictures and PDFs (*.png *.jpg *.jpeg *.heic *.pdf)"));
        if (file.isEmpty())
            return;
        QString error;
        if (!loadPhotoForAi(file, &photo, &error))
            status->setText(error);
        showPhoto(QFileInfo(file).fileName());
    });
    connect(pasteButton, &QPushButton::clicked, this, [this, showPhoto] {
        const QImage image = QGuiApplication::clipboard()->image();
        if (image.isNull())
        {
            status->setText(tr("There is no picture on the clipboard."));
            return;
        }
        photo = pngForAi(image);
        showPhoto(tr("pasted screenshot"));
    });

    problemLoaded();
}

ExplanationPanel::~ExplanationPanel()
{
    stop();
}

void ExplanationPanel::stop()
{
    if (call)
        call->stop();
}

void ExplanationPanel::problemLoaded()
{
    history.clear();
    const Context ctx = provider();
    const QString note = sampleNote(ctx.statement);
    if (!note.isEmpty())
        addSection(tr("Sample explanation from the problem page"), note.toHtmlEscaped().replace('\n', "  \n"));
}

void ExplanationPanel::addSection(const QString &title, const QString &markdown)
{
    sections.push_back(QString("#### %1\n\n%2").arg(title, markdown.trimmed()));
    while (sections.size() > 30)
        sections.removeFirst();
    render();
}

void ExplanationPanel::render()
{
    view->setMarkdown(sections.join("\n\n---\n\n"));
    view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum());
}

void ExplanationPanel::setBusy(bool on)
{
    busy->setVisible(on);
    askButton->setEnabled(!on);
    stopButton->setEnabled(on);
    for (auto *button : presetButtons)
        button->setEnabled(!on);
}

void ExplanationPanel::ask(Mode mode)
{
    if (call)
        return; // one question at a time
    const Context ctx = provider();
    QString question = questionEdit->text().trimmed();
    QString title;
    QString task;
    bool needCode = sendCode->isChecked();
    bool needStatement = sendStatement->isChecked();
    switch (mode)
    {
    case Mode::Question:
        if (question.isEmpty())
        {
            questionEdit->setFocus();
            return;
        }
        title = question;
        task = question;
        break;
    case Mode::Problem:
        title = tr("The problem");
        task = "Explain this problem in simple words: what is given, what is asked, and the important limits. Then "
               "walk through the first sample step by step to show why the output is correct. Do not give the "
               "solution.";
        needStatement = true;
        break;
    case Mode::Topics:
        title = tr("Topics and idea");
        task = "Answer with these bold headings: **Topics** (only those that apply: greedy, DP, binary search, "
               "graphs, number theory...), **Key idea** (2-4 lines, no code), **Complexity the limits allow** (from "
               "the constraints and the time limit, e.g. n up to 2*10^5 means O(n log n)), **Common traps** "
               "(overflow, edge cases, special inputs).";
        needStatement = true;
        break;
    case Mode::Hint:
        title = tr("Hint");
        task = "Give one small hint that helps to find the idea. No code and no full solution.";
        needStatement = true;
        break;
    case Mode::Code:
        title = tr("My code");
        task = "Explain what my code does, step by step and briefly; give its time and memory complexity, and point "
               "out any bug or risk (overflow, edge cases, TLE) with the line and the fix.";
        needCode = true;
        break;
    case Mode::Wrong:
        title = tr("Why wrong / TLE?");
        if (ctx.failingTests.isEmpty())
        {
            addSection(title, tr("No test is marked WA, TLE or RE. Run your code on the tests first; nothing was "
                                 "sent."));
            return;
        }
        task = "My code fails the tests below. Find the reason, point to the exact line and give the fix. If it is "
               "too slow, say what complexity is needed and how to get it.\n\n" +
               ctx.failingTests.left(8000);
        needCode = true;
        break;
    }

    QString text = task + "\n";
    if (!history.isEmpty() && mode == Mode::Question)
        text = "Earlier in this conversation:\n" + history.join("\n") + "\n\nNow: " + text;
    const bool hasStatement = needStatement && !ctx.statement.trimmed().isEmpty();
    if (needStatement)
    {
        if (hasStatement)
            text += "\nProblem statement:\n" + ctx.statement.trimmed().left(12000) + "\n";
        if (!ctx.sampleInputs.isEmpty())
            text += "\n" + samples(ctx);
        text += QString("\nTime limit: %1 ms, memory limit: %2 MB.\n").arg(ctx.timeLimitMs).arg(ctx.memoryLimitMb);
    }
    const bool hasCode = needCode && !ctx.code.trimmed().isEmpty();
    if (hasCode)
        text += "\nMy code:\n```cpp\n" + ctx.code.left(20000) + "\n```\n";
    QByteArray image = sendPhoto->isChecked() ? photo : QByteArray();

    // Nothing to explain: do not spend a request on it
    QString nothing;
    if (needCode && !hasCode)
        nothing = tr("Your code is empty: nothing was sent.");
    else if (needStatement && !hasStatement && image.isEmpty() && !hasCode)
        nothing = mode == Mode::Question
                      ? tr("There is no statement yet and no photo: nothing was sent. Parse the problem with "
                           "Competitive Companion or paste a photo of it; for a general question, untick "
                           "\"statement\".")
                      : tr("There is no statement yet and no photo: nothing was sent. Parse the problem with "
                           "Competitive Companion, or attach / paste a photo of it.");
    if (!nothing.isEmpty())
    {
        addSection(title, nothing);
        return;
    }

    const QString service = picker->provider();
    const QString model = picker->model();
    if (SettingsHelper::isAIAskBeforeSending())
    {
        const auto permission = askAiPermission(this, model, text, image);
        if (!permission.allowed)
            return;
        text = permission.text;
        if (!permission.sendImage)
            image.clear();
    }
    const QString key = picker->key();
    if (key.isEmpty())
    {
        status->setText(tr("No %1 key: nothing was sent.").arg(Util::aiProvider(service).name));
        return;
    }

    Util::AiRequest request;
    request.provider = service;
    request.key = key;
    request.model = model;
    request.system = TEACHER;
    request.user = text;
    request.imagePng = image;
    request.reasoningEffort = mode == Mode::Hint || mode == Mode::Problem ? "low" : "medium";
    setBusy(true);
    status->setText(tr("Asking %1 (%2)...").arg(Util::aiProvider(service).name, model));
    if (mode == Mode::Question)
        questionEdit->clear();
    call = Util::askAIWithFallback(
        request, this, [this](const QString &message) { status->setText(message); },
        [this, title, question, mode](const Util::AiReply &reply, const QString &usedService,
                                      const QString &usedModel) {
            call.reset();
            setBusy(false);
            if (reply.cancelled)
            {
                status->setText(tr("Stopped."));
                return;
            }
            if (!reply.ok)
            {
                status->setText(reply.error.left(400));
                if (reply.unauthorized)
                    picker->reload();
                return;
            }
            status->setText(tr("Answered by %1 (%2).").arg(Util::aiProvider(usedService).name, usedModel));
            addSection(title, reply.text);
            if (mode == Mode::Question)
            {
                history.push_back("Q: " + question + "\nA: " + reply.text.left(1500));
                while (history.size() > 2)
                    history.removeFirst();
            }
        });
}
} // namespace Widgets
