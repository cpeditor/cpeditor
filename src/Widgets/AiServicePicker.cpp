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

#include "Widgets/AiServicePicker.hpp"
#include "Settings/SettingsManager.hpp"
#include "Util/AiClient.hpp"
#include "Util/MacTextExtract.hpp"
#include "Widgets/AiPermission.hpp"
#include "generated/SettingsHelper.hpp"
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QNetworkReply>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace Widgets
{
namespace
{
QList<QPointer<AiServicePicker>> &pickers()
{
    static QList<QPointer<AiServicePicker>> list;
    return list;
}
} // namespace

QByteArray pngForAi(QImage image)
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

bool loadPhotoForAi(const QString &file, QByteArray *png, QString *error)
{
    png->clear();
    if (!QFileInfo::exists(file))
    {
        *error = QObject::tr("%1 does not exist any more.").arg(file);
        return false;
    }
    if (file.endsWith(".pdf", Qt::CaseInsensitive))
        return Util::renderPdfPage(file, 0, 1400, png, error);
    const QImage image(file);
    if (image.isNull())
    {
        *error = QObject::tr("Could not read the picture %1.").arg(QFileInfo(file).fileName());
        return false;
    }
    *png = pngForAi(image);
    return true;
}

AiServicePicker::AiServicePicker(bool collapsed, QWidget *parent) : QWidget(parent)
{
    pickers().push_back(this);
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(4);

    header = new QToolButton(this);
    header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    header->setArrowType(Qt::RightArrow);
    header->setCheckable(true);
    header->setAutoRaise(true);
    header->setToolTip(tr("The AI service, model and key"));
    outer->addWidget(header);
    header->setVisible(collapsed);

    details = new QWidget(this);
    auto *form = new QFormLayout(details);
    form->setContentsMargins(collapsed ? 12 : 0, 0, 0, 0);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    providerBox = new QComboBox(details);
    auto *addButton = new QPushButton("+", details);
    addButton->setToolTip(tr("Add your own AI service: any OpenAI-compatible URL and key\n"
                             "(NVIDIA, Cloudflare, OpenRouter, Mistral, DeepSeek, Kimi, Qwen...)"));
    addButton->setFixedWidth(30);
    editButton = new QPushButton(tr("Edit..."), details);
    editButton->setToolTip(tr("Change the URL, model, photo support or key of this custom service"));
    removeButton = new QPushButton(QString::fromUtf8("−"), details);
    removeButton->setToolTip(tr("Remove this custom service and its key"));
    removeButton->setFixedWidth(30);
    auto *serviceRow = new QHBoxLayout();
    serviceRow->addWidget(providerBox, 1);
    serviceRow->addWidget(addButton);
    serviceRow->addWidget(editButton);
    serviceRow->addWidget(removeButton);
    form->addRow(tr("Service:"), serviceRow);

    modelBox = new QComboBox(details);
    modelBox->setEditable(true);
    modelBox->setMinimumContentsLength(18);
    modelBox->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    modelBox->setToolTip(tr("Type any model name, or click ↻ to list the models of your key"));
    refreshButton = new QPushButton(QString::fromUtf8("↻"), details);
    refreshButton->setToolTip(tr("List the models this key can use (in the background)"));
    refreshButton->setFixedWidth(36);
    auto *modelRow = new QHBoxLayout();
    modelRow->addWidget(modelBox, 1);
    modelRow->addWidget(refreshButton);
    form->addRow(tr("Model:"), modelRow);

    backupLabel = new QLabel(details);
    backupLabel->setWordWrap(true);
    backupLabel->setToolTip(tr("When the free limit of the model is reached, these models are tried in order, then "
                               "the other services you have a key for"));
    auto *chooseButton = new QPushButton(tr("Choose..."), details);
    auto *backupRow = new QHBoxLayout();
    backupRow->addWidget(backupLabel, 1);
    backupRow->addWidget(chooseButton);
    form->addRow(tr("If limited:"), backupRow);

    keyStatus = new QLabel(details);
    keyStatus->setOpenExternalLinks(true);
    keyStatus->setTextFormat(Qt::RichText);
    auto *setKeyButton = new QPushButton(tr("Set Key..."), details);
    auto *forgetKeyButton = new QPushButton(tr("Forget"), details);
    auto *keyRow = new QHBoxLayout();
    keyRow->addWidget(keyStatus, 1);
    keyRow->addWidget(setKeyButton);
    keyRow->addWidget(forgetKeyButton);
    form->addRow(tr("API key:"), keyRow);
    outer->addWidget(details);
    details->setVisible(!collapsed);

    connect(header, &QToolButton::toggled, this, [this](bool open) {
        details->setVisible(open);
        header->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
    });
    connect(providerBox, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        if (reloading)
            return;
        SettingsManager::set("AI/Provider", provider());
        loadModels();
        updateKeyStatus();
        changed();
    });
    connect(modelBox, &QComboBox::currentTextChanged, this, [this](const QString &model) {
        if (reloading)
            return;
        if (!model.trimmed().isEmpty())
            Util::setCurrentAiModel(provider(), model.trimmed());
        changed();
    });
    connect(addButton, &QPushButton::clicked, this, [this] {
        const QString id = editCustomProvider(QString());
        if (!id.isEmpty())
            fillProviders(id);
    });
    connect(editButton, &QPushButton::clicked, this, [this] {
        const QString id = editCustomProvider(provider());
        if (!id.isEmpty())
            fillProviders(id);
    });
    connect(removeButton, &QPushButton::clicked, this, [this] {
        const auto info = Util::aiProvider(provider());
        if (!info.custom ||
            QMessageBox::question(this, tr("Remove Service"), tr("Remove %1 and its key?").arg(info.name)) !=
                QMessageBox::Yes)
            return;
        Util::removeAiKey(info.id);
        Util::removeCustomAiProvider(info.id);
        log(tr("%1 was removed.").arg(info.name));
        fillProviders("Gemini");
    });
    connect(chooseButton, &QPushButton::clicked, this, [this] { chooseBackups(); });
    connect(refreshButton, &QPushButton::clicked, this, [this] { refreshModels(false); });
    connect(setKeyButton, &QPushButton::clicked, this, [this] {
        if (setAiKey(this, provider()))
            log(tr("The %1 key is saved in your Keychain.").arg(Util::aiProvider(provider()).name));
        updateKeyStatus();
        changed();
    });
    connect(forgetKeyButton, &QPushButton::clicked, this, [this] {
        Util::removeAiKey(provider());
        log(tr("The %1 key was removed from your Keychain.").arg(Util::aiProvider(provider()).name));
        updateKeyStatus();
        changed();
    });

    softReload();
}

