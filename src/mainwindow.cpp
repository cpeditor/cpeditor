/*
 * Copyright (C) 2019-2021 Ashar Khan <ashar786khan@gmail.com>
 *
 * This file is part of CP Editor.
 *
 * CP Editor is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * I will not be responsible if CP Editor behaves in unexpected way and
 * causes your ratings to go down and or lose any important contest.
 *
 * Believe Software is "Software" and it isn't immune to bugs.
 *
 */

#include "mainwindow.hpp"

#include "Core/Checker.hpp"
#include "Core/Compiler.hpp"
#include "Core/EventLogger.hpp"
#include "Core/MessageLogger.hpp"
#include "Core/Runner.hpp"
#include "Core/StyleManager.hpp"
#include "Editor/CodeEditor.hpp"
#include "Editor/FakeVimProxy.hpp"
#include "Extensions/CFTool.hpp"
#include "Extensions/ClangFormatter.hpp"
#include "Extensions/CompanionServer.hpp"
#include "Extensions/YAPFormatter.hpp"
#include "Settings/DefaultPathManager.hpp"
#include "Settings/FileProblemBinder.hpp"
#include "Settings/PreferencesWindow.hpp"
#include "Util/CompileHints.hpp"
#include "Util/FileUtil.hpp"
#include "Util/LiveCheck.hpp"
#include "Util/ProgramRunner.hpp"
#include "Util/Util.hpp"
#include "Widgets/ComplexityPanel.hpp"
#include "Widgets/Stopwatch.hpp"
#include "Widgets/StressTesting.hpp"
#include "Widgets/TestCase.hpp"
#include "Widgets/TestCases.hpp"
#include "Widgets/TestGeneratorDialog.hpp"
#include "appwindow.hpp"
#include "generated/SettingsHelper.hpp"
#include "generated/version.hpp"
#include <QFileDialog>
#include <QFileSystemWatcher>
#include <QInputDialog>
#include <QJsonValue>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTimer>
#include <QUrl>

#include "../ui/ui_mainwindow.h"
#include "third_party/FakeVim/fakevim/fakevimhandler.h"

static const int MAX_NUMBER_OF_RECENT_FILES = 20;

// ***************************** RAII  ****************************

MainWindow::MainWindow(int index, AppWindow *parent)
    : QMainWindow(parent), ui(new Ui::MainWindow), editor(nullptr), appWindow(parent), untitledIndex(index),
      fileWatcher(new QFileSystemWatcher(this)), reloading(false), killingProcesses(false),
      autoSaveTimer(new QTimer(this))
{
    LOG_INFO(INFO_OF(index));

    ui->setupUi(this);

    log = new MessageLogger(appWindow->getPreferencesWindow(), this);

    // Top right: "Messages", and a "Complexity" tab only while the complexity tool is on (made when needed)
    messageTabs = new QTabWidget(this);
    messageTabs->setDocumentMode(true);
    messageTabs->addTab(log, tr("Messages"));
    ui->messageLoggerLayout->addWidget(messageTabs);

    liveCheckTimer = new QTimer(this);
    liveCheckTimer->setSingleShot(true);
    connect(liveCheckTimer, &QTimer::timeout, this, &MainWindow::runLiveCheck);

    testcases = new Widgets::TestCases(log, this);
    ui->testCasesLayout->addWidget(testcases);
    connect(testcases, &Widgets::TestCases::checkerChanged, this, &MainWindow::updateChecker);
    connect(testcases, &Widgets::TestCases::requestRun, this, &MainWindow::runTestCase);
    connect(testcases, &Widgets::TestCases::generateRequested, this, &MainWindow::showTestGenerator);
    connect(testcases, &Widgets::TestCases::statementImported, this, [this](const QString &text, const QString &file) {
        problemStatement = text;
        statementFile = file;
    });

    setEditor();
    setStopwatch();
    connect(fileWatcher, &QFileSystemWatcher::fileChanged, this, &MainWindow::onFileWatcherChanged);
    connect(
        autoSaveTimer, &QTimer::timeout, autoSaveTimer, [this] { saveFile(AutoSave, tr("Auto Save"), false); },
        Qt::DirectConnection);
    applySettings("");

    stressTesting = new Widgets::StressTesting(this);
    connect(stressTesting, &Widgets::StressTesting::compilationErrorOccurred, this,
            &MainWindow::onCompilationErrorOccurred);
    connect(stressTesting, &Widgets::StressTesting::compilationKilled, this, &MainWindow::onCompilationKilled);
    connect(stressTesting, &Widgets::StressTesting::compilationFailed, this, &MainWindow::onCompilationFailed);
}

MainWindow::MainWindow(const QString &fileOpen, int index, AppWindow *parent) : MainWindow(index, parent)
{
    LOG_INFO(INFO_OF(fileOpen));
    loadFile(fileOpen);
    if (testcases->count() == 0)
        testcases->addTestCase();
}

MainWindow::MainWindow(const EditorStatus &status, bool duplicate, int index, AppWindow *parent)
    : MainWindow(index, parent)
{
    LOG_INFO(INFO_OF(duplicate));
    loadStatus(status, duplicate);
}

MainWindow::~MainWindow()
{
    killProcesses();

    if (fakevimHandler)
    {
        fakevimHandler->disconnectFromEditor();
        delete fakevimHandler;
        fakevimHandler = nullptr;
    }

    delete cftool;
    delete tmpDir;
    delete liveCheckDir;
    if (generatorDialog != nullptr && !generatorDialog->isRunning())
        generatorDialog->deleteLater();

    delete ui;
    delete autoSaveTimer;
    delete testcases;
    delete fileWatcher;
    delete editor;
    delete log;
    delete stopwatch;
}

void MainWindow::setEditor()
{
    editor = new Editor::CodeEditor();
    editor->setSizePolicy(QSizePolicy::Policy::Expanding, QSizePolicy::Policy::Expanding);
    editor->setAcceptDrops(false);

    ui->editorArea->addWidget(editor);

    connect(editor, &Editor::CodeEditor::textChanged, this, &MainWindow::onTextChanged);
    // cursorPositionChanged() does not imply selectionChanged() if you press Left with
    // a selection (and the cursor is at the begin of the selection)
    connect(editor, &Editor::CodeEditor::cursorPositionChanged, this, &MainWindow::updateCursorInfo);
    connect(editor, &Editor::CodeEditor::selectionChanged, this, &MainWindow::updateCursorInfo);
}

void MainWindow::setStopwatch()
{
    stopwatch = new Widgets::Stopwatch{this};
    ui->stopWatchLayout->addWidget(stopwatch);
    stopwatch->setVisible(SettingsHelper::isDisplayStopwatch());
}

void MainWindow::setCursorPositionFromTemplate(const QString &templateName)
{
    auto content = editor->toPlainText();
    auto match = QRegularExpression(SettingsManager::get(templateName + "/Template Cursor Position Regex").toString())
                     .match(content);
    if (match.hasMatch())
    {
        int pos = SettingsManager::get(templateName + "/Template Cursor Position Offset Type").toString() == "start"
                      ? static_cast<int>(match.capturedStart())
                      : static_cast<int>(match.capturedEnd());
        pos += SettingsManager::get(templateName + "/Template Cursor Position Offset Characters").toInt();
        pos = qMax(pos, 0);
        pos = static_cast<int>(qMin(static_cast<qsizetype>(pos), content.length()));
        auto cursor = editor->textCursor();
        cursor.setPosition(pos);
        editor->setTextCursor(cursor);
    }
    else
    {
        editor->moveCursor(QTextCursor::End);
    }
}

void MainWindow::showStressTesting()
{
    Util::showWidgetOnTop(stressTesting);
}

void MainWindow::compile()
{
    if (messageTabs != nullptr)
        messageTabs->setCurrentWidget(log);

    if (SettingsHelper::isSaveFileOnCompilation())
        saveFile(IgnoreUntitled, tr("Compiler"), true);

    killProcesses();

    compiler = new Core::Compiler();

    auto path = tmpPath();
    if (path.isEmpty())
        return;

    if (language == "Python")
    {
        onCompilationFinished("");
        return;
    }

    if (language != "C++" && language != "Java")
    {
        log->warn(tr("Compiler"), tr("Please set the language"));
        return;
    }

    connect(compiler, &Core::Compiler::compilationStarted, this, &MainWindow::onCompilationStarted);
    connect(compiler, &Core::Compiler::compilationFinished, this, &MainWindow::onCompilationFinished);
    connect(compiler, &Core::Compiler::compilationErrorOccurred, this, &MainWindow::onCompilationErrorOccurred);
    connect(compiler, &Core::Compiler::compilationFailed, this, &MainWindow::onCompilationFailed);
    connect(compiler, &Core::Compiler::compilationKilled, this, &MainWindow::onCompilationKilled);
    compiler->start(path, filePath, compileCommand(), language);
}

