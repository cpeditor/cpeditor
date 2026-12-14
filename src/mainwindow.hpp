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

#ifndef MAINWINDOW_HPP
#define MAINWINDOW_HPP

#include "Widgets/TestCase.hpp"
#include <QMainWindow>
#include <QPointer>

class AppWindow;
class MessageLogger;
namespace Editor
{
class CodeEditor;
class FakeVimCommands;
} // namespace Editor
class QFileSystemWatcher;
class QProcess;
class QPushButton;
class QTabWidget;
class QSplitter;
class QTemporaryDir;

QT_BEGIN_NAMESPACE namespace Ui
{
    class MainWindow;
}
QT_END_NAMESPACE

namespace Core
{
class Checker;
class Compiler;
class Runner;
} // namespace Core

namespace Extensions
{
class CFTool;
struct CompanionData;
} // namespace Extensions

namespace Widgets
{
class ComplexityPanel;
class TestGeneratorDialog;
} // namespace Widgets

namespace FakeVim
{
namespace Internal
{
class FakeVimHandler;
}
} // namespace FakeVim
namespace Widgets
{
class TestCases;
class Stopwatch;
class StressTesting;
} // namespace Widgets

class MainWindow : public QMainWindow
{
    Q_OBJECT

  public:
    struct EditorStatus
    {
        qint64 timestamp = 0; // MSecsSinceEpoch when the status was recorded

        bool isLanguageSet{};
        QString filePath, savedText, problemURL, editorText, language, customCompileCommand;
        int editorCursor{}, editorAnchor{}, horizontalScrollBarValue{}, verticalScrollbarValue{}, untitledIndex{},
            checkerIndex{}, customTimeLimit{};
        QStringList input, expected, customCheckers;
        QVariantList testcasesIsShow; // This can't be renamed to "isChecked" because that's not compatible
        QVariantList testCaseSplitterStates;

        EditorStatus() = default;

        explicit EditorStatus(const QMap<QString, QVariant> &status);

        QMap<QString, QVariant> toMap() const;
    };

    explicit MainWindow(int index, AppWindow *parent);
    explicit MainWindow(const QString &fileOpen, int index, AppWindow *parent);
    explicit MainWindow(const EditorStatus &status, bool duplicate, int index, AppWindow *parent);
    ~MainWindow() override;

    int getUntitledIndex() const;
    QString getFileName() const;
    QString getFilePath() const;
    QString getProblemURL() const;
    QString getCompleteTitle() const;
    QString getTabTitle(bool complete, bool star, int removeLength = 0);
    QString compileCommand() const;
    Editor::CodeEditor *getEditor() const;
    Core::Checker *getChecker() const;
    Widgets::TestCases *getTestCases() const;

    bool isUntitled() const;

    void setProblemURL(const QString &url);
    void setUntitledIndex(int index);
    void setCursorPositionFromTemplate(const QString &templateName);

    EditorStatus toStatus() const;
    void loadStatus(const EditorStatus &status, bool duplicate = false);

    bool save(bool force, const QString &head, bool safe = true);
    void saveAs();

    bool isTextChanged() const;
    bool closeConfirm();

    void killProcesses();
    void detachedExecution();
    void compileOnly();
    void runOnly();
    void compileAndRun();
    void formatSource(bool selectionOnly, bool logOnNoChange);

    void applyCompanion(const Extensions::CompanionData &data);

    void setLanguage(const QString &lang);
    QString getLanguage();
    void applySettings(const QString &pagePath);

    MessageLogger *getLogger();
    QSplitter *getSplitter();
    QSplitter *getRightSplitter();

    void insertText(const QString &text);

    void setViewMode(const QString &mode);
    QString tmpPath();

    /**
     * @brief get the file path of a titled path, get the tmp path of an untitled path
     */
    QString filePathOrTmpPath();

    /**
     * @brief ask the user for the new compile command for this tab
     */
    void updateCompileCommand();

    /**
     * @brief ask the user for the new time limit for this tab
     */
    void updateTimeLimit();

    void showStressTesting();

    int timeLimit() const;

    /**
     * @brief check the code for errors with the compiler (-fsyntax-only) after a pause in typing
     * @param now check right away instead of after the delay
     */
    void scheduleLiveCheck(bool now = false);

    void showTestGenerator();

  private slots:
    void onCompilationStarted();
    void onCompilationFinished(const QString &warning);
    void onCompilationErrorOccurred(const QString &error);
    void onCompilationFailed(const QString &reason);
    void onCompilationKilled();

    void onRunStarted(int index);
    void onRunFinished(int index, const QString &out, const QString &err, int exitCode, qint64 timeUsed, bool tle);
    void onFailedToStartRun(int index, const QString &error);
    void onRunOutputLimitExceeded(int index, const QString &type);
    void onRunKilled(int index);

