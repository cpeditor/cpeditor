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

#include "Widgets/TestGeneratorDialog.hpp"
#include "Settings/SettingsManager.hpp"
#include "Util/AiClient.hpp"
#include "Util/MacTextExtract.hpp"
#include "Util/ProgramRunner.hpp"
#include "Widgets/AiPermission.hpp"
#include "generated/SettingsHelper.hpp"
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace Widgets
{
namespace
{

const QList<Util::Shape> &allShapes()
{
    static const QList<Util::Shape> shapes = {Util::Shape::Smallest, Util::Shape::Largest,       Util::Shape::AllEqual,
                                              Util::Shape::Sorted,   Util::Shape::ReverseSorted, Util::Shape::ManyTiny,
                                              Util::Shape::Random};
    return shapes;
}

// The kind passed to an AI generator program (argv[2])
QString kindArgument(Util::Shape shape)
{
    switch (shape)
    {
    case Util::Shape::Smallest:
        return "smallest";
    case Util::Shape::Largest:
        return "largest";
    case Util::Shape::AllEqual:
        return "equal";
    case Util::Shape::Sorted:
        return "sorted";
    case Util::Shape::ReverseSorted:
        return "reverse";
    case Util::Shape::ManyTiny:
        return "tiny";
    case Util::Shape::Random:
        return "random";
    }
    return "random";
}

bool shapeSetting(Util::Shape shape)
{
    switch (shape)
    {
    case Util::Shape::Smallest:
        return SettingsHelper::isTestGeneratorSmallest();
    case Util::Shape::Largest:
        return SettingsHelper::isTestGeneratorLargest();
    case Util::Shape::AllEqual:
        return SettingsHelper::isTestGeneratorAllEqual();
    case Util::Shape::Sorted:
        return SettingsHelper::isTestGeneratorSorted();
    case Util::Shape::ReverseSorted:
        return SettingsHelper::isTestGeneratorReverseSorted();
    case Util::Shape::ManyTiny:
        return SettingsHelper::isTestGeneratorManyTiny();
    case Util::Shape::Random:
        return SettingsHelper::isTestGeneratorRandom();
    }
    return true;
}

void saveShapeSetting(Util::Shape shape, bool on)
{
    switch (shape)
    {
    case Util::Shape::Smallest:
        SettingsHelper::setTestGeneratorSmallest(on);
        break;
    case Util::Shape::Largest:
        SettingsHelper::setTestGeneratorLargest(on);
        break;
    case Util::Shape::AllEqual:
        SettingsHelper::setTestGeneratorAllEqual(on);
        break;
    case Util::Shape::Sorted:
        SettingsHelper::setTestGeneratorSorted(on);
        break;
    case Util::Shape::ReverseSorted:
        SettingsHelper::setTestGeneratorReverseSorted(on);
        break;
    case Util::Shape::ManyTiny:
        SettingsHelper::setTestGeneratorManyTiny(on);
        break;
    case Util::Shape::Random:
        SettingsHelper::setTestGeneratorRandom(on);
        break;
    }
}

const char *const SYSTEM_PROMPT = R"(You are an expert competitive programmer.
Reply with exactly two C++17 code blocks and nothing else.

Block 1 starts with the line `// REFERENCE`. It is a correct and efficient solution that reads the input from standard input and prints the answer to standard output in exactly the required format.

Block 2 starts with the line `// GENERATOR`. It prints ONE valid test input to standard output. It reads two command-line arguments: argv[1] is a seed (integer) and argv[2] is a kind: smallest, largest, equal, sorted, reverse, tiny or random. Seed std::mt19937_64 with the seed.
- Every constraint and guarantee of the statement must hold: ranges, sums over test cases, distinct values, permutations, trees, connected graphs, an answer that exists, and so on.
- smallest: minimum sizes and values. largest: maximum sizes and the biggest values. equal: all values equal. sorted / reverse: sorted increasing / decreasing where it makes sense. tiny: the maximum number of test cases, each as small as possible (one test case if there is only one). random: small random sizes (about 10) so a wrong answer is easy to read.
- Do not read any input. Use only the C++ standard library. No files, no network, no system calls.)";

QString bytesText(qint64 bytes)
{
    if (bytes >= 1024 * 1024)
        return QString::number(bytes / (1024.0 * 1024.0), 'f', 1) + " MB";
    if (bytes >= 1024)
        return QString::number(bytes / 1024.0, 'f', 0) + " KB";
    return QString::number(bytes) + " B";
}

QString sampleBlock(const QStringList &inputs, const QStringList &outputs)
{
    QString text;
    for (int i = 0; i < inputs.size(); ++i)
    {
        text += QString("Sample input %1:\n%2\n").arg(i + 1).arg(inputs[i].trimmed());
        if (i < outputs.size() && !outputs[i].trimmed().isEmpty())
            text += QString("Sample output %1:\n%2\n").arg(i + 1).arg(outputs[i].trimmed());
        text += '\n';
    }
    return text;
}
} // namespace

