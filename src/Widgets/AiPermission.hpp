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

#ifndef WIDGETS_AIPERMISSION_HPP
#define WIDGETS_AIPERMISSION_HPP

#include <QByteArray>
#include <QString>

class QWidget;

namespace Widgets
{
struct AiPermission
{
    bool allowed = false;
    QString text; // the (possibly edited) text to send
    bool sendImage = false;
    bool allowRetries = false;
};

/**
 * Shows exactly what will be sent to GitHub Models and asks "Allow once" / "Cancel".
 * The text can be edited before sending. retriesNote: when not empty, a check box allows the automatic retries it
 * describes.
 */
AiPermission askAiPermission(QWidget *parent, const QString &model, const QString &text, const QByteArray &image,
                             const QString &retriesNote = QString());

// The GitHub token from the Keychain; asks for it (once) when there is none. Empty when the user cancels.
QString gitHubToken(QWidget *parent);

// Asks for a new token and keeps it in the Keychain
bool setGitHubToken(QWidget *parent);

// Shows code from the AI; returns true when the user clicks Run
bool reviewAiCode(QWidget *parent, const QString &title, const QString &code);
} // namespace Widgets

#endif // WIDGETS_AIPERMISSION_HPP
