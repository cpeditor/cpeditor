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

#ifndef WIDGETS_AISERVICEPICKER_HPP
#define WIDGETS_AISERVICEPICKER_HPP

#include <QImage>
#include <QPointer>
#include <QWidget>
#include <functional>

class QComboBox;
class QLabel;
class QNetworkReply;
class QPushButton;
class QToolButton;

namespace Widgets
{
// The AI service, model, backup models and key: used by the test generator and the Explanation tab.
// A change in one picker shows in the others.
class AiServicePicker : public QWidget
{
  public:
    // collapsed: one line "AI: service · model" that opens the settings when clicked
    explicit AiServicePicker(bool collapsed, QWidget *parent = nullptr);
    ~AiServicePicker() override;
    AiServicePicker(const AiServicePicker &) = delete;
    AiServicePicker &operator=(const AiServicePicker &) = delete;
    AiServicePicker(AiServicePicker &&) = delete;
    AiServicePicker &operator=(AiServicePicker &&) = delete;

    QString provider() const;
    QString model() const;
    QString key(); // asks for it when there is none; empty if you cancel
    bool hasKey() const;
    bool readsPhotos() const;
    void reload(); // from the settings (another picker changed them)

    std::function<void(const QString &)> onLog; // a short message for the owner's log
    std::function<void()> onChanged;            // the service or model changed

  private:
    void fillProviders(const QString &select);
    void loadModels();
    void updateUi();
    void updateKeyStatus();
    void chooseBackups();
    QString editCustomProvider(const QString &id);
    void refreshModels(bool quiet);
    void changed(); // tell the owner and the other pickers
    void softReload(); // from the settings, without telling the other pickers
    void log(const QString &message);

    QWidget *details = nullptr;
    QToolButton *header = nullptr;
    QComboBox *providerBox = nullptr, *modelBox = nullptr;
    QPushButton *editButton = nullptr, *removeButton = nullptr, *refreshButton = nullptr;
    QLabel *backupLabel = nullptr, *keyStatus = nullptr;
    QPointer<QNetworkReply> listing; // the model list being fetched
    bool reloading = false;
    bool pendingFirstModel = false; // a new service without a model: take the first one listed
};

// A picture made small enough to send quickly but still readable
QByteArray pngForAi(QImage image);
// A picture or the first page of a PDF, as PNG; false with an error message when it cannot be read
bool loadPhotoForAi(const QString &file, QByteArray *png, QString *error);
} // namespace Widgets

#endif // WIDGETS_AISERVICEPICKER_HPP