void MainWindow::run()
{
    if (SettingsHelper::isSaveFileOnExecution())
        saveFile(IgnoreUntitled, tr("Runner"), true);

    LOG_INFO("Requesting run of testcases");
    killProcesses();
    testcases->clearOutput();

    if (!QStringList({"C++", "Java", "Python"}).contains(language))
    {
        log->warn(tr("Runner"), tr("Wrong language, please set the language"));
        return;
    }

    checker->clearTasks();

    for (int i = 0; i < testcases->count(); ++i)
    {
        if ((!testcases->input(i).trimmed().isEmpty() || SettingsHelper::isRunOnEmptyTestcase()) &&
            testcases->isChecked(i))
        {
            run(i);
        }
    }

    if (runner.empty())
        log->warn(tr("Runner"), tr("All inputs are empty, nothing to run"));
}

void MainWindow::run(int index)
{
    if (index < 0 || index >= testcases->count())
    {
        LOG_DEV(INFO_OF(index) << INFO_OF(testcases->count()));
        return;
    }

    auto *tmp = new Core::Runner(index);
    connect(tmp, &Core::Runner::runStarted, this, &MainWindow::onRunStarted);
    connect(tmp, &Core::Runner::runFinished, this, &MainWindow::onRunFinished);
    connect(tmp, &Core::Runner::failedToStartRun, this, &MainWindow::onFailedToStartRun);
    connect(tmp, &Core::Runner::runOutputLimitExceeded, this, &MainWindow::onRunOutputLimitExceeded);
    connect(tmp, &Core::Runner::runKilled, this, &MainWindow::onRunKilled);
    tmp->run(tmpPath(), filePath, language, SettingsManager::get(QString("%1/Run Command").arg(language)).toString(),
             SettingsManager::get(QString("%1/Run Arguments").arg(language)).toString(), testcases->input(index),
             timeLimit());
    runner.push_back(tmp);
}

void MainWindow::runTestCase(int index)
{
    LOG_INFO(INFO_OF(index));
    killProcesses();
    testcases->clearOutput();
    log->clear();

    if (!QStringList({"C++", "Java", "Python"}).contains(language))
    {
        log->warn(tr("Runner"), tr("Wrong language, please set the language"));
        return;
    }

    run(index);
}

void MainWindow::onCheckFinished(int index, Widgets::TestCase::Verdict verdict)
{
    if (index != -1)
    {
        testcases->setVerdict(index, verdict);
    }
    else
    {
        stressTesting->onCheckFinished(verdict);
    }
}

void MainWindow::loadTests()
{
    if (!isUntitled() && SettingsHelper::isSaveTests())
        testcases->loadFromSavedFiles(filePath);
}

void MainWindow::saveTests(bool safe)
{
    if (!isUntitled() && SettingsHelper::isSaveTests())
        testcases->saveToFiles(filePath, safe);
}

void MainWindow::setCFToolUI()
{
    if (!SettingsHelper::isCFEnable())
        return;
    if (submitToCodeforces == nullptr)
    {
        submitToCodeforces = new QPushButton(tr("Submit"), this);
        submitToCodeforces->setObjectName("submitButton");
        submitToCodeforces->setStyleSheet(Core::StyleManager::buttonStyleSheet("submitButton"));
        cftool = new Extensions::CFTool(cftoolPath, log);
        connect(cftool, &Extensions::CFTool::requestToastMessage, this, &MainWindow::requestToastMessage);
        ui->compileAndRunButtons->addWidget(submitToCodeforces);
        connect(submitToCodeforces, &QPushButton::clicked, this, [this] {
            auto path = tmpPath();
            if (path.isEmpty())
            {
                log->error(tr("Submit"), tr("Failed to save the temp file, and the solution is not submitted."));
            }
            else
            {
                log->clear();
                cftool->submit(path, problemURL, language);
            }
        });
    }
    if (!Extensions::CFTool::check(cftoolPath))
    {
        submitToCodeforces->setEnabled(false);
        log->error(tr("CF Tool"),
                   tr("You need to install CF Tool to submit your code to Codeforces. If already installed, you can "
                      "add it in the PATH environment variable or check your settings at %1.")
                       .arg(SettingsHelper::pathOfCFPath()),
                   false);
    }
}

void MainWindow::removeCFToolUI()
{
    if (submitToCodeforces != nullptr)
    {
        submitToCodeforces->setEnabled(false);
        ui->compileAndRunButtons->removeWidget(submitToCodeforces);
        delete submitToCodeforces;
        submitToCodeforces = nullptr;
        delete cftool;
        cftool = nullptr;
    }
}

int MainWindow::getUntitledIndex() const
{
    return untitledIndex;
}

// A short name for a problem: "CF 1520A", "CC START123A", "AC abc300_a", "LC 1. Two Sum"...
static QString shortProblemName(const QString &url, const QString &name)
{
    struct Rule
    {
        const char *pattern;
        const char *format; // %1, %2 are the captured groups
    };
    static const Rule rules[] = {
        {R"(codeforces\.com/(?:contest|gym)/(\d+)/problem/(\w+))", "CF %1%2"},
        {R"(codeforces\.com/problemset/problem/(\d+)/(\w+))", "CF %1%2"},
        {R"(codeforces\.com/problemsets/acmsguru/problem/\d+/(\d+))", "CF SGU %1"},
        {R"(codechef\.com/(?:[^/?#]+/)*problems/([\w-]+))", "CC %1"},
        {R"(atcoder\.jp/contests/[^/]+/tasks/(\w+))", "AC %1"},
        {R"(cses\.fi/(?:problemset|alon)/task/(\d+))", "CSES %1"},
        {R"(spoj\.com/problems/(\w+))", "SPOJ %1"},
        {R"(acm\.timus\.ru/problem\.aspx\?.*num=(\d+))", "Timus %1"},
        {R"(open\.kattis\.com/(?:contests/\w+/)?problems/([\w.]+))", "Kattis %1"},
        {R"(judge\.yosupo\.jp/problem/(\w+))", "LibChk %1"},
        {R"(lightoj\.com/problem/([\w-]+))", "LOJ %1"},
        {R"(usaco\.org/index\.php\?page=viewproblem2&cpid=(\d+))", "USACO %1"},
    };
    // Compiled once: this runs every time a tab title is drawn
    static const QList<QPair<QRegularExpression, QString>> compiled = [] {
        QList<QPair<QRegularExpression, QString>> list;
        for (const auto &rule : rules)
            list.push_back({QRegularExpression(rule.pattern), rule.format});
        return list;
    }();
    for (const auto &rule : compiled)
    {
        auto m = rule.first.match(url);
        if (m.hasMatch())
        {
            QString out = rule.second;
            for (int i = 1; i <= m.lastCapturedIndex(); ++i)
                out = out.arg(m.captured(i));
            return out;
        }
    }

    static const QList<QPair<QString, QString>> named = {
        {"leetcode.", "LC"},          {"geeksforgeeks.org", "GfG"}, {"hackerrank.com", "HR"}, {"hackerearth.com", "HE"},
        {"lintcode.com", "LintCode"}, {"naukri.com", "Code360"},    {"maang.in", "Maang"},    {"csacademy.com", "CSA"},
        {"toph.co", "Toph"},          {"dmoj.ca", "DMOJ"},          {"eolymp.com", "Eolymp"}, {"vjudge.net", "VJ"},
    };
    QString clean = name;
    static const QRegularExpression badChars(R"([\\/:*?"<>|])");
    clean.remove(badChars);
    clean = clean.trimmed();

    // Last part of the URL, e.g. "two-sum"
    auto parts = QUrl(url).path().split('/', Qt::SkipEmptyParts);
    while (!parts.isEmpty() && (parts.last() == "description" || parts.last() == "problem" || parts.last() == "1"))
        parts.removeLast();
    const QString slug = parts.isEmpty() ? QString() : parts.last();

    for (const auto &n : named)
        if (url.contains(n.first))
            return n.second + " " + (clean.isEmpty() ? slug : clean);
    if (!clean.isEmpty())
        return clean;

    static const QRegularExpression www(R"(^www\.)");
    const QString host = QUrl(url).host().remove(www).section('.', 0, 0);
    return slug.isEmpty() ? host : host + " " + slug;
}