TestGeneratorDialog::TestGeneratorDialog(GeneratorContext context, QWidget *parent)
    : QDialog(parent), ctx(std::move(context))
{
    setWindowTitle(tr("Generate Tests") + (ctx.problemName.isEmpty() ? QString() : " - " + ctx.problemName));
    resize(680, 860);

    QStringList inputs;
    for (const auto &input : ctx.sampleInputs)
    {
        if (!input.trimmed().isEmpty())
            inputs.push_back(input);
    }
    format = Util::inferFormat(inputs);
    guessed = Util::guessConstraints(format, inputs);
    auto *layout = new QVBoxLayout(this);
    tabs = new QTabWidget(this);
    layout->addWidget(tabs, 1);

    // ---- Local tab: everything on this Mac
    auto *localTab = new QWidget(tabs);
    auto *localLayout = new QVBoxLayout(localTab);
    formatLabel = new QLabel(localTab);
    formatLabel->setWordWrap(true);
    formatLabel->setTextFormat(Qt::RichText);
    if (format.isValid())
        formatLabel->setText(tr("<b>Input format:</b> %1").arg(format.describe().toHtmlEscaped()));
    else if (inputs.isEmpty())
        formatLabel->setText(tr("<b>No sample input.</b> Add a sample test first, or use the AI tab."));
    else
        formatLabel->setText(tr("<b>The input format could not be worked out from the samples.</b> Use the AI tab."));
    localLayout->addWidget(formatLabel);

    auto *constraintsGroup =
        new QGroupBox(tr("Constraints (from the samples: check them against the statement)"), localTab);
    auto *scroll = new QScrollArea(constraintsGroup);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *formWidget = new QWidget(scroll);
    buildConstraintsForm(formWidget);
    scroll->setWidget(formWidget);
    scroll->setMinimumHeight(std::min(260, formWidget->sizeHint().height() + 8));
    auto *constraintsLayout = new QVBoxLayout(constraintsGroup);
    constraintsLayout->addWidget(scroll);
    auto *hint = new QLabel(tr("Write 1e9, 10^9, 2*10^5 or a variable such as n or n-1."), constraintsGroup);
    hint->setStyleSheet("color: gray;");
    constraintsLayout->addWidget(hint);
    constraintsGroup->setEnabled(format.isValid());
    localLayout->addWidget(constraintsGroup, 1);

    auto *localForm = new QFormLayout();
    localExpected = new QComboBox(localTab);
    localExpected->addItem(tr("My current code (not checked: copies its output)"), "mine");
    localExpected->addItem(tr("Leave empty"), "none");
    localForm->addRow(tr("Expected output from:"), localExpected);
    localLayout->addLayout(localForm);
    tabs->addTab(localTab, tr("Local"));

    // ---- AI tab: a reference solution (checked on the samples) and a smart generator
    auto *aiTab = new QWidget(tabs);
    auto *aiLayout = new QVBoxLayout(aiTab);
    auto *aiForm = new QFormLayout();

    auto *providerRow = new QHBoxLayout();
    providerBox = new QComboBox(aiTab);
    fillProviders(Util::currentAiProvider());
    auto *addProvider = new QPushButton("+", aiTab);
    addProvider->setToolTip(tr("Add your own AI service: any OpenAI-compatible URL and key\n"
                               "(NVIDIA, Cloudflare, OpenRouter, Mistral, DeepSeek, Kimi, Qwen...)"));
    addProvider->setMaximumWidth(30);
    editProvider = new QPushButton(tr("Edit..."), aiTab);
    editProvider->setToolTip(tr("Change the URL, model, photo support or key of this custom service"));
    removeProvider = new QPushButton(QString::fromUtf8("−"), aiTab);
    removeProvider->setToolTip(tr("Remove this custom service and its key"));
    removeProvider->setMaximumWidth(30);
    modelBox = new QComboBox(aiTab);
    modelBox->setEditable(true);
    modelBox->setMinimumWidth(200);
    modelBox->setToolTip(tr("Type any model name, or click ↻ to list the models of your key"));
    auto *refreshModels = new QPushButton(QString::fromUtf8("↻"), aiTab);
    refreshModels->setToolTip(tr("List the models this key can use"));
    refreshModels->setMaximumWidth(36);
    auto *serviceRow = new QHBoxLayout();
    serviceRow->addWidget(providerBox, 1);
    serviceRow->addWidget(addProvider);
    serviceRow->addWidget(editProvider);
    serviceRow->addWidget(removeProvider);
    aiForm->addRow(tr("Service:"), serviceRow);
    providerRow->addWidget(modelBox, 1);
    providerRow->addWidget(refreshModels);
    aiForm->addRow(tr("Model:"), providerRow);

    auto *backupRow = new QHBoxLayout();
    backupLabel = new QLabel(aiTab);
    backupLabel->setWordWrap(true);
    backupLabel->setToolTip(tr("When the free limit of the model is reached, these models are tried in order, then "
                               "the other services you have a key for"));
    auto *chooseBackup = new QPushButton(tr("Choose..."), aiTab);
    backupRow->addWidget(backupLabel, 1);
    backupRow->addWidget(chooseBackup);
    aiForm->addRow(tr("If limited, use:"), backupRow);

    auto *keyRow = new QHBoxLayout();
    keyStatus = new QLabel(aiTab);
    keyStatus->setOpenExternalLinks(true);
    keyStatus->setTextFormat(Qt::RichText);
    auto *setKey = new QPushButton(tr("Set Key..."), aiTab);
    auto *forgetKey = new QPushButton(tr("Forget Key"), aiTab);
    keyRow->addWidget(keyStatus, 1);
    keyRow->addWidget(setKey);
    keyRow->addWidget(forgetKey);
    aiForm->addRow(tr("API key:"), keyRow);
    aiLayout->addLayout(aiForm);

    aiLayout->addWidget(new QLabel(tr("Statement (sent to the AI; edit it if needed):"), aiTab));
    statementEdit = new QPlainTextEdit(ctx.statement.trimmed(), aiTab);
    statementEdit->setPlaceholderText(tr("Paste the problem statement here, or attach a photo of it."));
    statementEdit->setMinimumHeight(90);
    aiLayout->addWidget(statementEdit, 1);

    auto *photoRow = new QHBoxLayout();
    auto *attachPhoto = new QPushButton(tr("Attach Photo..."), aiTab);
    auto *pastePhoto = new QPushButton(tr("Paste Photo"), aiTab);
    pastePhoto->setToolTip(tr("Paste a screenshot you copied (Cmd+Ctrl+Shift+4)"));
    auto *removePhoto = new QPushButton(tr("Remove"), aiTab);
    photoLabel = new QLabel(aiTab);
    photoLabel->setStyleSheet("color: gray;");
    photoRow->addWidget(attachPhoto);
    photoRow->addWidget(pastePhoto);
    photoRow->addWidget(removePhoto);
    photoRow->addWidget(photoLabel, 1);
    aiLayout->addLayout(photoRow);
    photoNote = new QLabel(tr("This model cannot read photos: only the text is sent (mark the service as reading "
                              "photos in Edit... if it can)."),
                           aiTab);
    photoNote->setWordWrap(true);
    photoNote->setStyleSheet("color: #d08770;");
    aiLayout->addWidget(photoNote);

    auto *aiOptions = new QFormLayout();
    aiInputs = new QComboBox(aiTab);
    aiInputs->addItem(tr("AI generator program (trees, permutations, graphs...; runs here, sandboxed)"), "ai");
    aiInputs->addItem(tr("Built-in generator (constraints from the Local tab)"), "local");
    aiOptions->addRow(tr("Inputs from:"), aiInputs);
    aiOptions->addRow(tr("Expected output:"),
                      new QLabel(tr("the AI's solution, used only if it passes every sample"), aiTab));
    aiLayout->addLayout(aiOptions);

    // Ask a question (with the photo)
    auto *askGroup = new QGroupBox(tr("Ask the AI"), aiTab);
    auto *askLayout = new QVBoxLayout(askGroup);
    auto *askRow = new QHBoxLayout();
    questionEdit = new QLineEdit(askGroup);
    questionEdit->setPlaceholderText(tr("e.g. What are the edge cases? Explain the sample. Why is my code wrong?"));
    askButton = new QPushButton(tr("Ask"), askGroup);
    askRow->addWidget(questionEdit, 1);
    askRow->addWidget(askButton);
    askLayout->addLayout(askRow);
    auto *includeRow = new QHBoxLayout();
    includeStatement = new QCheckBox(tr("statement"), askGroup);
    includeStatement->setChecked(true);
    includePhoto = new QCheckBox(tr("photo"), askGroup);
    includePhoto->setChecked(true);
    includeCode = new QCheckBox(tr("my code"), askGroup);
    includeRow->addWidget(new QLabel(tr("Send:"), askGroup));
    includeRow->addWidget(includeStatement);
    includeRow->addWidget(includePhoto);
    includeRow->addWidget(includeCode);
    includeRow->addStretch();
    askLayout->addLayout(includeRow);
    answerView = new QTextBrowser(askGroup);
    answerView->setOpenExternalLinks(true);
    answerView->setVisible(false);
    answerView->setMinimumHeight(140);
    askLayout->addWidget(answerView, 1);
    aiLayout->addWidget(askGroup, 1);
    tabs->addTab(aiTab, tr("AI"));

    connect(providerBox, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        SettingsManager::set("AI/Provider", provider());
        loadModels();
        updateKeyStatus();
        updateProviderUi();
    });
    connect(modelBox, &QComboBox::currentTextChanged, this, [this](const QString &model) {
        if (!model.trimmed().isEmpty())
            Util::setCurrentAiModel(provider(), model.trimmed());
        updateProviderUi();
    });
    connect(addProvider, &QPushButton::clicked, this, [this] {
        const QString id = editCustomProvider(QString());
        if (!id.isEmpty())
            fillProviders(id);
    });
    connect(editProvider, &QPushButton::clicked, this, [this] {
        const QString id = editCustomProvider(provider());
        if (!id.isEmpty())
            fillProviders(id);
    });
    connect(removeProvider, &QPushButton::clicked, this, [this] {
        const auto info = Util::aiProvider(provider());
        if (!info.custom ||
            QMessageBox::question(this, tr("Remove Service"), tr("Remove %1 and its key?").arg(info.name)) !=
                QMessageBox::Yes)
            return;
        Util::removeAiKey(info.id);
        Util::removeCustomAiProvider(info.id);
        fillProviders("Gemini");
        log(tr("%1 was removed.").arg(info.name));
    });
    connect(chooseBackup, &QPushButton::clicked, this, [this] { chooseBackups(); });
    connect(refreshModels, &QPushButton::clicked, this, [this] {
        const QString key = aiKey(this, provider());
        updateKeyStatus();
        if (key.isEmpty())
            return;
        log(tr("Listing the models of %1...").arg(Util::aiProvider(provider()).name));
        const QStringList models = Util::listAiModels(provider(), key);
        if (models.isEmpty())
        {
            log(tr("Could not list the models (check the key and the internet)."));
            return;
        }
        const QString current = modelBox->currentText().trimmed();
        modelBox->clear();
        modelBox->addItems(models);
        QString pick = models.contains(current) ? current : Util::pickAiModel(provider(), models, false);
        if (pick.isEmpty())
            pick = current.isEmpty() ? models.first() : current;
        modelBox->setCurrentText(pick);
        log(tr("%1 models found.").arg(models.size()));
    });
    connect(setKey, &QPushButton::clicked, this, [this] {
        if (setAiKey(this, provider()))
            log(tr("The %1 key is saved in your Keychain.").arg(Util::aiProvider(provider()).name));
        updateKeyStatus();
    });
    connect(forgetKey, &QPushButton::clicked, this, [this] {
        Util::removeAiKey(provider());
        log(tr("The %1 key was removed from your Keychain.").arg(Util::aiProvider(provider()).name));
        updateKeyStatus();
    });
    connect(attachPhoto, &QPushButton::clicked, this, [this] {
        const QString file = QFileDialog::getOpenFileName(this, tr("Attach Photo"), QString(),
                                                          tr("Pictures and PDFs (*.png *.jpg *.jpeg *.heic *.pdf)"));
        if (!file.isEmpty())
        {
            photoFile = file;
            photo.clear();
            loadPhoto();
        }
    });
    connect(pastePhoto, &QPushButton::clicked, this, [this] {
        const QImage image = QGuiApplication::clipboard()->image();
        if (image.isNull())
        {
            log(tr("There is no picture on the clipboard."));
            return;
        }
        photoFile.clear();
        photo = pngOf(image);
        updatePhotoLabel(tr("pasted screenshot"));
    });
    connect(removePhoto, &QPushButton::clicked, this, [this] {
        photoFile.clear();
        photo.clear();
        updatePhotoLabel(QString());
    });
    connect(askButton, &QPushButton::clicked, this, [this] { ask(); });
    connect(questionEdit, &QLineEdit::returnPressed, this, [this] { ask(); });

    photoFile = ctx.statementFile;
    updatePhotoLabel(photoFile.isEmpty() ? QString() : QFileInfo(photoFile).fileName());
    loadModels();
    const bool hasKey = updateKeyStatus();
    updateProviderUi();
    // The AI tab when you have a key (or the samples cannot be read), otherwise Local
    tabs->setCurrentIndex(!format.isValid() || hasKey ? 1 : 0);

    // ---- Shared: kinds of tests, number, where to save
    auto *kindsGroup = new QGroupBox(tr("Kinds of tests"), this);
    auto *kindsLayout = new QGridLayout(kindsGroup);
    int k = 0;
    for (const auto shape : allShapes())
    {
        QString label = Util::shapeName(shape);
        label[0] = label[0].toUpper();
        auto *box = new QCheckBox(label, kindsGroup);
        box->setChecked(shapeSetting(shape));
        if (shape == Util::Shape::ManyTiny && format.isValid() && !format.multi)
            box->setToolTip(tr("This problem has a single test case: a random small test is made instead."));
        shapeBoxes[shape] = box;
        kindsLayout->addWidget(box, k / 4, k % 4);
        ++k;
    }
    layout->addWidget(kindsGroup);

    auto *options = new QFormLayout();
    countBox = new QSpinBox(this);
    countBox->setRange(1, 100);
    countBox->setValue(SettingsHelper::getTestGeneratorCount());
    options->addRow(tr("Number of tests:"), countBox);

    destination = new QComboBox(this);
    destination->addItem(tr("Test cases panel"), "panel");
    destination->addItem(tr("Files (and a ZIP)"), "files");
    options->addRow(tr("Save to:"), destination);
    layout->addLayout(options);

    // Files
    filesBox = new QWidget(this);
    auto *filesLayout = new QFormLayout(filesBox);
    filesLayout->setContentsMargins(0, 0, 0, 0);
    auto *folderRow = new QHBoxLayout();
    QString safeName = ctx.problemName;
    safeName.replace(QRegularExpression(R"([^A-Za-z0-9 _.-])"), "");
    folderEdit = new QLineEdit(
        QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
            .filePath("CP Editor Tests/" + (safeName.trimmed().isEmpty() ? QString("tests") : safeName.trimmed())),
        filesBox);
    auto *browse = new QPushButton(tr("Browse..."), filesBox);
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Save Tests To"), folderEdit->text());
        if (!dir.isEmpty())
            folderEdit->setText(dir);
    });
    folderRow->addWidget(folderEdit, 1);
    folderRow->addWidget(browse);
    filesLayout->addRow(tr("Folder:"), folderRow);
    auto *nameRow = new QHBoxLayout();
    nameEdit = new QLineEdit("test", filesBox);
    inExtEdit = new QLineEdit(".in", filesBox);
    outExtEdit = new QLineEdit(".out", filesBox);
    inExtEdit->setMaximumWidth(70);
    outExtEdit->setMaximumWidth(70);
    nameRow->addWidget(nameEdit, 1);
    nameRow->addWidget(new QLabel(tr("input:"), filesBox));
    nameRow->addWidget(inExtEdit);
    nameRow->addWidget(new QLabel(tr("output:"), filesBox));
    nameRow->addWidget(outExtEdit);
    filesLayout->addRow(tr("Name:"), nameRow);
    auto *numberRow = new QHBoxLayout();
    startBox = new QSpinBox(filesBox);
    startBox->setRange(0, 1000);
    startBox->setValue(1);
    digitsBox = new QSpinBox(filesBox);
    digitsBox->setRange(1, 4);
    digitsBox->setValue(2);
    zipBox = new QCheckBox(tr("Also make a ZIP"), filesBox);
    zipBox->setChecked(true);
    numberRow->addWidget(new QLabel(tr("start at"), filesBox));
    numberRow->addWidget(startBox);
    numberRow->addWidget(new QLabel(tr("digits"), filesBox));
    numberRow->addWidget(digitsBox);
    numberRow->addStretch();
    numberRow->addWidget(zipBox);
    filesLayout->addRow(tr("Numbering:"), numberRow);
    filesBox->setVisible(false);
    connect(destination, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this] { filesBox->setVisible(destination->currentData().toString() == "files"); });
    layout->addWidget(filesBox);

    // Progress
    progress = new QProgressBar(this);
    progress->setValue(0);
    layout->addWidget(progress);
    logView = new QPlainTextEdit(this);
    logView->setReadOnly(true);
    logView->setMaximumHeight(130);
    layout->addWidget(logView);

    auto *buttons = new QHBoxLayout();
    generateButton = new QPushButton(tr("Generate"), this);
    generateButton->setDefault(true);
    stopButton = new QPushButton(tr("Stop"), this);
    stopButton->setEnabled(false);
    auto *closeButton = new QPushButton(tr("Close"), this);
    connect(generateButton, &QPushButton::clicked, this, [this] { generate(); });
    connect(stopButton, &QPushButton::clicked, this, [this] {
        stopRequested = true;
        log(tr("Stopping..."));
    });
    connect(closeButton, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addStretch();
    buttons->addWidget(generateButton);
    buttons->addWidget(stopButton);
    buttons->addWidget(closeButton);
    layout->addLayout(buttons);
}

