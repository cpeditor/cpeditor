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

#ifndef WIDGETS_TESTGENERATORDIALOG_HPP
#define WIDGETS_TESTGENERATORDIALOG_HPP

#include "Util/TestGenerator.hpp"
#include <QDialog>
#include <QImage>
#include <QList>
#include <QMap>
#include <QPair>
#include <QSet>
#include <QTemporaryDir>
#include <functional>
#include <memory>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTabWidget;
class QTextBrowser;

namespace Widgets
{
struct GeneratorContext
{
    QString problemName;
    QStringList sampleInputs;
    QStringList sampleOutputs;
    QString statement;      // from Competitive Companion or an imported PDF / text file
    QString statementFile;  // an imported PDF or image: a picture of it can be sent to the AI
    QString compileCommand; // C++ compile command from Preferences
    QString userCode;       // the code in the editor (only run locally, never sent)
    int timeLimitMs = 2000;
    std::function<void(const QList<QPair<QString, QString>> &)> addToPanel;
    std::function<void(const QString &)> notify; // a message in the Messages panel
};

class TestGeneratorDialog : public QDialog
{
  public:
    TestGeneratorDialog(GeneratorContext context, QWidget *parent = nullptr);

    void reject() override;
    bool isRunning() const
    {
        return running;
    }

  private:
    QString provider() const;
    bool inputsFromAi() const;
    QString expectedFrom() const;
    void loadModels();
    bool updateKeyStatus();
    void fillProviders(const QString &select);
    void updateProviderUi();
    QString editCustomProvider(const QString &id); // empty id: add a new one; returns the id, empty if cancelled
    void chooseBackups();
    bool nextAiChoice(QString *provider, QString *key, QString *model, QSet<QString> *tried, bool lighter,
                      bool otherServices);
    static QByteArray pngOf(QImage image);
    void loadPhoto();
    void updatePhotoLabel(const QString &name);
    void ask();
    void buildConstraintsForm(QWidget *box);
    bool readConstraints(Util::Constraints *constraints);
    void generate();
    void generateTests();
    void log(const QString &message);
    void setRunning(bool running);
    QString askAi(QString *reference, QString *generator);
    bool verifyReference(const QString &binary, QString *failure);
    bool compile(const QString &code, const QString &name, QString *binary);
    bool exportFiles(const QList<QPair<QString, QString>> &tests);

    GeneratorContext ctx;
    Util::InputFormat format;
    Util::Constraints guessed;
    std::unique_ptr<QTemporaryDir> work;

    QLabel *formatLabel = nullptr;
    QMap<QString, QPair<QLineEdit *, QLineEdit *>> valueEdits;
    QMap<QString, QPair<QLineEdit *, QLineEdit *>> lengthEdits;
    QMap<QString, QLineEdit *> alphabetEdits;
    QLineEdit *testsLo = nullptr, *testsHi = nullptr;
    QComboBox *sumVariable = nullptr;
    QLineEdit *sumLimit = nullptr;

    QMap<Util::Shape, QCheckBox *> shapeBoxes;
    QSpinBox *countBox = nullptr;
    QTabWidget *tabs = nullptr;
    QComboBox *localExpected = nullptr;
    QComboBox *providerBox = nullptr, *modelBox = nullptr, *aiInputs = nullptr;
    QLabel *keyStatus = nullptr, *photoLabel = nullptr, *backupLabel = nullptr, *photoNote = nullptr;
    QPushButton *editProvider = nullptr, *removeProvider = nullptr;
    QPlainTextEdit *statementEdit = nullptr;
    QLineEdit *questionEdit = nullptr;
    QPushButton *askButton = nullptr;
    QCheckBox *includeStatement = nullptr, *includePhoto = nullptr, *includeCode = nullptr;
    QTextBrowser *answerView = nullptr;
    QString photoFile; // a picture or PDF of the statement (read only when it is sent)
    QByteArray photo;  // PNG
    QComboBox *destination = nullptr;
    QWidget *filesBox = nullptr;
    QLineEdit *folderEdit = nullptr, *nameEdit = nullptr, *inExtEdit = nullptr, *outExtEdit = nullptr;
    QSpinBox *startBox = nullptr, *digitsBox = nullptr;
    QCheckBox *zipBox = nullptr;

    QProgressBar *progress = nullptr;
    QPlainTextEdit *logView = nullptr;
    QPushButton *generateButton = nullptr, *stopButton = nullptr;

    QString lastCompileErrors;
    bool running = false;
    bool stopRequested = false;
};
} // namespace Widgets

#endif // WIDGETS_TESTGENERATORDIALOG_HPP