// The LeetCode file with your own header (Preferences > Competitive Companion) instead of the default one
static QString withLeetCodeHeader(const QString &code)
{
    const QString defaultHeader = "#include <bits/stdc++.h>\nusing namespace std;\n";
    const QString header = SettingsHelper::getCompetitiveCompanionLeetCodeHeader().trimmed();
    if (header.isEmpty() || !code.startsWith(defaultHeader))
        return code;
    return header + "\n" + code.mid(defaultHeader.size());
}

// Your contest template with $(input) and $(testcases) filled in; the built-in file when the template is empty
static QString fillContestTemplate(const QString &url, const QString &builtIn, const QString &input,
                                   const QString &multi)
{
    // The site's own template when it has one, otherwise the one for all sites
    QString tmpl;
    if (url.contains("codeforces.com"))
        tmpl = SettingsHelper::getCompetitiveCompanionCodeforcesTemplate();
    else if (url.contains("codechef.com"))
        tmpl = SettingsHelper::getCompetitiveCompanionCodeChefTemplate();
    else if (url.contains("atcoder.jp"))
        tmpl = SettingsHelper::getCompetitiveCompanionAtCoderTemplate();
    if (tmpl.trimmed().isEmpty())
        tmpl = SettingsHelper::getCompetitiveCompanionContestTemplate();
    if (tmpl.trimmed().isEmpty())
        return builtIn;

    QStringList out;
    for (const auto &line : tmpl.split('\n'))
    {
        const auto pos = line.indexOf("$(input)");
        if (pos >= 0)
        {
            const QString indent = line.left(pos);
            if (input.isEmpty())
                continue; // nothing to read: drop the line
            for (const auto &inputLine : input.split('\n'))
                out.push_back(indent + inputLine);
            continue;
        }
        const auto tc = line.indexOf("$(testcases)");
        if (tc >= 0)
        {
            QString replacement = "cin >> t;";
            if (multi == "no")
                replacement = "// cin >> t; // one test case";
            else if (multi != "yes")
                replacement = "// cin >> t; // uncomment if there are several test cases";
            out.push_back(QString(line).replace("$(testcases)", replacement));
            continue;
        }
        out.push_back(line);
    }
    return out.join('\n');
}

QString MainWindow::getFileName() const
{
    if (!isUntitled())
        return QFileInfo(filePath).fileName();
    if (!problemURL.isEmpty() && SettingsHelper::isCompetitiveCompanionShortTabNames())
        return shortProblemName(problemURL, problemName);
    if (!problemURL.isEmpty())
        return QRegularExpression(R"(.*/([^\?#].*?)/?$)").match(problemURL).captured(1);
    return tr("Untitled-%1").arg(untitledIndex);
}

QString MainWindow::getFilePath() const
{
    return filePath;
}

QString MainWindow::getProblemURL() const
{
    return problemURL;
}

QString MainWindow::getCompleteTitle() const
{
    if (!isUntitled())
        return filePath;
    if (!problemURL.isEmpty())
        return problemURL;

    return getFileName();
}

QString MainWindow::getTabTitle(bool complete, bool star, int removeLength)
{
    QString tabTitle;
    const bool shortName = isUntitled() && SettingsHelper::isCompetitiveCompanionShortTabNames();
    if (!complete || (isUntitled() && problemURL.isEmpty()) || shortName)
        tabTitle = getFileName();
    else if (!isUntitled())
        tabTitle = getFileName() + " - " + QFileInfo(filePath).path().remove(0, removeLength);
    else
        tabTitle = getFileName() + " - " + getProblemURL().remove(0, removeLength);
    if (star && isTextChanged())
        tabTitle += " *";
    return tabTitle;
}

Editor::CodeEditor *MainWindow::getEditor() const
{
    return editor;
}

Core::Checker *MainWindow::getChecker() const
{
    return checker;
}

Widgets::TestCases *MainWindow::getTestCases() const
{
    return testcases;
}

bool MainWindow::isUntitled() const
{
    return filePath.isEmpty();
}

void MainWindow::setFilePath(QString path, bool updateBinder)
{
    if (QFile::exists(path))
        path = QFileInfo(path).canonicalFilePath();
    LOG_INFO(INFO_OF(path));
    if (filePath == path)
    {
        updateWatcher();
        return;
    }
    filePath = path;
    if (updateBinder)
        FileProblemBinder::set(path, problemURL);
    if (!isUntitled())
    {
        auto recentFiles = SettingsHelper::getRecentFiles();
        recentFiles.removeAll(filePath);
        recentFiles.push_front(filePath);
        if (recentFiles.length() > MAX_NUMBER_OF_RECENT_FILES)
            recentFiles.erase(recentFiles.begin() + MAX_NUMBER_OF_RECENT_FILES, recentFiles.end());
        SettingsHelper::setRecentFiles(recentFiles);

        emit requestUpdateLanguageServerFilePath(this, path);
    }
    emit editorFileChanged();
    updateWatcher();
}

void MainWindow::setProblemURL(const QString &url)
{
    LOG_INFO(INFO_OF(url));
    if (problemURL == url)
        return;
    problemURL = url;
    FileProblemBinder::set(filePath, url);
    // Submit works on any judge the Competitive Companion extension supports
    if (problemURL.startsWith("http://") || problemURL.startsWith("https://"))
        setCFToolUI();
    emit editorFileChanged();
}

void MainWindow::setUntitledIndex(int index)
{
    untitledIndex = index;
}

#define FROMSTATUS(x) x = status.value(#x)
#define FROMSTATUS_DEFAULT(x, y) x = status.value(#x, y)
MainWindow::EditorStatus::EditorStatus(const QMap<QString, QVariant> &status)
{
    LOG_INFO("Window status from map");
    FROMSTATUS(timestamp).toLongLong();
    FROMSTATUS(isLanguageSet).toInt();
    FROMSTATUS(filePath).toString();
    FROMSTATUS(savedText).toString();
    FROMSTATUS(problemURL).toString();
    FROMSTATUS(editorText).toString();
    FROMSTATUS(language).toString();
    FROMSTATUS(customCompileCommand).toString();
    FROMSTATUS(editorCursor).toInt();
    FROMSTATUS(editorAnchor).toInt();
    FROMSTATUS(horizontalScrollBarValue).toInt();
    FROMSTATUS(verticalScrollbarValue).toInt();
    FROMSTATUS(untitledIndex).toInt();
    FROMSTATUS(checkerIndex).toInt();
    FROMSTATUS_DEFAULT(customTimeLimit, -1).toInt();
    FROMSTATUS(input).toStringList();
    FROMSTATUS(expected).toStringList();
    FROMSTATUS(customCheckers).toStringList();
    FROMSTATUS(testcasesIsShow).toList();
    FROMSTATUS(testCaseSplitterStates).toList();
}
#undef FROMSTATUS

#define TOSTATUS(x) status[#x] = x
QMap<QString, QVariant> MainWindow::EditorStatus::toMap() const
{
    LOG_INFO("Window status to hashmap");
    QMap<QString, QVariant> status;
    TOSTATUS(timestamp);
    TOSTATUS(isLanguageSet);
    TOSTATUS(filePath);
    TOSTATUS(savedText);
    TOSTATUS(problemURL);
    TOSTATUS(editorText);
    TOSTATUS(language);
    TOSTATUS(customCompileCommand);
    TOSTATUS(editorCursor);
    TOSTATUS(editorAnchor);
    TOSTATUS(horizontalScrollBarValue);
    TOSTATUS(verticalScrollbarValue);
    TOSTATUS(untitledIndex);
    TOSTATUS(checkerIndex);
    TOSTATUS(customTimeLimit);
    TOSTATUS(input);
    TOSTATUS(expected);
    TOSTATUS(customCheckers);
    TOSTATUS(testcasesIsShow);
    TOSTATUS(testCaseSplitterStates);
    return status;
}
#undef TOSTATUS

MainWindow::EditorStatus MainWindow::toStatus() const
{
    EditorStatus status;

    status.timestamp = QDateTime::currentMSecsSinceEpoch();

    status.isLanguageSet = isLanguageSet;
    status.filePath = filePath;
    status.savedText = savedText;
    status.problemURL = problemURL;
    status.editorText = editor->toPlainText();
    status.language = language;
    status.customCompileCommand = customCompileCommand;
    status.editorCursor = editor->textCursor().position();
    status.editorAnchor = editor->textCursor().anchor();
    status.horizontalScrollBarValue = editor->horizontalScrollBar()->value();
    status.verticalScrollbarValue = editor->verticalScrollBar()->value();
    status.untitledIndex = untitledIndex;
    status.checkerIndex = testcases->checkerIndex();
    status.customTimeLimit = customTimeLimit;
    status.input = testcases->inputs();
    status.expected = testcases->expecteds();
    status.customCheckers = testcases->customCheckers();
    for (int i = 0; i < testcases->count(); ++i)
        status.testcasesIsShow.push_back(testcases->isChecked(i));
    status.testCaseSplitterStates = testcases->splitterStates();

    return status;
}