QString TestGeneratorDialog::provider() const
{
    return providerBox->currentData().toString();
}

bool TestGeneratorDialog::inputsFromAi() const
{
    return tabs->currentIndex() == 1 && aiInputs->currentData().toString() == "ai";
}

QString TestGeneratorDialog::expectedFrom() const
{
    return tabs->currentIndex() == 1 ? QString("ai") : localExpected->currentData().toString();
}

void TestGeneratorDialog::loadModels()
{
    const QSignalBlocker blocker(modelBox);
    const QString current = Util::currentAiModel(provider());
    modelBox->clear();
    if (!current.isEmpty())
        modelBox->addItem(current);
    const QString fallback = Util::aiProvider(provider()).defaultModel;
    if (!fallback.isEmpty() && fallback != current)
        modelBox->addItem(fallback);
    for (const auto &backup : Util::backupAiModels(provider()))
    {
        if (modelBox->findText(backup) < 0)
            modelBox->addItem(backup);
    }
    modelBox->setCurrentText(current);
}

void TestGeneratorDialog::fillProviders(const QString &select)
{
    {
        const QSignalBlocker blocker(providerBox);
        providerBox->clear();
        for (const auto &p : Util::aiProviders())
            providerBox->addItem(p.custom ? p.name + tr(" (custom)") : p.name, p.id);
        providerBox->setCurrentIndex(std::max(0, providerBox->findData(select)));
    }
    SettingsManager::set("AI/Provider", provider());
    if (modelBox != nullptr)
    {
        loadModels();
        updateKeyStatus();
        updateProviderUi();
    }
}