    void onFileWatcherChanged(const QString &);
    void onTextChanged();
    void updateCursorInfo();
    void updateChecker();
    void runTestCase(int index);

    void onCheckFinished(int index, Widgets::TestCase::Verdict verdict);
    // UI Slots

    void on_compile_clicked();

    void on_runOnly_clicked();

    void on_run_clicked();

    void on_clearMessagesButton_clicked();

    void on_changeLanguageButton_clicked();

  signals:
    void editorFileChanged();
    void requestUpdateLanguageServerFilePath(MainWindow *window, const QString &path);
    void editorTextChanged(MainWindow *window);
    void confirmTriggered(MainWindow *widget);
    void requestToastMessage(const QString &head, const QString &body);
    void editorLanguageChanged(MainWindow *window);
    void compileOrRunTriggered();
    void fileSaved(MainWindow *window);

  private:
    enum SaveMode
    {
        IgnoreUntitled, // save only when filePath is not empty
        AutoSave,       // basically the same as IgnoreUntitled, only different in auto-format
        AlwaysSave,     // save to filePath if it's not empty, otherwise ask for new path
        SaveAs,         // ask for new path no matter filePath is empty or not
    };
    enum AfterCompile
    {
        Nothing,
        Run,
        RunDetached
    };

    Ui::MainWindow *ui;
    Editor::CodeEditor *editor;
    QString language;
    bool isLanguageSet = false;

    Core::Compiler *compiler = nullptr;
    QVector<Core::Runner *> runner;
    Core::Checker *checker = nullptr;
    Core::Runner *detachedRunner = nullptr;
    QTemporaryDir *tmpDir = nullptr;
    AfterCompile afterCompile = Nothing;

    MessageLogger *log = nullptr;

    AppWindow *appWindow = nullptr;

    int untitledIndex;
    QString problemURL;
    QString problemName; // from Competitive Companion, for short tab names
    QString filePath;
    QString savedText;
    QString cftoolPath;
    QFileSystemWatcher *fileWatcher;

    std::atomic<bool> reloading;
    std::atomic<bool> killingProcesses;

    QPushButton *submitToCodeforces = nullptr;
    Extensions::CFTool *cftool = nullptr;

    Widgets::TestCases *testcases = nullptr;
    Widgets::Stopwatch *stopwatch = nullptr;
    Widgets::StressTesting *stressTesting = nullptr;

    QTimer *autoSaveTimer = nullptr;

    // Live error checking (the compiler with -fsyntax-only)
    QTimer *liveCheckTimer = nullptr;
    QProcess *liveCheckProcess = nullptr;
    QTemporaryDir *liveCheckDir = nullptr;
    QString liveCheckedText;
    QString liveCheckCompiler;   // the compiler in use, told once in Messages
    QString liveCheckLastStatus; // the last message, not repeated
    void runLiveCheck();
    void liveCheckStatus(const QString &message, bool problem);
    void onLiveCheckFinished();

    // Test generator and complexity tool
    QTabWidget *messageTabs = nullptr;
    Widgets::ComplexityPanel *complexityPanel = nullptr;
    QPointer<Widgets::TestGeneratorDialog> generatorDialog;
    QString problemStatement; // from Competitive Companion or an imported PDF / text file
    QString statementFile;    // an imported PDF or image
    int memoryLimitMb = 0;    // from Competitive Companion, 0: the setting
    int sampleTestCount = -1; // the number of sample tests from Competitive Companion, -1: unknown
    void applyComplexityMode();
    // The sample tests (not the generated ones): (inputs, expected outputs)
    QPair<QStringList, QStringList> sampleTests() const;

    int customTimeLimit = -1;     // the custom time limit for this tab, -1 represents for the same as settings
    QString customCompileCommand; // the custom compile command for this tab, empty represents for the same as settings

    FakeVim::Internal::FakeVimHandler *fakevimHandler = nullptr;

    void setEditor();
    void compile();
    void run();
    void run(int index);
    void loadTests();
    void saveTests(bool safe);
    void setCFToolUI();
    void removeCFToolUI(); // Delete cftool&submitToCodeforces pointers, and remove the button from ui
    void setFilePath(QString path, bool updateBinder = true);
    void setText(const QString &text, bool keep = false);
    void updateWatcher();
    void loadFile(const QString &loadPath);
    bool saveFile(SaveMode mode, const QString &head, bool safe);
    void performCompileAndRunDiagonistics();
    static QString getRunnerHead(int index);
    void updateCompileAndRunButtons() const;
    void setStopwatch();

    virtual void hideEvent(QHideEvent *event) override;
    virtual void showEvent(QShowEvent *event) override;
    friend class Editor::FakeVimCommands;
};
#endif // MAINWINDOW_HPP