void MainWindow::loadStatus(const EditorStatus &status, bool duplicate)
{
    LOG_INFO("Requesting loadStatus");
    setProblemURL(status.problemURL);
    if (status.isLanguageSet)
        setLanguage(status.language);
    customCompileCommand = status.customCompileCommand; // this must be after setLanguage
    if (!duplicate)
    {
        untitledIndex = status.untitledIndex;
        setFilePath(status.filePath);
    }
    testcases->addCustomCheckers(status.customCheckers);
    testcases->setCheckerIndex(status.checkerIndex);
    savedText = status.savedText;
    editor->setPlainText(status.editorText);
    auto cursor = editor->textCursor();
    cursor.setPosition(status.editorAnchor);
    cursor.setPosition(status.editorCursor, QTextCursor::KeepAnchor);
    editor->setTextCursor(cursor);
    editor->horizontalScrollBar()->setValue(status.horizontalScrollBarValue);
    editor->verticalScrollBar()->setValue(status.verticalScrollbarValue);
    customTimeLimit = status.customTimeLimit;
    testcases->loadStatus(status.input, status.expected);
    for (int i = 0; i < status.testcasesIsShow.count() && i < testcases->count(); ++i)
        testcases->setChecked(i, status.testcasesIsShow[i].toBool());
    testcases->restoreSplitterStates(status.testCaseSplitterStates);

    if (!isUntitled())
    {
        const auto info = QFileInfo(filePath);
        if (info.exists())
        {
            const auto mTime = info.fileTime(QFile::FileModificationTime);
            if (mTime.isValid() && mTime.toMSecsSinceEpoch() > status.timestamp)
            {
                if (appWindow->isInitialized())
                    onFileWatcherChanged(filePath);
                else
                {
                    // Change this to Qt::SingleShotConnection after migrating to Qt 6
                    auto *connection = new QMetaObject::Connection;
                    *connection = connect(appWindow, &AppWindow::initialized, [this, connection] {
                        onFileWatcherChanged(filePath);
                        disconnect(*connection);
                        delete connection;
                    });
                }
            }
        }
    }
}

void MainWindow::applyCompanion(const Extensions::CompanionData &data)
{
    LOG_INFO("Requesting apply from companion");

    if (isUntitled() && !isTextChanged())
    {
        // LeetCode-style problems: the extension sends a ready file (starter code + main, "$(cursor)" marks the
        // place to type). Other sites keep the normal template, unless that is turned off.
        const QString starterCode = data.doc["cpeditorCode"].toString();
        if (!starterCode.isEmpty() && language == "C++" && SettingsHelper::isCompetitiveCompanionLeetCodeStarterFile())
            editor->setPlainTextWithCursor(withLeetCodeHeader(starterCode));
        else if (const QString cpCode = data.doc["cpeditorCpCode"].toString();
                 starterCode.isEmpty() && !cpCode.isEmpty() && language == "C++" &&
                 SettingsHelper::isCompetitiveCompanionReadyFileForOtherSites())
            editor->setPlainTextWithCursor(fillContestTemplate(data.url, cpCode, data.doc["cpeditorCpInput"].toString(),
                                                               data.doc["cpeditorCpMulti"].toString()));
        else if (starterCode.isEmpty() && !SettingsHelper::isCompetitiveCompanionUseTemplateForOtherSites())
            editor->setPlainText(QString());

        QString comments = SettingsHelper::getCompetitiveCompanionHeadComments().replace(
            "${time}",
            QDateTime::currentDateTime().toString(SettingsHelper::getCompetitiveCompanionHeadCommentsTimeFormat()));

        auto it = QRegularExpression(R"(\$\{json\..+?\})").globalMatch(comments);

        QString finalComments;
        qsizetype lastEnd = 0;

        while (it.hasNext())
        {
            auto match = it.next();
            finalComments += comments.mid(lastEnd, match.capturedStart() - lastEnd);
            auto path = match.captured().mid(7, match.capturedLength() - 8).split(".");
            auto value = QJsonValue::fromVariant(data.doc.toVariant());
            for (auto const &attr : path)
                value = value[attr];
            if (value.isUndefined())
            {
                log->error("Companion",
                           tr("Unknown attribute: [%1]. Please check the head comments setting at %2.")
                               .arg(path.join('.').arg(SettingsHelper::pathOfCompetitiveCompanionHeadComments())),
                           false);
            }
            else if (value.isObject() || value.isArray())
            {
                finalComments += QJsonDocument::fromVariant(value.toVariant()).toJson(QJsonDocument::Compact);
            }
            else
            {
                // convert to QVariant first so that all types can be converted to string
                finalComments += value.toVariant().toString();
            }
            lastEnd = match.capturedEnd();
        }

        finalComments += comments.mid(lastEnd);

        if (SettingsHelper::isCompetitiveCompanionHeadCommentsPoweredByCPEditor())
        {
            if (!finalComments.isEmpty())
                finalComments += "\n\n";
            finalComments += "Powered by CP Editor (https://cpeditor.org)";
        }

        if (!finalComments.isEmpty())
        {
            finalComments.replace(QRegularExpression("^", QRegularExpression::MultilineOption),
                                  language == "Python" ? "# " : "// ");
            finalComments += "\n\n";
        }

        auto cursor = editor->textCursor();
        int cursorPos = cursor.position(); // keep Template Cursor Position
        editor->setPlainText(finalComments + editor->toPlainText());
        cursor.setPosition(cursorPos + static_cast<int>(finalComments.length()));
        editor->setTextCursor(cursor);
    }

    testcases->clear();

    for (auto const &testcase : data.testcases)
        testcases->addTestCase(testcase.input, testcase.output);

    problemName = data.doc["name"].toString();
    problemStatement = data.doc["cpeditorStatement"].toString();
    statementFile.clear();
    memoryLimitMb = data.doc["memoryLimit"].toInt();
    sampleTestCount = static_cast<int>(data.testcases.size());
    setProblemURL(data.url);

    if (SettingsHelper::isCompetitiveCompanionSetTimeLimitForTab())
        customTimeLimit = data.timeLimit;
}

void MainWindow::applySettings(const QString &pagePath)
{
    LOG_INFO(INFO_OF(pagePath));

    auto pageChanged = [this, pagePath](const QString &page) {
        if (!appWindow->getPreferencesWindow()->pathExists(page))
            LOG_DEV("Unknown path: " << page);
        return pagePath.isEmpty() || pagePath == page;
    };

    if (pageChanged("Appearance/General"))
    {
        ui->compile->setStyleSheet(Core::StyleManager::buttonStyleSheet("compile"));
        ui->runOnly->setStyleSheet(Core::StyleManager::buttonStyleSheet("runOnly"));
        ui->run->setStyleSheet(Core::StyleManager::buttonStyleSheet("run"));
        if (submitToCodeforces != nullptr)
            submitToCodeforces->setStyleSheet(Core::StyleManager::buttonStyleSheet("submitButton"));
    }

    if (pageChanged("Extensions/CF Tool"))
    {
        cftoolPath = SettingsHelper::getCFPath();

        if (cftool != nullptr && Extensions::CFTool::check(cftoolPath))
        {
            cftool->updatePath(cftoolPath);
            if (submitToCodeforces != nullptr)
                submitToCodeforces->setEnabled(true);
        }
        if (problemURL.contains("codeforces.com"))
        {
            if (submitToCodeforces == nullptr && SettingsHelper::isCFEnable())
            {
                setCFToolUI();
            }
            else if (submitToCodeforces != nullptr && !SettingsHelper::isCFEnable())
            {
                removeCFToolUI();
            }
        }
    }

    if (pageChanged("Code Edit") || pagePath.startsWith("Appearance/") ||
        pageChanged(QString("Language/%1/%1 Parentheses").arg(language)))
    {
        if (pageChanged("Code Edit"))
        {
            editor->setVimCursor(SettingsHelper::isFakeVimEnable());
            ui->cursorInfo->setVisible(!SettingsHelper::isFakeVimEnable());
            if (fakevimHandler)
                fakevimHandler->disconnectFromEditor();
            delete fakevimHandler;
            fakevimHandler = nullptr;
            setStatusBar(nullptr);
            if (SettingsHelper::isFakeVimEnable())
            {
                fakevimHandler = new FakeVim::Internal::FakeVimHandler(editor, nullptr);

                Editor::FakeVimProxy::connectSignals(fakevimHandler, editor, this, appWindow);
                Editor::FakeVimProxy::initHandler(fakevimHandler);
                Editor::FakeVimProxy::sourceVimRc(fakevimHandler);
            }
            Editor::FakeVimProxy::clearUndoRedo(editor);
        }
        editor->applySettings(language);
    }

    if (!isLanguageSet && pageChanged("Language/General"))
    {
        setLanguage(SettingsHelper::getDefaultLanguage());
    }

    if (pageChanged("Appearance/General"))
    {
        testcases->updateHeights();
        updateCompileAndRunButtons();
    }

    if (pageChanged("Extensions/Test Import") || pageChanged("Extensions/Test Generator"))
        testcases->applyImportMode();

    if (pageChanged("Extensions/Complexity"))
        applyComplexityMode();

    if (pageChanged("Extensions/Live Error Checking"))
    {
        if (SettingsHelper::isLiveCheckEnable())
        {
            scheduleLiveCheck(true);
        }
        else
        {
            liveCheckTimer->stop();
            if (!SettingsHelper::isLSPUseLintingCpp())
                editor->clearSquiggle();
        }
    }

    if (pageChanged("Appearance/Font"))
    {
        log->setFont(SettingsHelper::getMessageLoggerFont());
        testcases->setTestCaseEditFont(SettingsHelper::getTestCasesFont());
    }

    if (pageChanged("Language/C++/C++ Commands"))
        updateChecker();

    if (pageChanged("Actions/Auto Save"))
    {
        if (SettingsHelper::isAutoSave())
        {
            autoSaveTimer->setSingleShot(SettingsHelper::getAutoSaveIntervalType() != "Without modification");
            autoSaveTimer->setInterval(SettingsHelper::getAutoSaveInterval());
            autoSaveTimer->start();
        }
        else
            autoSaveTimer->stop();
    }

    if (pageChanged("Actions/Stopwatch"))
    {
        stopwatch->setVisible(SettingsHelper::isDisplayStopwatch());
        stopwatch->updateHideResult();
    }
}