void TestGeneratorDialog::updateProviderUi()
{
    if (backupLabel == nullptr)
        return;
    const auto info = Util::aiProvider(provider());
    editProvider->setEnabled(info.custom);
    removeProvider->setEnabled(info.custom);
    const QStringList backups = Util::backupAiModels(info.id);
    QString text = backups.isEmpty()
                       ? (info.custom ? tr("no backup models") : tr("a lighter model, chosen automatically"))
                       : backups.join(", ");
    if (SettingsHelper::isAIUseAnotherProviderWhenLimited())
        text += tr(", then your other services");
    backupLabel->setText(text);
    photoNote->setVisible(!Util::aiReadsPictures(info.id, modelBox->currentText().trimmed()) &&
                          info.visionModel.isEmpty());
}

void TestGeneratorDialog::chooseBackups()
{
    const QString id = provider();
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Backup Models"));
    dialog.resize(460, 460);
    auto *layout = new QVBoxLayout(&dialog);
    auto *note = new QLabel(tr("Tick the models to try, in this order, when the free limit of %1 is reached. Click ↻ "
                               "in the AI tab first to list all the models of your key.")
                                .arg(modelBox->currentText()),
                            &dialog);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto *list = new QListWidget(&dialog);
    list->setDragDropMode(QAbstractItemView::InternalMove); // drag to change the order
    const QStringList chosen = Util::backupAiModels(id);
    auto addItem = [list](const QString &model, bool checked) {
        for (int i = 0; i < list->count(); ++i)
        {
            if (list->item(i)->text() == model)
                return;
        }
        auto *item = new QListWidgetItem(model, list);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled);
        item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    };
    for (const auto &model : chosen)
        addItem(model, true);
    for (int i = 0; i < modelBox->count(); ++i)
    {
        if (modelBox->itemText(i) != modelBox->currentText())
            addItem(modelBox->itemText(i), false);
    }
    layout->addWidget(list, 1);
    auto *addRow = new QHBoxLayout();
    auto *typed = new QLineEdit(&dialog);
    typed->setPlaceholderText(tr("or type a model name"));
    auto *add = new QPushButton(tr("Add"), &dialog);
    addRow->addWidget(typed, 1);
    addRow->addWidget(add);
    layout->addLayout(addRow);
    connect(add, &QPushButton::clicked, &dialog, [&] {
        if (!typed->text().trimmed().isEmpty())
            addItem(typed->text().trimmed(), true);
        typed->clear();
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return;
    QStringList models;
    for (int i = 0; i < list->count(); ++i)
    {
        if (list->item(i)->checkState() == Qt::Checked)
            models.push_back(list->item(i)->text());
    }
    Util::setBackupAiModels(id, models);
    updateProviderUi();
}

QString TestGeneratorDialog::editCustomProvider(const QString &id)
{
    struct Preset
    {
        const char *name, *url, *model;
        bool photos;
    };
    static const Preset presets[] = {
        {"NVIDIA", "https://integrate.api.nvidia.com/v1", "deepseek-ai/deepseek-v4-pro-0813", false},
        {"Cloudflare", "https://api.cloudflare.com/client/v4/accounts/ACCOUNT_ID/ai/v1", "@cf/qwen/qwen3.8-27b",
         false},
        {"OpenRouter", "https://openrouter.ai/api/v1", "", false},
        {"Mistral", "https://api.mistral.ai/v1", "", false},
        {"DeepSeek", "https://api.deepseek.com/v1", "", false},
        {"Kimi (Moonshot)", "https://api.moonshot.ai/v1", "", false},
        {"Qwen (Alibaba)", "https://dashscope-intl.aliyuncs.com/compatible-mode/v1", "", false},
    };

    const bool editing = !id.isEmpty() && Util::aiProvider(id).id == id && Util::aiProvider(id).custom;
    const auto old = editing ? Util::aiProvider(id) : Util::AiProvider();

    QDialog dialog(this);
    dialog.setWindowTitle(editing ? tr("Edit AI Service") : tr("Add AI Service"));
    dialog.resize(560, 0);
    auto *form = new QFormLayout(&dialog);
    auto *preset = new QComboBox(&dialog);
    preset->addItem(tr("Choose a preset (optional)"));
    for (const auto &p : presets)
        preset->addItem(p.name);
    auto *name = new QLineEdit(old.name, &dialog);
    name->setPlaceholderText(tr("e.g. NVIDIA"));
    auto *url = new QLineEdit(old.baseUrl, &dialog);
    url->setPlaceholderText("https://integrate.api.nvidia.com/v1");
    auto *model = new QLineEdit(old.defaultModel, &dialog);
    model->setPlaceholderText(tr("empty: list the models with ↻ after saving"));
    auto *photos = new QCheckBox(tr("The model reads photos (send attached pictures)"), &dialog);
    photos->setChecked(old.photos);
    auto *key = new QLineEdit(&dialog);
    key->setEchoMode(QLineEdit::Password);
    key->setPlaceholderText(editing ? tr("empty: keep the saved key") : tr("paste the API key"));
    auto *hint = new QLabel(tr("Any OpenAI-compatible service works. The key is kept in your Mac's Keychain and sent "
                               "only to this URL."),
                            &dialog);
    hint->setWordWrap(true);
    hint->setStyleSheet("color: gray;");
    if (!editing)
        form->addRow(tr("Preset:"), preset);
    form->addRow(tr("Name:"), name);
    form->addRow(tr("Base URL:"), url);
    form->addRow(tr("Model:"), model);
    form->addRow(QString(), photos);
    form->addRow(tr("API key:"), key);
    form->addRow(hint);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(preset, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int index) {
        if (index <= 0)
            return;
        const Preset &p = presets[index - 1];
        name->setText(p.name);
        url->setText(p.url);
        model->setText(p.model);
        photos->setChecked(p.photos);
        if (QString(p.url).contains("ACCOUNT_ID"))
        {
            url->setFocus();
            url->setSelection(url->text().indexOf("ACCOUNT_ID"), 10);
            hint->setText(tr("Replace ACCOUNT_ID with your Cloudflare Account ID (dash.cloudflare.com > AI > "
                             "Workers AI > Use REST API). The key is your Workers AI API token."));
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        QString problem;
        const QUrl parsed(url->text().trimmed());
        static const QStringList builtIn = {"gemini", "groq", "openai", "claude"};
        if (name->text().trimmed().isEmpty())
            problem = tr("Enter a name.");
        else if (builtIn.contains(name->text().trimmed().toLower()))
            problem = tr("That name is used by a built-in service; choose another one.");
        else if (!editing && Util::aiProvider(Util::customAiProviderId(name->text())).id ==
                                 Util::customAiProviderId(name->text()))
            problem = tr("A service with this name already exists.");
        else if (!parsed.isValid() || parsed.host().isEmpty() ||
                 (parsed.scheme() != "https" &&
                  !(parsed.scheme() == "http" && (parsed.host() == "localhost" || parsed.host() == "127.0.0.1"))))
            problem = tr("Enter the https:// base URL of the service.");
        else if (url->text().contains("ACCOUNT_ID"))
            problem = tr("Replace ACCOUNT_ID in the URL with your Cloudflare Account ID.");
        else if (!editing && key->text().trimmed().isEmpty())
            problem = tr("Paste the API key.");
        if (!problem.isEmpty())
        {
            QMessageBox::warning(&dialog, dialog.windowTitle(), problem);
            return;
        }
        dialog.accept();
    });
    if (dialog.exec() != QDialog::Accepted)
        return QString();

    Util::AiProvider p;
    p.name = name->text().trimmed();
    p.baseUrl = url->text().trimmed();
    p.defaultModel = model->text().trimmed();
    p.photos = photos->isChecked();
    p.id = Util::customAiProviderId(p.name);
    if (editing && old.id != p.id) // renamed: move the key and the backups
    {
        const QString oldKey = Util::loadAiKey(old.id);
        if (key->text().trimmed().isEmpty() && !oldKey.isEmpty())
            Util::saveAiKey(p.id, oldKey);
        Util::setBackupAiModels(p.id, Util::backupAiModels(old.id));
        Util::removeAiKey(old.id);
        Util::removeCustomAiProvider(old.id);
    }
    Util::saveCustomAiProvider(p);
    if (!key->text().trimmed().isEmpty() && !Util::saveAiKey(p.id, key->text()))
        QMessageBox::warning(this, tr("API key"),
                             tr("The key could not be saved in the Keychain (only possible on macOS)."));
    log(editing ? tr("%1 was updated.").arg(p.name) : tr("%1 was added.").arg(p.name));

    if (p.defaultModel.isEmpty()) // list the models and take the first
    {
        const QString savedKey = Util::loadAiKey(p.id);
        const QStringList models = savedKey.isEmpty() ? QStringList() : Util::listAiModels(p.id, savedKey);
        if (models.isEmpty())
        {
            log(tr("Could not list the models of %1: type a model name in the Model box.").arg(p.name));
        }
        else
        {
            p.defaultModel = models.first();
            Util::saveCustomAiProvider(p);
            log(tr("%1 models found; pick one in the Model box (↻ shows them all).").arg(models.size()));
        }
    }
    return p.id;
}

bool TestGeneratorDialog::nextAiChoice(QString *provider, QString *key, QString *model, QSet<QString> *tried,
                                       bool lighter, bool otherServices)
{
    tried->insert(*provider + "|" + *model);
    // 1. The backup models you chose for this service
    for (const auto &backup : Util::backupAiModels(*provider))
    {
        if (!tried->contains(*provider + "|" + backup))
        {
            log(tr("Switching to %1.").arg(backup));
            *model = backup;
            return true;
        }
    }
    // 2. A lighter (or the newest) model of a built-in service
    if (!Util::aiProvider(*provider).custom)
    {
        const QString other = Util::pickAiModel(*provider, Util::listAiModels(*provider, *key), lighter);
        if (!other.isEmpty() && !tried->contains(*provider + "|" + other))
        {
            log(tr("Switching to %1.").arg(other));
            *model = other;
            return true;
        }
    }
    // 3. Another service you have a key for
    if (!otherServices || !SettingsHelper::isAIUseAnotherProviderWhenLimited())
        return false;
    for (const auto &other : Util::aiProviders())
    {
        const QString otherModel = Util::currentAiModel(other.id);
        if (other.id == *provider || otherModel.isEmpty() || tried->contains(other.id + "|" + otherModel))
            continue;
        const QString otherKey = Util::loadAiKey(other.id);
        if (otherKey.isEmpty())
            continue;
        log(tr("Switching to %1 (%2).").arg(other.name, otherModel));
        *provider = other.id;
        *key = otherKey;
        *model = otherModel;
        return true;
    }
    return false;
}

bool TestGeneratorDialog::updateKeyStatus()
{
    const auto info = Util::aiProvider(provider());
    const bool has = !Util::loadAiKey(info.id).isEmpty();
    keyStatus->setText(has ? tr("Saved in your Keychain")
                       : info.keyUrl.isEmpty()
                           ? tr("No key yet: click Set Key...")
                           : tr("No key yet: <a href=\"%1\">get a free key</a>").arg(info.keyUrl));
    return has;
}

QByteArray TestGeneratorDialog::pngOf(QImage image)
{
    // Big enough to read small text, small enough to send quickly
    if (image.width() > 1600)
        image = image.scaledToWidth(1600, Qt::SmoothTransformation);
    if (image.height() > 4000)
        image = image.scaledToHeight(4000, Qt::SmoothTransformation);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return png;
}

void TestGeneratorDialog::loadPhoto()
{
    if (!photo.isEmpty() || photoFile.isEmpty() || !QFileInfo::exists(photoFile))
        return;
    QString error;
    if (photoFile.endsWith(".pdf", Qt::CaseInsensitive))
    {
        if (!Util::renderPdfPage(photoFile, 0, 1400, &photo, &error))
            log(tr("Could not read the PDF page: %1").arg(error));
    }
    else
    {
        const QImage image(photoFile);
        if (image.isNull())
            log(tr("Could not read the picture %1.").arg(QFileInfo(photoFile).fileName()));
        else
            photo = pngOf(image);
    }
    updatePhotoLabel(QFileInfo(photoFile).fileName());
}

void TestGeneratorDialog::updatePhotoLabel(const QString &name)
{
    if (name.isEmpty())
        photoLabel->setText(tr("no photo"));
    else if (photo.isEmpty())
        photoLabel->setText(tr("photo: %1").arg(name));
    else
        photoLabel->setText(tr("photo: %1 (%2)").arg(name, bytesText(photo.size())));
}

void TestGeneratorDialog::ask()
{
    const QString question = questionEdit->text().trimmed();
    if (running || question.isEmpty())
        return;

    QString text = question + "\n";
    const QString statement = statementEdit->toPlainText().trimmed();
    if (includeStatement->isChecked() && !statement.isEmpty())
        text += "\nProblem statement:\n" + statement.left(12000) + "\n";
    if (includeStatement->isChecked() && !ctx.sampleInputs.isEmpty())
        text += "\n" + sampleBlock(ctx.sampleInputs, ctx.sampleOutputs);
    if (includeCode->isChecked() && !ctx.userCode.trimmed().isEmpty())
        text += "\nMy code:\n```cpp\n" + ctx.userCode + "\n```\n";
    QByteArray image;
    if (includePhoto->isChecked())
    {
        loadPhoto();
        image = photo;
    }
    // Nothing describes the problem: do not spend a request on it
    const bool hasCode = includeCode->isChecked() && !ctx.userCode.trimmed().isEmpty();
    if (statement.isEmpty() && image.isEmpty() && !hasCode)
    {
        answerView->setVisible(true);
        answerView->setPlainText(
            tr("Nothing was sent: the statement box is empty and no photo is attached.\n\n"
               "Paste the statement above, or click Paste Photo after a screenshot (Cmd+Ctrl+Shift+4), "
               "or tick \"my code\".\n\n"
               "To fill it automatically, parse the problem with Competitive Companion version 2 "
               "(CompetitiveCompanion-auto-submit.zip): it sends the statement with the samples."));
        return;
    }

    const QString provider = this->provider();
    const QString model = modelBox->currentText().trimmed().isEmpty() ? Util::aiProvider(provider).defaultModel
                                                                      : modelBox->currentText().trimmed();
    if (SettingsHelper::isAIAskBeforeSending())
    {
        const auto permission = askAiPermission(this, model, text, image);
        if (!permission.allowed)
            return;
        text = permission.text;
        if (!permission.sendImage)
            image.clear();
    }
    const QString key = aiKey(this, provider);
    updateKeyStatus();
    if (key.isEmpty())
        return;

    setRunning(true);
    progress->setRange(0, 0);
    answerView->setVisible(true);
    QString usedProvider = provider, usedKey = key, usedModel = model;
    QSet<QString> tried;
    Util::AiReply reply;
    for (int switches = 0; switches <= 6; ++switches)
    {
        answerView->setPlainText(tr("Asking %1 (%2)...").arg(Util::aiProvider(usedProvider).name, usedModel));
        Util::AiRequest request;
        request.provider = usedProvider;
        request.key = usedKey;
        request.model = usedModel;
        request.system = "You are an expert competitive programmer and a patient teacher. Answer the question "
                         "clearly and briefly, in Markdown. Use C++ for code.";
        request.user = text;
        request.imagePng = image;
        request.reasoningEffort = "medium";
        request.cancelled = [this] { return stopRequested; };
        reply = Util::askAI(request);
        if (reply.photoDropped)
            log(tr("%1 cannot read photos: only the text was sent.").arg(usedModel));
        if (!(reply.rateLimited || reply.modelMissing) || stopRequested)
            break;
        log(reply.error.left(300));
        if (!nextAiChoice(&usedProvider, &usedKey, &usedModel, &tried, true, reply.rateLimited))
            break;
    }
    if (reply.ok && usedProvider != provider)
        log(tr("Answered by %1 (%2).").arg(Util::aiProvider(usedProvider).name, usedModel));
    if (reply.ok)
        answerView->setMarkdown(reply.text);
    else
        answerView->setPlainText(reply.error);
    if (reply.unauthorized)
    {
        Util::removeAiKey(usedProvider);
        updateKeyStatus();
    }
    progress->setRange(0, 1);
    setRunning(false);
}

void TestGeneratorDialog::reject()
{
    if (running)
    {
        // Keep working in the background: the tests appear in the panel when they are ready
        hide();
        if (ctx.notify)
            ctx.notify(tr("Generating tests in the background. They will be added when they are ready."));
        return;
    }
    QDialog::reject();
}

void TestGeneratorDialog::buildConstraintsForm(QWidget *box)
{
    auto *form = new QFormLayout(box);
    auto addRange = [&](const QString &label, const Util::Range &range, QLineEdit **lo, QLineEdit **hi,
                        QLayout *extra = nullptr) {
        auto *row = new QHBoxLayout();
        *lo = new QLineEdit(range.lo, box);
        *hi = new QLineEdit(range.hi, box);
        (*lo)->setMaximumWidth(110);
        (*hi)->setMaximumWidth(110);
        row->addWidget(*lo);
        row->addWidget(new QLabel(QString::fromUtf8("≤ … ≤"), box));
        row->addWidget(*hi);
        if (extra != nullptr)
            row->addLayout(extra);
        row->addStretch();
        form->addRow(label, row);
    };

    if (!format.isValid())
        return;

    if (format.multi)
        addRange(tr("t (test cases)"), guessed.tests, &testsLo, &testsHi);

    for (const auto &step : format.steps)
    {
        auto addAlphabet = [&](const QString &name) -> QLayout * {
            auto *extra = new QHBoxLayout();
            auto *edit = new QLineEdit(guessed.alphabet.value(name, "a-z"), box);
            edit->setMaximumWidth(90);
            edit->setToolTip(tr("Characters: a-z, A-Z, 0-9, 01, .# ..."));
            extra->addWidget(new QLabel(tr("chars"), box));
            extra->addWidget(edit);
            alphabetEdits[step.type == Util::FormatStep::Scalars ? name : step.name] = edit;
            return extra;
        };
        switch (step.type)
        {
        case Util::FormatStep::Scalars:
            for (int i = 0; i < step.names.size(); ++i)
            {
                const QString &name = step.names[i];
                QLineEdit *lo = nullptr;
                QLineEdit *hi = nullptr;
                if (step.kinds[i] == Util::ValueKind::Int)
                {
                    addRange(name, guessed.values.value(name, {"1", "1e9"}), &lo, &hi);
                    valueEdits[name] = {lo, hi};
                }
                else
                {
                    addRange(tr("length of %1").arg(name), guessed.lengths.value(name, {"1", "2e5"}), &lo, &hi,
                             addAlphabet(name));
                    lengthEdits[name] = {lo, hi};
                }
            }
            break;
        case Util::FormatStep::Vec: {
            QLineEdit *lo = nullptr;
            QLineEdit *hi = nullptr;
            if (step.elem == Util::ValueKind::Int)
            {
                addRange(tr("values of %1").arg(step.name), guessed.values.value(step.name, {"1", "1e9"}), &lo, &hi);
                valueEdits[step.name] = {lo, hi};
            }
            else
            {
                addRange(tr("word length in %1").arg(step.name), guessed.lengths.value(step.name, {"1", "10"}), &lo,
                         &hi, addAlphabet(step.name));
                lengthEdits[step.name] = {lo, hi};
            }
            break;
        }
        case Util::FormatStep::Grid: {
            if (step.widthVar.isEmpty())
            {
                QLineEdit *lo = nullptr;
                QLineEdit *hi = nullptr;
                addRange(tr("row length of %1").arg(step.name), guessed.lengths.value(step.name), &lo, &hi,
                         addAlphabet(step.name));
                lengthEdits[step.name] = {lo, hi};
            }
            else
            {
                auto *row = new QHBoxLayout();
                auto *edit = new QLineEdit(guessed.alphabet.value(step.name, ".#"), box);
                edit->setMaximumWidth(90);
                alphabetEdits[step.name] = edit;
                row->addWidget(edit);
                row->addStretch();
                form->addRow(tr("characters of %1").arg(step.name), row);
            }
            break;
        }
        case Util::FormatStep::Rows: {
            QLineEdit *lo = nullptr;
            QLineEdit *hi = nullptr;
            addRange(tr("values in %1").arg(step.name), guessed.values.value(step.name, {"1", "1e9"}), &lo, &hi);
            valueEdits[step.name] = {lo, hi};
            break;
        }
        }
    }

    if (format.multi)
    {
        auto *row = new QHBoxLayout();
        sumVariable = new QComboBox(box);
        sumVariable->addItem(tr("(no limit)"), QString());
        for (const auto &name : format.sizeVariables())
            sumVariable->addItem(name, name);
        sumVariable->setCurrentIndex(std::max(0, sumVariable->findData(guessed.sumVariable)));
        sumLimit = new QLineEdit(guessed.sumLimit, box);
        sumLimit->setMaximumWidth(110);
        row->addWidget(sumVariable);
        row->addWidget(new QLabel(tr("over all test cases ≤"), box));
        row->addWidget(sumLimit);
        row->addStretch();
        form->addRow(tr("Sum of"), row);
    }
}

bool TestGeneratorDialog::readConstraints(Util::Constraints *constraints)
{
    *constraints = guessed;
    QMap<QString, qint64> probe;
    for (const auto &name : format.scalarInts())
        probe[name] = 5;

    auto check = [&](QLineEdit *edit, const QString &what) -> bool {
        bool ok = false;
        Util::evaluate(edit->text(), probe, &ok);
        if (!ok)
        {
            edit->setFocus();
            edit->selectAll();
            log(tr("\"%1\" (%2) is not a number or expression I can read.").arg(edit->text(), what));
        }
        return ok;
    };

    if (testsLo != nullptr)
    {
        if (!check(testsLo, "t") || !check(testsHi, "t"))
            return false;
        constraints->tests = {testsLo->text(), testsHi->text()};
    }
    for (auto it = valueEdits.begin(); it != valueEdits.end(); ++it)
    {
        if (!check(it->first, it.key()) || !check(it->second, it.key()))
            return false;
        constraints->values[it.key()] = {it->first->text(), it->second->text()};
    }
    for (auto it = lengthEdits.begin(); it != lengthEdits.end(); ++it)
    {
        if (!check(it->first, it.key()) || !check(it->second, it.key()))
            return false;
        constraints->lengths[it.key()] = {it->first->text(), it->second->text()};
    }
    for (auto it = alphabetEdits.begin(); it != alphabetEdits.end(); ++it)
        constraints->alphabet[it.key()] = it.value()->text().isEmpty() ? QString("a-z") : it.value()->text();
    if (sumVariable != nullptr)
    {
        constraints->sumVariable = sumVariable->currentData().toString();
        constraints->sumLimit = sumLimit->text();
        if (!constraints->sumVariable.isEmpty() && !check(sumLimit, tr("sum limit")))
            return false;
    }
    return true;
}

void TestGeneratorDialog::log(const QString &message)
{
    logView->appendPlainText(message);
    if (!isVisible() && ctx.notify) // working in the background: show it in the Messages panel
        ctx.notify(message);
}

void TestGeneratorDialog::setRunning(bool on)
{
    running = on;
    stopRequested = false;
    generateButton->setEnabled(!on);
    askButton->setEnabled(!on);
    stopButton->setEnabled(on);
    if (!on)
        progress->setRange(0, std::max(1, progress->maximum()));
}

bool TestGeneratorDialog::compile(const QString &code, const QString &name, QString *binary)
{
    const QString source = work->filePath(name + ".cpp");
    *binary = work->filePath(name);
    QFile::remove(*binary);
    QFile file(source);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        log(tr("Could not write %1.").arg(source));
        return false;
    }
    file.write(code.toUtf8());
    file.close();

    QString errors;
    if (!Util::compileCpp(ctx.compileCommand, SettingsHelper::getLiveCheckCompiler(), source, *binary, &errors,
                          [this] { return stopRequested; }))
    {
        lastCompileErrors = errors;
        if (!stopRequested)
            log(tr("Compiling %1 failed:\n%2").arg(name, errors.left(1500)));
        return false;
    }
    return true;
}

