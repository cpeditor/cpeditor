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

#include "Widgets/AiPermission.hpp"
#include "Util/GitHubAI.hpp"
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace Widgets
{
AiPermission askAiPermission(QWidget *parent, const QString &model, const QString &text, const QByteArray &image,
                             const QString &retriesNote)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QObject::tr("Send to GitHub AI?"));
    dialog.resize(720, 560);
    auto *layout = new QVBoxLayout(&dialog);

    auto *intro = new QLabel(
        QObject::tr("CP Editor will send <b>only the text below</b> to GitHub Models (<code>%1</code>) with your "
                    "GitHub token. You can edit it first. Your code and your files are not sent unless they are "
                    "in this text.")
            .arg(model.toHtmlEscaped()),
        &dialog);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto *edit = new QPlainTextEdit(text, &dialog);
    edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    layout->addWidget(edit, 1);

    QCheckBox *imageBox = nullptr;
    if (!image.isEmpty())
    {
        imageBox =
            new QCheckBox(QObject::tr("Also send a picture of the statement (%1 KB) so formulas are read correctly")
                              .arg(image.size() / 1024),
                          &dialog);
        imageBox->setChecked(true);
        layout->addWidget(imageBox);
    }
    QCheckBox *retryBox = nullptr;
    if (!retriesNote.isEmpty())
    {
        retryBox = new QCheckBox(retriesNote, &dialog);
        retryBox->setChecked(true);
        layout->addWidget(retryBox);
    }

    auto *buttons = new QDialogButtonBox(&dialog);
    auto *allow = buttons->addButton(QObject::tr("Allow once"), QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    allow->setDefault(true);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    AiPermission result;
    if (dialog.exec() != QDialog::Accepted)
        return result;
    result.allowed = true;
    result.text = edit->toPlainText();
    result.sendImage = imageBox != nullptr && imageBox->isChecked();
    result.allowRetries = retryBox != nullptr && retryBox->isChecked();
    return result;
}

bool setGitHubToken(QWidget *parent)
{
    bool ok = false;
    const QString token = QInputDialog::getText(
        parent, QObject::tr("GitHub token"),
        QObject::tr("Paste a GitHub fine-grained personal access token.\n\n"
                    "Create it at github.com > Settings > Developer settings > Fine-grained tokens:\n"
                    "Account permissions > Models: Read-only (nothing else), expiry 90 days.\n\n"
                    "It is kept in your Mac's Keychain, so you do not need to paste it again after a restart.\n"
                    "macOS may ask once to let CP Editor read it: click \"Always Allow\"."),
        QLineEdit::Password, QString(), &ok);
    if (!ok || token.trimmed().isEmpty())
        return false;
    if (!Util::saveGitHubToken(token))
    {
        QMessageBox::warning(parent, QObject::tr("GitHub token"),
                             QObject::tr("The token could not be saved in the Keychain (only possible on macOS)."));
        return false;
    }
    return true;
}

QString gitHubToken(QWidget *parent)
{
    QString token = Util::loadGitHubToken();
    if (token.isEmpty() && setGitHubToken(parent))
        token = Util::loadGitHubToken();
    return token;
}

bool reviewAiCode(QWidget *parent, const QString &title, const QString &code)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.resize(760, 600);
    auto *layout = new QVBoxLayout(&dialog);
    auto *note = new QLabel(QObject::tr("This code came from GitHub AI. It runs in a macOS sandbox: no internet, no "
                                        "access to your files, with a time limit."),
                            &dialog);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto *view = new QPlainTextEdit(code, &dialog);
    view->setReadOnly(true);
    view->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    layout->addWidget(view, 1);
    auto *buttons = new QDialogButtonBox(&dialog);
    buttons->addButton(QObject::tr("Run"), QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    return dialog.exec() == QDialog::Accepted;
}
} // namespace Widgets