bool MainWindow::save(bool force, const QString &head, bool safe)
{
    LOG_INFO("Save " << BOOL_INFO_OF(force) << INFO_OF(head) << BOOL_INFO_OF(safe));
    return saveFile(force ? AlwaysSave : IgnoreUntitled, head, safe);
}

void MainWindow::saveAs()
{
    LOG_INFO("Save as clicked");
    saveFile(SaveAs, tr("Save as"), true);
}

void MainWindow::on_compile_clicked()
{
    LOG_INFO("Compile button clicked");
    compileOnly();
}

void MainWindow::on_runOnly_clicked()
{
    LOG_INFO("Run only button clicked");
    runOnly();
}

void MainWindow::on_run_clicked()
{
    LOG_INFO("Run button clicked");
    compileAndRun();
}

void MainWindow::compileOnly()
{
    LOG_INFO("Requesting Compile Only");
    emit compileOrRunTriggered();
    afterCompile = Nothing;
    log->clear();
    compile();
}

void MainWindow::runOnly()
{
    LOG_INFO("Requesting Run only");
    emit compileOrRunTriggered();
    log->clear();
    run();
}

void MainWindow::compileAndRun()
{
    LOG_INFO("Requested Compile and Run");
    emit compileOrRunTriggered();
    afterCompile = Run;
    log->clear();
    compile();
}

void MainWindow::formatSource(bool selectionOnly, bool logOnNoChange)
{
    LOG_INFO("Requested code format");
    if (language == "Python")
        Extensions::YAPFormatter(editor, language, selectionOnly, logOnNoChange, log, this).format();
    else
        Extensions::ClangFormatter(editor, language, selectionOnly, logOnNoChange, log, this).format();

    if (fakevimHandler)
        fakevimHandler->setTextCursor(editor->textCursor());
}

void MainWindow::setLanguage(const QString &lang)
{
    LOG_INFO(INFO_OF(lang));
    if (lang == language)
    {
        LOG_INFO("Language not changed");
        return;
    }
    if (!QFile::exists(filePath))
    {
        QString templateContent;
        if (!language.isEmpty())
            templateContent = Util::readFile(SettingsManager::get(QString("%1/Template Path").arg(language)).toString(),
                                             tr("Open %1 Template").arg(language), log);
        if (templateContent == editor->toPlainText())
        {
            language = lang;
            loadFile(filePath);
        }
    }
    language = lang;
    if (language != "Python" && language != "Java")
        language = "C++";
    editor->applySettings(language);
    if (language == "C++")
        scheduleLiveCheck(true);
    else if (liveCheckTimer != nullptr)
        liveCheckTimer->stop();
    customCompileCommand.clear();
    ui->changeLanguageButton->setText(language);
    updateCompileAndRunButtons();
    isLanguageSet = true;
    emit editorLanguageChanged(this);
}

QString MainWindow::getLanguage()
{
    return language;
}

MessageLogger *MainWindow::getLogger()
{
    return log;
}

void MainWindow::insertText(const QString &text)
{
    editor->insertPlainText(text);
}

void MainWindow::setViewMode(const QString &mode)
{
    if (mode == "code")
    {
        ui->leftWidget->show();
        ui->rightWidget->hide();
    }
    else if (mode == "io")
    {
        ui->leftWidget->hide();
        ui->rightWidget->show();
    }
    else
    {
        ui->leftWidget->show();
        ui->rightWidget->show();
        ui->splitter->restoreState(SettingsHelper::getSplitterSize());
    }
}

void MainWindow::detachedExecution()
{
    LOG_INFO("Executing in detached mode");
    afterCompile = RunDetached;
    log->clear();
    compile();
}

void MainWindow::killProcesses()
{
    LOG_INFO("Killing all processes");

    if (killingProcesses) // prevent deleting the same pointer multiple times
    {
        LOG_INFO("Already killing processes");
        return;
    }

    killingProcesses = true;

    if (complexityPanel != nullptr)
        complexityPanel->stop();

    if (compiler != nullptr)
    {
        delete compiler;
        compiler = nullptr;
    }

    for (auto &t : runner)
    {
        delete t;
    }
    runner.clear();

    if (detachedRunner != nullptr)
    {
        delete detachedRunner;
        detachedRunner = nullptr;
    }

    killingProcesses = false;
}

//***************** HELPER FUNCTIONS *****************

void MainWindow::setText(const QString &text, bool keep)
{
    if (keep)
    {
        auto cursor = editor->textCursor();
        int oldPos = cursor.position();
        cursor.select(QTextCursor::Document);
        cursor.insertText(text);
        cursor.setPosition(oldPos);
        editor->setTextCursor(cursor);
    }
    else
        editor->setPlainText(text);
}

void MainWindow::updateWatcher()
{
    if (fileWatcher->files() == QStringList(filePath))
        return;
    if (!fileWatcher->files().isEmpty())
        fileWatcher->removePaths(fileWatcher->files());
    if (!isUntitled())
        fileWatcher->addPath(filePath);
}

void MainWindow::loadFile(const QString &loadPath)
{
    LOG_INFO(INFO_OF(loadPath));

    auto path = loadPath;

    bool samePath = !isUntitled() && filePath == path;
    setFilePath(path, false);

    bool isTemplate = false;

    if (!QFile::exists(path))
    {
        QString templatePath = SettingsManager::get(QString("%1/Template Path").arg(language)).toString();

        QFile f(templatePath);

        if (!templatePath.isEmpty() && f.open(QIODevice::ReadOnly | QIODevice::Text))
        {
            isTemplate = true;
            path = std::move(templatePath);
        }
        else
        {
            setText("");
            return;
        }
    }

    auto content = Util::readFile(path, tr("Open File"), log);

    if (content.isNull())
        return;

    savedText = content;
    if (content.length() > SettingsHelper::getOpenFileLengthLimit())
    {
        log->error(tr("Open File"),
                   tr("The file [%1] contains more than %2 characters, so it's not opened. You can change the "
                      "open file length limit at %3.")
                       .arg(path)
                       .arg(SettingsHelper::getOpenFileLengthLimit())
                       .arg(SettingsHelper::pathOfOpenFileLengthLimit()),
                   false);
        setText("");
        setFilePath("");
        return;
    }

    if (!isUntitled() && SettingsHelper::isRestoreOldProblemUrl() && FileProblemBinder::containsFile(filePath))
        setProblemURL(FileProblemBinder::getProblemForFile(filePath));

    setText(content, samePath);

    if (isTemplate)
    {
        setCursorPositionFromTemplate(language);
    }

    loadTests();
}