bool TestGeneratorDialog::verifyReference(const QString &binary, QString *failure)
{
    for (int i = 0; i < ctx.sampleInputs.size(); ++i)
    {
        const QString expected = ctx.sampleOutputs.value(i);
        if (ctx.sampleInputs[i].trimmed().isEmpty() || expected.trimmed().isEmpty())
            continue;
        Util::RunOptions options;
        options.input = ctx.sampleInputs[i].toUtf8();
        options.timeoutMs = std::max(5000, ctx.timeLimitMs * 3);
        options.sandbox = true;
        options.workDir = work->path();
        options.cancelled = [this] { return stopRequested; };
        const auto r = Util::runProgram(binary, options);
        const QString output = QString::fromUtf8(r.output);
        if (r.cancelled)
            return false;
        if (r.errors.contains("sandbox-exec:"))
        {
            *failure = tr("The macOS sandbox is not available, so AI code was not run.");
            return false;
        }
        if (r.timedOut || r.exitCode != 0 || !Util::sameOutput(output, expected))
        {
            *failure = QString("Your REFERENCE solution is wrong on sample %1%2.\nInput:\n%3\nExpected output:\n%4\n"
                               "Your output:\n%5\n")
                           .arg(i + 1)
                           .arg(r.timedOut ? " (time limit exceeded)"
                                           : (r.exitCode != 0 ? QString(" (exit code %1)").arg(r.exitCode) : ""))
                           .arg(ctx.sampleInputs[i].trimmed(), expected.trimmed(), output.trimmed().left(2000));
            return false;
        }
    }
    return true;
}