AiServicePicker::~AiServicePicker()
{
    if (!listing.isNull())
        listing->abort();
    pickers().removeAll(this);
    pickers().removeAll(nullptr);
}

QString AiServicePicker::provider() const
{
    return providerBox->currentData().toString();
}

QString AiServicePicker::model() const
{
    const QString typed = modelBox->currentText().trimmed();
    return typed.isEmpty() ? Util::currentAiModel(provider()) : typed;
}

QString AiServicePicker::key()
{
    const QString k = aiKey(this, provider());
    updateKeyStatus();
    return k;
}

bool AiServicePicker::hasKey() const
{
    return !Util::loadAiKey(provider()).isEmpty();
}

bool AiServicePicker::readsPhotos() const
{
    const auto info = Util::aiProvider(provider());
    return Util::aiReadsPictures(info.id, model()) || !info.visionModel.isEmpty();
}

void AiServicePicker::reload()
{
    softReload();
}

void AiServicePicker::fillProviders(const QString &select)
{
    reloading = true;
    providerBox->clear();
    for (const auto &p : Util::aiProviders())
        providerBox->addItem(p.custom ? p.name + tr(" (custom)") : p.name, p.id);
    providerBox->setCurrentIndex(std::max(0, providerBox->findData(select)));
    reloading = false;
    if (SettingsManager::get("AI/Provider").toString() != provider())
        SettingsManager::set("AI/Provider", provider());
    loadModels();
    updateKeyStatus();
    if (pendingFirstModel)
        refreshModels(true);
    changed();
}