bool MainWindow::saveFile(SaveMode mode, const QString &head, bool safe)
{
    LOG_INFO(INFO_OF(mode) << INFO_OF(head) << BOOL_INFO_OF(safe));

    if ((mode != AutoSave && SettingsHelper::isFormatOnManualSave()) ||
        (mode == AutoSave && SettingsHelper::isFormatOnAutoSave()))
    {
        formatSource(false, false);
    }

    if (mode == SaveAs || (isUntitled() && mode == AlwaysSave))
    {
        QString defaultPath;

        if (!isUntitled())
        {
            defaultPath = filePath;
        }
        else
        {
            if (!problemURL.isEmpty())
            {
                auto rules = SettingsHelper::getDefaultFilePathsForProblemURLs();
                for (auto const &rule : rules)
                {
                    if (rule.toStringList().front().isEmpty())
                        continue;
                    auto url = QRegularExpression(rule.toStringList().front());
                    auto match = url.match(problemURL);
                    if (match.hasMatch())
                    {
                        defaultPath = match.captured().replace(url, rule.toStringList().back());
                        break;
                    }
                }
            }

            if (defaultPath.isEmpty())
            {
                defaultPath =
                    QDir(DefaultPathManager::defaultPathForAction("Save File")).filePath(getTabTitle(false, false));
            }

            defaultPath = Util::fileNameWithSuffix(defaultPath, language);
        }

        // Create the parent directories of the default path if they don't exist,
        // and remove them if they are empty after saving.

        QStringList madePaths;
        if (!QDir(QFileInfo(defaultPath).absolutePath()).exists())
        {
            QDir dir(QFileInfo(defaultPath).absolutePath());
            while (!dir.exists() && !dir.isRoot())
            {
                madePaths.push_back(dir.path());
                dir.setPath(QDir::cleanPath(dir.filePath("..")));
            }
            QDir().mkpath(QFileInfo(defaultPath).absolutePath());
        }
        auto beforeReturn = [&](bool ret) {
            for (auto const &path : madePaths)
                if (!QDir().rmdir(path))
                    break;
            return ret;
        };

        emit confirmTriggered(this);
        auto newFilePath =
            QFileDialog::getSaveFileName(this, tr("Save File"), defaultPath, Util::fileNameFilter(true, true, true));
        if (newFilePath.isEmpty())
            return beforeReturn(false);

        if (!Util::saveFile(newFilePath, editor->toPlainText(), head, safe, log, true))
            return beforeReturn(false);

        savedText = editor->toPlainText();

        setFilePath(newFilePath);

        DefaultPathManager::setDefaultPathForAction("Save File", QFileInfo(filePath).canonicalPath());

        auto suffix = QFileInfo(filePath).suffix();
        if (Util::cppSuffix.contains(suffix))
            setLanguage("C++");
        else if (Util::javaSuffix.contains(suffix))
            setLanguage("Java");
        else if (Util::pythonSuffix.contains(suffix))
            setLanguage("Python");

        Q_EMIT fileSaved(this); // when using "emit", clangd complains "Misleading indentation"

        beforeReturn(true);
    }
    else if (!isUntitled())
    {
        if (!Util::saveFile(filePath, editor->toPlainText(), head, safe, log, true))
            return false;

        savedText = editor->toPlainText();
    }
    else
    {
        return false;
    }

    setFilePath(filePath); // make sure that the file path is the canonical file path and the file watcher is working
    emit fileSaved(this);
    emit editorTextChanged(this); // make sure that the tab title is updated

    saveTests(safe);

    return true;
}

QString MainWindow::tmpPath()
{
    bool created = false;
    if (tmpDir == nullptr || !tmpDir->isValid() || !QDir(tmpDir->path()).exists())
    {
        delete tmpDir;
        tmpDir = new QTemporaryDir();
        if (!tmpDir->isValid())
        {
            LOG_ERR("Failed to create the temporary directory");
            log->error(tr("Temp File"), tr("Failed to create the temporary directory"));
            return QString();
        }
        created = true;
    }
    QString name;
    if (language == "C++")
        name = "sol." + Util::cppSuffix.first();
    else if (language == "Java")
        name = SettingsHelper::getJavaClassName() + "." + Util::javaSuffix.first();
    else if (language == "Python")
        name = "sol." + Util::pythonSuffix.first();
    else
    {
        log->error(tr("Temp File"), tr("Please set the language"));
        return "";
    }
    QString path = tmpDir->filePath(name);
    if (!Util::saveFile(path, editor->toPlainText(), tr("Temp File"), false, log))
        return QString();
    if (created && isUntitled())
        emit requestUpdateLanguageServerFilePath(this, path);
    return path;
}

QString MainWindow::filePathOrTmpPath()
{
    return isUntitled() ? tmpPath() : filePath;
}

void MainWindow::updateCompileCommand()
{
    bool ok = false;
    const auto command =
        QInputDialog::getText(this, tr("Set Compile Command"), tr("Custom compile command for this tab:"),
                              QLineEdit::Normal, compileCommand(), &ok);
    if (ok)
        customCompileCommand = command;
}

void MainWindow::updateTimeLimit()
{
    bool ok = false;
    const int limit = QInputDialog::getInt(this, tr("Set Time Limit"), tr("Custom time limit for this tab: (ms)"),
                                           timeLimit(), 1, 3600000, 1000, &ok);
    if (ok)
        customTimeLimit = limit;
}

bool MainWindow::isTextChanged() const
{
    if (isUntitled())
    {
        auto content = Util::readFile(SettingsManager::get(QString("%1/Template Path").arg(language)).toString(),
                                      tr("Read %1 Template").arg(language), log);
        if (content.isNull())
            return !editor->toPlainText().isEmpty();
        return editor->toPlainText() != content;
    }
    auto content = Util::readFile(filePath);

    if (content.isNull())
        return true;

    return editor->toPlainText() != content;
}

bool MainWindow::closeConfirm()
{
    LOG_INFO("Confirming to close this window");
    bool confirmed = !isTextChanged();
    if (!confirmed)
    {
        emit confirmTriggered(this);
        auto res = QMessageBox::warning(
            this, tr("Save changes"),
            tr("Save changes to [%1] before closing?").arg(isUntitled() ? tr("New File") : getFileName()),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
        if (res == QMessageBox::Save)
            confirmed = saveFile(AlwaysSave, tr("Save"), true);
        else if (res == QMessageBox::Discard)
            confirmed = true;
    }
    LOG_INFO(BOOL_INFO_OF(confirmed));
    return confirmed;
}

void MainWindow::on_clearMessagesButton_clicked()
{
    log->clear();
}

void MainWindow::on_changeLanguageButton_clicked()
{
    LOG_INFO("Window language change button requested");
    bool ok = false;
    int curr = 0;

    if (language == "C++")
        curr = 0;
    else if (language == "Java")
        curr = 1;
    else if (language == "Python")
        curr = 2;

    auto response = QInputDialog::getItem(this, tr("Set Tab language"), tr("Set the language to use in this Tab"),
                                          {"C++", "Java", "Python"}, curr, false, &ok);

    if (ok)
        setLanguage(response);
}

void MainWindow::onFileWatcherChanged(const QString &path)
{
    LOG_INFO(INFO_OF(path));

    emit editorTextChanged(this);

    auto currentText = editor->toPlainText();

    auto fileText = Util::readFile(path);

    if (!fileText.isNull())
    {
        if (fileText == savedText)
            return;

        if (fileText == currentText)
        {
            savedText = std::move(fileText);
            return;
        }

        if (savedText == currentText && SettingsHelper::isAutoLoadExternalChangesIfNoUnsavedModification())
        {
            loadFile(path);
            return;
        }

        if (!reloading && SettingsHelper::isAskForLoadingExternalChanges())
        {
            reloading = true;

            emit confirmTriggered(this);
            auto reload = QMessageBox::question(
                this, tr("Reload"), tr("[%1]\n\nhas been changed on disk.\nDo you want to reload it?").arg(filePath));

            reloading = false;

            if (reload == QMessageBox::StandardButton::Yes)
            {
                loadFile(path);
                return;
            }
        }
    }
}

void MainWindow::onTextChanged()
{
    if (SettingsHelper::isAutoSave() && SettingsHelper::getAutoSaveIntervalType() != "Without modification" &&
        (!autoSaveTimer->isActive() || SettingsHelper::getAutoSaveIntervalType() == "After the last modification"))
    {
        autoSaveTimer->start();
    }
    scheduleLiveCheck();
    emit editorTextChanged(this);
}

// ***************************** Live error checking ****************************

void MainWindow::scheduleLiveCheck(bool now)
{
    if (liveCheckTimer == nullptr || !SettingsHelper::isLiveCheckEnable() || language != "C++")
        return;
    if (now)
        liveCheckedText.clear(); // check again even if the text did not change (the underlines were cleared)
    liveCheckTimer->start(now ? 0 : SettingsHelper::getLiveCheckDelay());
}

void MainWindow::runLiveCheck()
{
    if (!SettingsHelper::isLiveCheckEnable() || language != "C++" || editor == nullptr)
        return;
    if (liveCheckProcess != nullptr && liveCheckProcess->state() != QProcess::NotRunning)
    {
        liveCheckTimer->start(300); // one check at a time: try again when it is done
        return;
    }
    const QString text = editor->toPlainText();
    if (text == liveCheckedText)
        return;

    QStringList args = QProcess::splitCommand(compileCommand());
    const QString program = args.isEmpty() ? QString("g++") : args.takeFirst();
    QString compiler = Util::resolveCompiler(program, SettingsHelper::getLiveCheckCompiler());
    if (compiler.isEmpty())
    {
        static bool asked = false; // ask once per session
        if (asked)
            return;
        asked = true;
        QMessageBox::information(this, tr("Live Error Checking"),
                                 tr("No C++ compiler was found for checking errors while you type.\nPlease choose "
                                    "g++ (with Homebrew: /opt/homebrew/bin/g++-15 or similar). It is remembered."));
        const QString path = QFileDialog::getOpenFileName(this, tr("Choose g++"), "/opt/homebrew/bin");
        if (path.isEmpty())
            return;
        SettingsHelper::setLiveCheckCompiler(path);
        compiler = path;
    }

    if (liveCheckDir == nullptr)
        liveCheckDir = new QTemporaryDir();
    if (!liveCheckDir->isValid())
        return;
    const QString source = liveCheckDir->filePath("live.cpp");
    QFile file(source);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    file.write(text.toUtf8());
    file.close();

    // Your own flags (-std=..., -D...), without output files
    QStringList checkArgs;
    for (int i = 0; i < args.size(); ++i)
    {
        if (args[i] == "-o")
        {
            ++i;
            continue;
        }
        if (args[i] == "-c" || args[i].startsWith("-o"))
            continue;
        checkArgs << args[i];
    }
    if (!isUntitled())
        checkArgs << "-I" + QFileInfo(filePath).absolutePath();
    checkArgs << "-fsyntax-only"
              << "-fdiagnostics-color=never" << source;

    if (liveCheckProcess == nullptr)
    {
        liveCheckProcess = new QProcess(this);
        liveCheckProcess->setProcessEnvironment(Util::compilerEnvironment());
        connect(liveCheckProcess, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
                &MainWindow::onLiveCheckFinished);
        connect(liveCheckProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                liveCheckStatus(tr("Could not start %1. Choose your g++ in Preferences > Extensions > Live Error "
                                   "Checking > Compiler (for Homebrew GCC: /opt/homebrew/bin/g++-15).")
                                    .arg(liveCheckProcess->program()),
                                true);
        });
    }
    if (compiler != liveCheckCompiler)
    {
        liveCheckCompiler = compiler;
        liveCheckStatus(tr("Checking errors while you type with %1.").arg(compiler), false);
    }
    liveCheckedText = text;
    liveCheckProcess->start(compiler, checkArgs);
}