QString TestGeneratorDialog::askAi(QString *reference, QString *generator)
{
    // What is sent: the statement (or the constraints you set), the samples and the time limit. Never your code.
    QString text;
    if (!ctx.problemName.isEmpty())
        text += "Problem: " + ctx.problemName + "\n\n";
    const QString statement = statementEdit->toPlainText().trimmed();
    if (!statement.isEmpty())
    {
        text += "Statement:\n" + statement.left(12000) + "\n\n";
    }
    else
    {
        Util::Constraints c;
        if (format.isValid() && readConstraints(&c))
        {
            text += "Input format (worked out from the samples): " + format.describe() + "\nConstraints:\n";
            if (format.multi)
                text += QString("t: %1 <= t <= %2\n").arg(c.tests.lo, c.tests.hi);
            for (auto it = c.values.begin(); it != c.values.end(); ++it)
                text += QString("%1: %2 <= value <= %3\n").arg(it.key(), it->lo, it->hi);
            for (auto it = c.lengths.begin(); it != c.lengths.end(); ++it)
                text += QString("%1: length %2 .. %3, characters %4\n")
                            .arg(it.key(), it->lo, it->hi, c.alphabet.value(it.key(), "a-z"));
            if (!c.sumVariable.isEmpty())
                text += QString("sum of %1 over all test cases <= %2\n").arg(c.sumVariable, c.sumLimit);
            text += "\n";
        }
    }
    text += sampleBlock(ctx.sampleInputs, ctx.sampleOutputs);
    text += QString("Time limit: %1 ms.\n").arg(ctx.timeLimitMs);

    loadPhoto();
    const QByteArray image = photo;

    QString provider = this->provider();
    QString model = modelBox->currentText().trimmed();
    if (model.isEmpty())
        model = Util::aiProvider(provider).defaultModel;
    AiPermission permission;
    permission.text = text;
    permission.sendImage = !image.isEmpty();
    permission.allowRetries = true;
    if (SettingsHelper::isAIAskBeforeSending())
    {
        permission = askAiPermission(this, model, text, image,
                                     tr("If the solution fails a sample, ask again automatically up to 3 times "
                                        "(sends only the AI's own code and the failing sample)"));
        if (!permission.allowed)
            return tr("Cancelled: nothing was sent.");
    }
    QString key = aiKey(this, provider);
    updateKeyStatus();
    if (key.isEmpty())
        return tr("No %1 API key: nothing was sent.").arg(Util::aiProvider(provider).name);

    QSet<QString> tried; // service|model pairs that already failed
    bool photoNoted = false;

    QString extra;
    const bool needReference = expectedFrom() == "ai";
    int switches = 0;
    for (int attempt = 0; attempt < 4; ++attempt)
    {
        log(attempt == 0
                ? tr("Sending the statement and samples to %1 (%2)...").arg(Util::aiProvider(provider).name, model)
                : tr("Asking %1 again (%2 of 3)...").arg(Util::aiProvider(provider).name).arg(attempt));
        Util::AiRequest request;
        request.provider = provider;
        request.key = key;
        request.model = model;
        request.system = SYSTEM_PROMPT;
        request.user = permission.text + extra;
        request.reasoningEffort = "medium";
        if (permission.sendImage)
            request.imagePng = image;
        request.cancelled = [this] { return stopRequested; };
        auto reply = Util::askAI(request);
        if (!reply.ok && !reply.rateLimited && !reply.unauthorized && !reply.modelMissing && !reply.cancelled &&
            !stopRequested)
        {
            log(reply.error.left(300));
            log(tr("Trying once more..."));
            reply = Util::askAI(request);
        }
        if (reply.photoDropped && !photoNoted)
        {
            log(tr("%1 cannot read photos: only the text was sent.").arg(model));
            photoNoted = true;
        }

        // An old model name: your backup model or the newest one, and remember it
        if (reply.modelMissing && switches < 6)
        {
            log(reply.error.left(300));
            const QString before = provider;
            if (nextAiChoice(&provider, &key, &model, &tried, false, false))
            {
                if (provider == before)
                    Util::setCurrentAiModel(provider, model);
                ++switches;
                --attempt;
                continue;
            }
        }
        // The free limit: your backup models (or a lighter one), then another service you have a key for
        if (reply.rateLimited && switches < 6)
        {
            log(reply.error.left(300));
            if (nextAiChoice(&provider, &key, &model, &tried, true, true))
            {
                ++switches;
                --attempt;
                continue;
            }
        }
        if (reply.unauthorized)
        {
            Util::removeAiKey(provider); // ask for a new key next time
            updateKeyStatus();
        }
        if (!reply.ok)
            return reply.error;

        *reference = Util::codeBlock(reply.text, "REFERENCE");
        *generator = Util::codeBlock(reply.text, "GENERATOR");
        if (reference->isEmpty() && generator->isEmpty())
            *reference = Util::codeBlock(reply.text);
        if (!needReference)
            return QString();
        if (reference->isEmpty())
            return tr("The AI did not send a reference solution.");

        if (SettingsHelper::isAIShowCodeBeforeRunning() && isVisible() &&
            !reviewAiCode(this, tr("Reference solution"), *reference))
            return tr("Cancelled: the AI's code was not run.");
        QString binary;
        QString failure;
        if (!compile(*reference, "reference", &binary))
        {
            if (stopRequested)
                return tr("Stopped.");
            failure =
                "Your REFERENCE solution does not compile with g++ -std=c++17:\n" + lastCompileErrors.left(1500) + "\n";
        }
        else if (verifyReference(binary, &failure))
        {
            log(tr("The reference solution passes all samples."));
            return QString();
        }
        if (stopRequested)
            return tr("Stopped.");
        if (failure.startsWith(tr("The macOS sandbox")))
            return failure;
        log(failure.section('\n', 0, 0));
        if (!permission.allowRetries || attempt == 3)
        {
            if (!isVisible()) // working in the background: do not use an unchecked solution
                return tr("The AI's solution does not match the samples, so the expected outputs are left empty.");
            const auto answer = QMessageBox::question(
                this, tr("Reference solution"),
                tr("The AI's solution does not match the samples:\n\n%1\nUse it anyway? (Problems that accept several "
                   "correct answers can differ from the samples.)")
                    .arg(failure.left(1200)));
            return answer == QMessageBox::Yes ? QString() : tr("The reference solution was not used.");
        }
        extra = "\n\n" + failure + "\nYour previous code:\n```cpp\n" + *reference + "\n```\n" +
                (generator->isEmpty() ? QString() : "```cpp\n" + *generator + "\n```\n") +
                "Fix it and reply again with both code blocks.";
    }
    return tr("The reference solution was not used.");
}