void AiServicePicker::loadModels()
{
    reloading = true;
    const QString current = Util::currentAiModel(provider());
    modelBox->clear();
    QStringList items = Util::cachedAiModels(provider());
    for (const QString &extra : QStringList{current, Util::aiProvider(provider()).defaultModel} +
                                    Util::backupAiModels(provider()))
    {
        if (!extra.isEmpty() && !items.contains(extra))
            items.prepend(extra);
    }
    modelBox->addItems(items);
    modelBox->setCurrentText(current);
    reloading = false;
    updateUi();
}

void AiServicePicker::updateUi()
{
    const auto info = Util::aiProvider(provider());
    editButton->setEnabled(info.custom);
    removeButton->setEnabled(info.custom);
    const QStringList backups = Util::backupAiModels(info.id);
    QString text = backups.isEmpty()
                       ? (info.custom ? tr("no backup models") : tr("a lighter model, chosen automatically"))
                       : backups.join(", ");
    if (SettingsHelper::isAIUseAnotherProviderWhenLimited())
        text += tr(", then your other services");
    backupLabel->setText(text);
    header->setText(tr("AI: %1 · %2").arg(info.name, model()));
}

void AiServicePicker::updateKeyStatus()
{
    const auto info = Util::aiProvider(provider());
    const bool has = hasKey();
    keyStatus->setText(has ? tr("Saved in your Keychain")
                       : info.keyUrl.isEmpty()
                           ? tr("No key yet: click Set Key...")
                           : tr("No key yet: <a href=\"%1\">get a free key</a>").arg(info.keyUrl));
}

void AiServicePicker::refreshModels(bool quiet)
{
    if (!listing.isNull())
        return; // already fetching
    const QString id = provider();
    const QString k = quiet ? Util::loadAiKey(id) : aiKey(this, id);
    updateKeyStatus();
    if (k.isEmpty())
    {
        pendingFirstModel = false;
        return;
    }
    refreshButton->setEnabled(false);
    refreshButton->setText(QString::fromUtf8("…"));
    log(tr("Listing the models of %1...").arg(Util::aiProvider(id).name));
    listing = Util::listAiModelsAsync(id, k, this, [this, id](const QStringList &models, const QString &error) {
        refreshButton->setEnabled(true);
        refreshButton->setText(QString::fromUtf8("↻"));
        const bool takeFirst = pendingFirstModel;
        pendingFirstModel = false;
        if (models.isEmpty())
        {
            log(tr("Could not list the models of %1 (%2). Type a model name in the Model box.")
                    .arg(Util::aiProvider(id).name, error));
            return;
        }
        if (id != provider())
            return; // you chose another service meanwhile
        QString pick = model();
        if (takeFirst || pick.isEmpty())
            pick = models.first();
        if (!models.contains(pick) && !Util::aiProvider(id).custom)
        {
            const QString better = Util::pickAiModel(id, models, false);
            if (!better.isEmpty())
                pick = better;
        }
        Util::setCurrentAiModel(id, pick);
        loadModels();
        log(tr("%1 models found.").arg(models.size()));
        changed();
    });
}

void AiServicePicker::changed()
{
    updateUi();
    if (onChanged)
        onChanged();
    for (const auto &other : pickers())
    {
        if (!other.isNull() && other != this)
        {
            QPointer<AiServicePicker> target = other;
            QMetaObject::invokeMethod(
                target.data(),
                [target] {
                    if (!target.isNull())
                        target->softReload();
                },
                Qt::QueuedConnection);
        }
    }
}

void AiServicePicker::softReload()
{
    reloading = true;
    providerBox->clear();
    for (const auto &p : Util::aiProviders())
        providerBox->addItem(p.custom ? p.name + tr(" (custom)") : p.name, p.id);
    providerBox->setCurrentIndex(std::max(0, providerBox->findData(Util::currentAiProvider())));
    reloading = false;
    loadModels();
    updateKeyStatus();
    if (onChanged)
        onChanged();
}

void AiServicePicker::log(const QString &message)
{
    if (onLog)
        onLog(message);
}

void AiServicePicker::chooseBackups()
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
    loadModels();
    changed();
}

QString AiServicePicker::editCustomProvider(const QString &id)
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

    pendingFirstModel = p.defaultModel.isEmpty(); // list the models (in the background) and take the first
    return p.id;
}


} // namespace Widgets