void MainWindow::liveCheckStatus(const QString &message, bool problem)
{
    if (message == liveCheckLastStatus)
        return; // say it once
    liveCheckLastStatus = message;
    if (problem)
        log->warn(tr("Live Error Checking"), message, false);
    else
        log->info(tr("Live Error Checking"), message);
}

void MainWindow::onLiveCheckFinished()
{
    if (editor == nullptr || liveCheckProcess == nullptr)
        return;
    const QString output =
        QString::fromLocal8Bit(liveCheckProcess->readAllStandardError() + liveCheckProcess->readAllStandardOutput());
    if (language != "C++" || !SettingsHelper::isLiveCheckEnable())
        return;
    if (editor->toPlainText() != liveCheckedText)
    {
        scheduleLiveCheck(); // the code changed while checking
        return;
    }

    QStringList driverErrors;
    const auto diagnostics = Util::parseCompilerDiagnostics(output, "live.cpp", &driverErrors);
    if (!driverErrors.isEmpty())
        liveCheckStatus(tr("The compiler says: %1\nCheck your compile command or choose another compiler in "
                           "Preferences > Extensions > Live Error Checking.")
                            .arg(driverErrors.first()),
                        true);
    else if (liveCheckProcess->exitCode() != 0 && diagnostics.isEmpty())
        liveCheckStatus(tr("The compiler failed without a message I can show: %1").arg(output.left(300)), true);

    editor->clearSquiggle();
    int shown = 0;
    for (const auto &d : diagnostics)
    {
        if (shown >= 60)
            break;
        const QString blockText = editor->document()->findBlockByNumber(d.line - 1).text();
        const int column = std::min(d.column, static_cast<int>(blockText.size()));
        int end = column;
        while (end < blockText.size() && (blockText[end].isLetterOrNumber() || blockText[end] == '_'))
            ++end;
        if (end == column)
            end = std::max(column + 1, static_cast<int>(column == 0 ? blockText.size() : column + 1));

        QString tooltip = d.message;
        const QStringList fixes = Util::compileErrorHints(
            QString("live.cpp:%1:%2: error: %3").arg(d.line).arg(d.column + 1).arg(d.message), 2);
        for (const auto &fix : fixes)
            tooltip += "\n" + tr("Fix: %1").arg(fix);

        editor->addSquiggle(d.error ? Editor::CodeEditor::SeverityLevel::Error
                                    : Editor::CodeEditor::SeverityLevel::Warning,
                            {d.line, column}, {d.line, end}, tooltip);
        ++shown;
    }
    editor->highlightAllSquiggle();
}

// ***************************** Test generator and complexity ****************************

QPair<QStringList, QStringList> MainWindow::sampleTests() const
{
    QStringList inputs;
    QStringList outputs;
    const int total = testcases->count();
    const int count = sampleTestCount > 0 ? std::min(sampleTestCount, total) : total;
    for (int i = 0; i < count; ++i)
    {
        const QString input = testcases->input(i);
        if (input.trimmed().isEmpty() || input.size() > 5000)
            continue; // big tests are not samples
        inputs.push_back(input);
        outputs.push_back(testcases->expected(i));
    }
    return {inputs, outputs};
}

void MainWindow::showTestGenerator()
{
    if (language != "C++")
    {
        log->warn(tr("Test Generator"), tr("The test generator works with C++ files."), false);
        return;
    }
    if (generatorDialog != nullptr)
    {
        generatorDialog->show();
        generatorDialog->raise();
        generatorDialog->activateWindow();
        return;
    }
    const auto samples = sampleTests();
    Widgets::GeneratorContext context;
    context.problemName = problemName.isEmpty() ? getTabTitle(false, false) : problemName;
    context.sampleInputs = samples.first;
    context.sampleOutputs = samples.second;
    context.statement = problemStatement;
    context.statementFile = statementFile;
    context.compileCommand = compileCommand();
    context.userCode = editor->toPlainText();
    context.timeLimitMs = timeLimit();
    context.addToPanel = [this](const QList<QPair<QString, QString>> &tests) {
        // Replace an empty starter test, keep the samples
        if (testcases->count() == 1 && testcases->input(0).trimmed().isEmpty() &&
            testcases->expected(0).trimmed().isEmpty())
            testcases->clear();
        for (const auto &test : tests)
            testcases->addTestCase(test.first, test.second);
    };
    QPointer<MainWindow> self(this);
    context.notify = [self](const QString &message) {
        if (self)
            self->log->info(tr("Test Generator"), message);
    };
    auto add = context.addToPanel;
    context.addToPanel = [self, add](const QList<QPair<QString, QString>> &tests) {
        if (self) // the tab may have been closed while generating
            add(tests);
    };
    // A separate window (not owned by this tab) so it can keep working in the background
    generatorDialog = new Widgets::TestGeneratorDialog(context, nullptr);
    generatorDialog->setAttribute(Qt::WA_DeleteOnClose);
    generatorDialog->show();
}

void MainWindow::applyComplexityMode()
{
    const bool on = SettingsHelper::isComplexityEnable();
    if (on && complexityPanel == nullptr)
    {
        complexityPanel = new Widgets::ComplexityPanel(
            [this] {
                Widgets::ComplexityPanel::Context context;
                context.code = editor->toPlainText();
                context.language = language;
                context.compileCommand = compileCommand();
                context.sampleInputs = sampleTests().first;
                context.timeLimitMs = timeLimit();
                context.memoryLimitMb = memoryLimitMb > 0 ? memoryLimitMb : SettingsHelper::getComplexityMemoryLimit();
                return context;
            },
            messageTabs);
        messageTabs->addTab(complexityPanel, tr("Complexity"));
    }
    else if (!on && complexityPanel != nullptr)
    {
        // Free its memory (charts, results); a running analysis notices and stops
        messageTabs->setCurrentWidget(log);
        complexityPanel->stop();
        messageTabs->removeTab(messageTabs->indexOf(complexityPanel));
        complexityPanel->deleteLater();
        complexityPanel = nullptr;
    }
    messageTabs->tabBar()->setVisible(on);
    ui->compilerOut->setVisible(!on);
    if (complexityPanel != nullptr)
        complexityPanel->applySettings();
}