void TestGeneratorDialog::generate()
{
    generateTests();
    if (!running && !isVisible())
        deleteLater(); // it worked in the background: done
}

void TestGeneratorDialog::generateTests()
{
    if (running)
        return;

    QList<Util::Shape> shapes;
    for (const auto shape : allShapes())
    {
        saveShapeSetting(shape, shapeBoxes[shape]->isChecked());
        if (shapeBoxes[shape]->isChecked())
            shapes.push_back(shape);
    }
    if (shapes.isEmpty())
    {
        log(tr("Choose at least one kind of test."));
        return;
    }
    SettingsHelper::setTestGeneratorCount(countBox->value());

    const bool aiInputs = inputsFromAi();
    const QString expectedFrom = this->expectedFrom();
    Util::Constraints constraints;
    if (!aiInputs)
    {
        if (!format.isValid())
        {
            log(tr("The input format is unknown, so the built-in generator cannot make inputs."));
            return;
        }
        if (!readConstraints(&constraints))
            return;
    }

    work = std::make_unique<QTemporaryDir>();
    if (!work->isValid())
    {
        log(tr("Could not create a temporary folder."));
        return;
    }
    logView->clear();
    setRunning(true);
    Util::PowerActivity power("Generating tests");
    auto cancelled = [this] { return stopRequested; };

    // 1. Programs
    QString referenceBinary;
    QString generatorBinary;
    if (aiInputs || expectedFrom == "ai")
    {
        progress->setRange(0, 0);
        QString reference;
        QString generator;
        const QString error = askAi(&reference, &generator);
        if (!error.isEmpty())
        {
            log(error);
            setRunning(false);
            return;
        }
        if (expectedFrom == "ai")
        {
            referenceBinary = work->filePath("reference");
            if (!QFileInfo::exists(referenceBinary))
            {
                log(tr("There is no working reference solution, so the expected outputs are left empty."));
                referenceBinary.clear();
            }
        }
        if (aiInputs)
        {
            if (generator.isEmpty())
            {
                log(tr("The AI did not send a generator."));
                setRunning(false);
                return;
            }
            if (SettingsHelper::isAIShowCodeBeforeRunning() && !reviewAiCode(this, tr("Input generator"), generator))
            {
                log(tr("Cancelled: the AI's code was not run."));
                setRunning(false);
                return;
            }
            if (!compile(generator, "generator", &generatorBinary))
            {
                setRunning(false);
                return;
            }
        }
    }
    if (expectedFrom == "mine")
    {
        progress->setRange(0, 0);
        log(tr("Compiling your code..."));
        if (!compile(ctx.userCode, "solution", &referenceBinary))
        {
            setRunning(false);
            return;
        }
    }

    // 2. Tests
    const int count = countBox->value();
    progress->setRange(0, count);
    progress->setValue(0);
    QList<QPair<QString, QString>> tests;
    QSet<QString> seen;
    for (const auto &input : ctx.sampleInputs)
        seen.insert(input.trimmed());
    quint64 seed = QRandomGenerator::global()->generate64() % 1000000000ULL;

    for (int i = 0; i < count && !stopRequested; ++i)
    {
        Util::Shape shape = shapes[i % shapes.size()];
        if (shape == Util::Shape::ManyTiny && format.isValid() && !format.multi)
            shape = Util::Shape::Random;

        QString input;
        for (int tries = 0; tries < 4 && !stopRequested; ++tries)
        {
            ++seed;
            if (aiInputs)
            {
                Util::RunOptions options;
                options.arguments = {QString::number(seed), kindArgument(shape)};
                options.timeoutMs = 10000;
                options.sandbox = true;
                options.workDir = work->path();
                options.cancelled = cancelled;
                const auto r = Util::runProgram(generatorBinary, options);
                if (r.errors.contains("sandbox-exec:"))
                {
                    log(tr("The macOS sandbox is not available, so AI code was not run."));
                    stopRequested = true;
                    break;
                }
                if (r.timedOut || r.exitCode != 0)
                {
                    log(tr("Test %1 (%2): the generator %3.")
                            .arg(i + 1)
                            .arg(Util::shapeName(shape))
                            .arg(r.timedOut ? tr("took too long") : tr("crashed")));
                    continue;
                }
                input = QString::fromUtf8(r.output);
                if (format.isValid() && !Util::inputMatchesFormat(format, input))
                    log(tr("Test %1: the AI's input does not look like the samples; check it.").arg(i + 1));
            }
            else
            {
                QString error;
                input = Util::generateInput(format, constraints, shape, seed, &error);
                if (!error.isEmpty())
                {
                    log(tr("Constraint error: %1").arg(error));
                    stopRequested = true;
                    break;
                }
            }
            if (!seen.contains(input.trimmed()))
                break;
            input.clear(); // the same as another test: try another seed
        }
        if (input.isEmpty())
        {
            progress->setValue(i + 1);
            continue;
        }
        seen.insert(input.trimmed());

        QString expected;
        if (!referenceBinary.isEmpty())
        {
            const QString inputFile = work->filePath("input.txt");
            QFile file(inputFile);
            if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            {
                file.write(input.toUtf8());
                file.close();
            }
            Util::RunOptions options;
            options.inputFile = inputFile;
            options.timeoutMs = std::max(10000, ctx.timeLimitMs * 5);
            options.sandbox = expectedFrom == "ai";
            options.workDir = work->path();
            options.cancelled = cancelled;
            const auto r = Util::runProgram(referenceBinary, options);
            if (r.cancelled)
                break;
            if (r.timedOut || r.exitCode != 0)
                log(tr("Test %1 (%2): the %3 %4; its expected output is empty.")
                        .arg(i + 1)
                        .arg(Util::shapeName(shape))
                        .arg(expectedFrom == "ai" ? tr("reference solution") : tr("your code"))
                        .arg(r.timedOut ? tr("took too long") : tr("crashed (exit code %1)").arg(r.exitCode)));
            else
                expected = QString::fromUtf8(r.output);
        }
        tests.push_back({input, expected});
        log(tr("Test %1: %2 (%3)").arg(i + 1).arg(Util::shapeName(shape), bytesText(input.toUtf8().size())));
        progress->setValue(i + 1);
    }

    // 3. Save
    if (stopRequested)
        log(tr("Stopped."));
    if (!tests.isEmpty())
    {
        if (destination->currentData().toString() == "files")
        {
            exportFiles(tests);
        }
        else if (ctx.addToPanel)
        {
            for (int i = 0; i < tests.size(); ++i)
            {
                if (tests[i].first.size() > 1024 * 1024)
                {
                    log(tr("Test %1 is big (%2): the panel can be slow with it. Saving to files is better for "
                           "big tests.")
                            .arg(i + 1)
                            .arg(bytesText(tests[i].first.size())));
                }
            }
            ctx.addToPanel(tests);
            log(tr("Added %1 tests to the test cases panel.").arg(tests.size()));
        }
    }
    setRunning(false);
}

