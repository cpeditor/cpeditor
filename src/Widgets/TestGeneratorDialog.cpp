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
#include "Widgets/AiServicePicker.hpp"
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
#include <QScreen>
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
Reply with exactly two C++17 code blocks, then a short explanation.

Block 1 starts with the line `// REFERENCE`. It is a correct and efficient solution that reads the input from standard input and prints the answer to standard output in exactly the required format.

Block 2 starts with the line `// GENERATOR`. It prints ONE valid test input to standard output. It reads two command-line arguments: argv[1] is a seed (integer) and argv[2] is a kind: smallest, largest, equal, sorted, reverse, tiny or random. Seed std::mt19937_64 with the seed.
- Every constraint and guarantee of the statement must hold: ranges, sums over test cases, distinct values, permutations, trees, connected graphs, an answer that exists, and so on.
- smallest: minimum sizes and values. largest: maximum sizes and the biggest values. equal: all values equal. sorted / reverse: sorted increasing / decreasing where it makes sense. tiny: the maximum number of test cases, each as small as possible (one test case if there is only one). random: small random sizes (about 10) so a wrong answer is easy to read.
- Do not read any input. Use only the C++ standard library. No files, no network, no system calls.

After the two blocks, write a line `EXPLANATION:` and then, in Markdown, under 150 words: the idea of the reference solution (2-3 lines), then one line per kind (smallest, largest, equal, sorted, reverse, tiny, random) saying what that test checks for this problem.)";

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
    // Never bigger than the screen
    const QRect screenArea = (parent != nullptr ? parent->screen() : screen())->availableGeometry();
    resize(std::min(680, screenArea.width() - 40), std::min(820, screenArea.height() - 60));

    QStringList inputs;
    for (const auto &input : ctx.sampleInputs)
    {
        if (!input.trimmed().isEmpty())
            inputs.push_back(input);
    }
    format = Util::inferFormat(inputs);
    guessed = Util::guessConstraints(format, inputs);
    // Everything above the progress bar scrolls, so Generate / Stop / Close always stay on screen
    auto *outer = new QVBoxLayout(this);
    auto *scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    auto *content = new QWidget(scrollArea);
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(0, 0, 4, 0);
    scrollArea->setWidget(content);
    outer->addWidget(scrollArea, 1);
    tabs = new QTabWidget(content);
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
    picker = new AiServicePicker(false, aiTab);
    picker->onLog = [this](const QString &message) { log(message); };
    aiLayout->addWidget(picker);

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

    aiLayout->addStretch();
    auto *askHint = new QLabel(tr("To ask the AI a question, use the Explanation tab next to Messages."), aiTab);
    askHint->setStyleSheet("color: gray;");
    askHint->setWordWrap(true);
    aiLayout->addWidget(askHint);
    tabs->addTab(aiTab, tr("AI"));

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
        photo = pngForAi(image);
        updatePhotoLabel(tr("pasted screenshot"));
    });
    connect(removePhoto, &QPushButton::clicked, this, [this] {
        photoFile.clear();
        photo.clear();
        updatePhotoLabel(QString());
    });
    photoFile = ctx.statementFile;
    updatePhotoLabel(photoFile.isEmpty() ? QString() : QFileInfo(photoFile).fileName());
    picker->onChanged = [this] { photoNote->setVisible(!picker->readsPhotos()); };
    photoNote->setVisible(!picker->readsPhotos());
    const bool hasKey = picker->hasKey();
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
    outer->addWidget(progress);
    logView = new QPlainTextEdit(this);
    logView->setReadOnly(true);
    logView->setFixedHeight(110);
    outer->addWidget(logView);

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
    outer->addLayout(buttons);
}

bool TestGeneratorDialog::inputsFromAi() const
{
    return tabs->currentIndex() == 1 && aiInputs->currentData().toString() == "ai";
}

QString TestGeneratorDialog::expectedFrom() const
{
    return tabs->currentIndex() == 1 ? QString("ai") : localExpected->currentData().toString();
}

void TestGeneratorDialog::loadPhoto()
{
    if (!photo.isEmpty() || photoFile.isEmpty())
        return;
    QString error;
    if (!loadPhotoForAi(photoFile, &photo, &error))
        log(error);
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
    if (!Util::compileCpp(ctx.compileCommand, SettingsHelper::getTestGeneratorCompiler(), source, *binary, &errors,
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
    aiExplanation.clear();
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

    QString provider = picker->provider();
    QString model = picker->model();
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
    QString key = picker->key();
    if (key.isEmpty())
        return tr("No %1 API key: nothing was sent.").arg(Util::aiProvider(provider).name);

    QSet<QString> tried; // service|model pairs that already failed
    const auto logger = [this](const QString &message) { log(message); };
    while (Util::isAiModelLimited(provider, model) &&
           Util::nextAiChoice(&provider, &key, &model, &tried, true, true, logger))
    {
    }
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
            if (Util::nextAiChoice(&provider, &key, &model, &tried, false, false, logger))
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
            if (Util::nextAiChoice(&provider, &key, &model, &tried, true, true, logger))
            {
                ++switches;
                --attempt;
                continue;
            }
        }
        if (reply.unauthorized)
        {
            Util::removeAiKey(provider); // ask for a new key next time
            picker->reload();
        }
        if (!reply.ok)
            return reply.error;

        {
            const int at = reply.text.lastIndexOf("EXPLANATION:");
            aiExplanation = at < 0 ? QString() : reply.text.mid(at + 12).trimmed().left(4000);
        }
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
    QStringList madeTests;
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
        madeTests.push_back(QString("- Test %1: %2 (%3)")
                                .arg(i + 1)
                                .arg(Util::shapeName(shape), bytesText(input.toUtf8().size())));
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
        // What the AI's tests check, for the Explanation tab
        if (!aiExplanation.isEmpty() && ctx.explain)
            ctx.explain(QString("%1\n\n**%2**\n%3").arg(aiExplanation, tr("Tests made:"), madeTests.join('\n')));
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