void MainWindow::updateCursorInfo()
{
    auto cursor = editor->textCursor();
    auto selection = cursor.selectedText();
    QString info;
    if (selection.isEmpty())
    {
        auto line = editor->document()->findBlockByNumber(cursor.blockNumber()).text();
        int column = cursor.columnNumber();
        int col = 0;
        for (int i = 0; i < column; ++i)
        {
            if (line[i] != '\t')
                ++col;
            else
                col += SettingsHelper::getTabWidth() - col % SettingsHelper::getTabWidth();
        }
        info = tr("Line %1, Column %2").arg(cursor.blockNumber() + 1).arg(col + 1);
    }
    else
    {
        int selectionStart = cursor.selectionStart();
        int selectionEnd = cursor.selectionEnd();
        cursor.setPosition(selectionStart);
        int lineStart = cursor.blockNumber();
        cursor.setPosition(selectionEnd);
        int lineEnd = cursor.blockNumber();
        int selectionLines = lineEnd - lineStart + 1;
        if (selectionLines > 1)
            info = tr("%1 lines, %2 characters selected").arg(selectionLines).arg(selection.length());
        else
            info = tr("%1 characters selected").arg(selection.length());
    }
    ui->cursorInfo->setText(info);
}

void MainWindow::updateChecker()
{
    delete checker;
    if (testcases->checkerType() == Core::Checker::Custom)
        checker = new Core::Checker(testcases->checkerText(), log, this);
    else
        checker = new Core::Checker(testcases->checkerType(), log, this);
    connect(checker, &Core::Checker::checkFinished, this, &MainWindow::onCheckFinished);
    checker->prepare();
}

QSplitter *MainWindow::getSplitter()
{
    return ui->splitter;
}

QSplitter *MainWindow::getRightSplitter()
{
    return ui->rightSplitter;
}

QString MainWindow::compileCommand() const
{
    if (customCompileCommand.isEmpty())
        return SettingsManager::get(QString("%1/Compile Command").arg(language)).toString();
    return customCompileCommand;
}

int MainWindow::timeLimit() const
{
    if (customTimeLimit == -1)
        return SettingsHelper::getDefaultTimeLimit();
    return customTimeLimit;
}

void MainWindow::updateCompileAndRunButtons() const
{
    if (language == "Python")
    {
        ui->runOnly->show();
        ui->compile->hide();
        ui->run->hide();
    }
    else
    {
        if (SettingsHelper::isShowCompileAndRunOnly())
        {
            ui->run->show();
            ui->runOnly->hide();
            ui->compile->hide();
        }
        else
        {
            ui->run->show();
            ui->runOnly->show();
            ui->compile->show();
        }
    }
}

void MainWindow::hideEvent(QHideEvent *event)
{
    if (event->spontaneous())
    {
        QWidget::hideEvent(event);
        return;
    }

    if (SettingsHelper::isToggleStopwatchOnTabSwitch() && stopwatch->isRunning())
        stopwatch->pause();

    QWidget::hideEvent(event);
}

void MainWindow::showEvent(QShowEvent *event)
{
    if (event->spontaneous())
    {
        QWidget::showEvent(event);
        return;
    }

    if (SettingsHelper::isToggleStopwatchOnTabSwitch() && !stopwatch->isRunning())
        stopwatch->start();

    QWidget::showEvent(event);
}

// -------------------- COMPILER SLOTS ---------------------------

void MainWindow::onCompilationStarted()
{
    log->info(tr("Compiler"), tr("Compilation has started"));
}

void MainWindow::onCompilationFinished(const QString &warning)
{
    if (language != "Python")
    {
        log->info(tr("Compiler"), tr("Compilation has finished"));
        if (!warning.trimmed().isEmpty())
        {
            log->warn(tr("Compile Warnings"), warning);
        }
    }

    if (afterCompile == Run)
    {
        run();
    }
    else if (afterCompile == RunDetached)
    {
        if (SettingsHelper::isSaveFileOnExecution())
            saveFile(IgnoreUntitled, tr("Runner"), true);

        killProcesses();

        if (!QStringList({"C++", "Java", "Python"}).contains(language))
        {
            log->warn(tr("Runner"), tr("Wrong language, please set the language"));
            return;
        }

        detachedRunner = new Core::Runner(-1);
        connect(detachedRunner, &Core::Runner::runStarted, this, &MainWindow::onRunStarted);
        connect(detachedRunner, &Core::Runner::failedToStartRun, this, &MainWindow::onFailedToStartRun);
        connect(detachedRunner, &Core::Runner::runKilled, this, &MainWindow::onRunKilled);
        detachedRunner->runDetached(tmpPath(), filePath, language,
                                    SettingsManager::get(QString("%1/Run Command").arg(language)).toString(),
                                    SettingsManager::get(QString("%1/Run Arguments").arg(language)).toString());
    }
}

void MainWindow::onCompilationErrorOccurred(const QString &error)
{
    log->error(tr("Compiler"), tr("Error occurred while compiling"));
    if (!error.trimmed().isEmpty())
    {
        log->error(tr("Compile Errors"), error);
        if (language == "C++" && SettingsHelper::isCompileHintsEnable())
        {
            for (const auto &hint : Util::compileErrorHints(error))
                log->info(tr("Fix hint"), hint);
        }
        if (language == "Java" && error.contains("public class"))
        {
            log->warn(
                tr("Compile Errors"),
                tr("Have you set a proper name for the main class in your solution? If not, you can set it at %1.")
                    .arg(SettingsHelper::pathOfJavaClassName()),
                false);
        }
    }
}

void MainWindow::onCompilationFailed(const QString &reason)
{
    log->error(tr("Compiler"), tr("Failed to start compilation: %1").arg(reason), false);
}

void MainWindow::onCompilationKilled()
{
    log->error(tr("Compiler"), tr("Compilation is killed"));
}

// --------------------- RUNNER SLOTS ----------------------------

QString MainWindow::getRunnerHead(int index)
{
    if (index == -1)
        return tr("Detached Runner");
    return tr("Runner[%1]").arg(index + 1);
}

void MainWindow::onRunStarted(int index)
{
    log->info(getRunnerHead(index), tr("Execution has started"));
}

void MainWindow::onRunFinished(int index, const QString &out, const QString &err, int exitCode, qint64 timeUsed,
                               bool tle)
{
    auto head = getRunnerHead(index);

    if (exitCode == 0)
    {
        log->info(head, tr("Execution for test case #%1 has finished in %2ms").arg(index + 1).arg(timeUsed));

        if ((!out.isEmpty() && !testcases->expected(index).isEmpty()) ||
            (SettingsHelper::isCheckOnTestcasesWithEmptyOutput() && exitCode == 0))
            checker->requestCheck(index, testcases->input(index), out, testcases->expected(index));
    }

    else
    {
        if (tle)
        {
            log->warn(head, tr("Time Limit Exceeded"));
            testcases->setVerdict(index, Widgets::TestCase::TLE);
        }
        else
            testcases->setVerdict(index, Widgets::TestCase::RE);

        log->error(head, tr("Execution for test case #%1 has finished with non-zero exitcode %2 in %3ms")
                             .arg(index + 1)
                             .arg(exitCode)
                             .arg(timeUsed));
    }

    if (!err.trimmed().isEmpty())
        log->error(head + tr("/stderr"), err);
    testcases->setOutput(index, out);
}

void MainWindow::onFailedToStartRun(int index, const QString &error)
{
    log->error(getRunnerHead(index), error, false);
}

void MainWindow::onRunOutputLimitExceeded(int index, const QString &type)
{
    log->warn(
        getRunnerHead(index),
        tr("The %1 of the process running on the testcase #%2 contains more than %3 characters, which is longer "
           "than the output length limit, so the process is killed. You can change the output length limit at %4.")
            .arg(type)
            .arg(index + 1)
            .arg(SettingsHelper::getOutputLengthLimit())
            .arg(SettingsHelper::pathOfOutputLengthLimit()),
        false);
}

void MainWindow::onRunKilled(int index)
{
    log->error(getRunnerHead(index),
               tr("%1 has been killed")
                   .arg(index == -1 ? tr("Detached runner") : tr("Runner for testcase #%1").arg(index + 1)));
}