bool TestGeneratorDialog::exportFiles(const QList<QPair<QString, QString>> &tests)
{
    QDir dir(folderEdit->text());
    if (!dir.mkpath("."))
    {
        log(tr("Could not create the folder %1.").arg(dir.path()));
        return false;
    }
    auto ext = [](QString e) {
        e = e.trimmed();
        return e.isEmpty() || e.startsWith('.') ? e : "." + e;
    };
    QStringList written;
    for (int i = 0; i < tests.size(); ++i)
    {
        const QString base =
            nameEdit->text().trimmed() + QString("%1").arg(startBox->value() + i, digitsBox->value(), 10, QChar('0'));
        const QString inName = base + ext(inExtEdit->text());
        const QString outName = base + ext(outExtEdit->text());
        for (const auto &pair : {qMakePair(inName, tests[i].first), qMakePair(outName, tests[i].second)})
        {
            QFile file(dir.filePath(pair.first));
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            {
                log(tr("Could not write %1.").arg(file.fileName()));
                return false;
            }
            file.write(pair.second.toUtf8());
            written.push_back(pair.first);
        }
    }
    log(tr("Saved %1 tests in %2.").arg(tests.size()).arg(dir.path()));

    if (zipBox->isChecked())
    {
        QString zip = QStandardPaths::findExecutable("zip");
        if (zip.isEmpty() && QFileInfo::exists("/usr/bin/zip"))
            zip = "/usr/bin/zip";
        const QString archive = dir.dirName() + ".zip";
        QProcess process;
        process.setWorkingDirectory(dir.path());
        QStringList args{"-q", "-o", archive};
        args += written;
        QFile::remove(dir.filePath(archive));
        if (!zip.isEmpty())
        {
            process.start(zip, args);
            process.waitForFinished(60000);
        }
        if (zip.isEmpty() || process.exitCode() != 0)
            log(tr("The ZIP could not be made (the zip tool is missing)."));
        else
            log(tr("Made %1.").arg(dir.filePath(archive)));
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir.path()));
    return true;
}
} // namespace Widgets
