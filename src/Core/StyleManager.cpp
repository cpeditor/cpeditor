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

#include "Core/StyleManager.hpp"
#include "Core/EventLogger.hpp"
#include "generated/SettingsHelper.hpp"
#include <QApplication>
#include <QPalette>
#include <QSettings>
#include <QStyle>
#include <QStyleFactory>

namespace Core
{

QPalette StyleManager::defaultPalette;
QString StyleManager::defaultStyle;
QString StyleManager::currentStyle = "default";

void StyleManager::setDefault()
{
    defaultPalette = qApp->palette();
    defaultStyle = qApp->style()->objectName();
    LOG_INFO(INFO_OF(defaultStyle));
}

bool StyleManager::setStyle(const QString &styleName)
{
    bool isValid = styleList().contains(styleName);
    if (!isValid)
    {
        LOG_ERR("Cannot set style " << styleName
                                    << ". No such style found supported on this platform. Supported styles are: ["
                                    << styleList().join(", ") << "]");
        return false;
    }

    if (currentStyle == styleName)
    {
        LOG_INFO("The style is not changed. " << INFO_OF(styleName));
        // Other appearance options (e.g. colorful buttons) may have changed
        qApp->setStyleSheet(currentStyle == "Modern Dark" ? modernDarkStyleSheet() : QString());
        return true;
    }

    currentStyle = styleName;

#ifdef Q_OS_WIN
    if (styleName == "Auto Fusion")
    {
        if (isWindowsDarkThemeForApps())
            currentStyle = "Dark Fusion";
        else
            currentStyle = "Light Fusion";
    }
#endif

    setPalette(currentStyle);
    qApp->setStyleSheet(currentStyle == "Modern Dark" ? modernDarkStyleSheet() : QString());

    if (currentStyle == "default")
    {
        qApp->setStyle(defaultStyle);
    }
    else if (currentStyle == "Light Fusion" || currentStyle == "Dark Fusion" || currentStyle == "Modern Dark")
    {
        qApp->setStyle("Fusion");
    }
    else
    {
        qApp->setStyle(currentStyle);
    }

    return true;
}

QStringList StyleManager::styleList()
{
    auto list = QStyleFactory::keys();

    if (list.contains("Fusion"))
    {
        list.removeAll("Fusion");
        list.append("Light Fusion");
        list.append("Dark Fusion");
        list.append("Modern Dark");

#ifdef Q_OS_WIN // On Windows we can check if we have dark theme enabled from system.
        list.append("Auto Fusion");
#endif
    }

    list.prepend("default");

    return list;
}

#ifdef Q_OS_WIN
bool StyleManager::isWindowsDarkThemeForApps()
{
    QSettings settings(R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize)",
                       QSettings::NativeFormat);
    return settings.value("AppsUseLightTheme") == 0;
}
#endif

void StyleManager::setPalette(const QString &styleName)
{
    if (styleName == "Light Fusion")
        qApp->setPalette(lightFusionPalette());
    else if (styleName == "Dark Fusion")
        qApp->setPalette(darkFusionPalette());
    else if (styleName == "Modern Dark")
        qApp->setPalette(modernDarkPalette());
    else
        qApp->setPalette(defaultPalette);
}

QPalette StyleManager::modernDarkPalette()
{
    QPalette p = defaultPalette;
    const QColor window(0x1f, 0x25, 0x2c);
    const QColor base(0x26, 0x2e, 0x36);
    const QColor button(0x2b, 0x33, 0x3c);
    const QColor text(0xd8, 0xde, 0xe9);
    const QColor disabled(0x65, 0x73, 0x7e);
    const QColor accent(0x5f, 0xb4, 0xb4);

    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, button);
    p.setColor(QPalette::ToolTipBase, base);
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::PlaceholderText, disabled);
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Disabled, QPalette::Text, disabled);
    p.setColor(QPalette::Disabled, QPalette::WindowText, disabled);
    p.setColor(QPalette::Button, button);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
    p.setColor(QPalette::BrightText, QColor(0xec, 0x5f, 0x66));
    p.setColor(QPalette::Link, QColor(0x66, 0x99, 0xcc));
    p.setColor(QPalette::Highlight, accent);
    p.setColor(QPalette::HighlightedText, QColor(0x1b, 0x21, 0x28));
    p.setColor(QPalette::Disabled, QPalette::HighlightedText, disabled);
    p.setColor(QPalette::Mid, QColor(0x3b, 0x45, 0x50));
    p.setColor(QPalette::Dark, QColor(0x17, 0x1c, 0x21));
    p.setColor(QPalette::Light, QColor(0x3b, 0x45, 0x50));
    return p;
}

QString StyleManager::modernDarkStyleSheet()
{
    return R"(
QPushButton { background: #2b333c; color: #d8dee9; border: 1px solid #3b4550; border-radius: 6px; padding: 5px 12px; }
QPushButton:hover { background: #343e48; border-color: #5fb4b4; }
QPushButton:pressed { background: #5fb4b4; color: #1b2128; }
QPushButton:disabled { color: #65737e; border-color: #2b333c; }
QToolButton { border-radius: 5px; padding: 3px; }
QToolButton:hover { background: #343e48; }
QTabWidget::pane { border: none; }
QTabBar::tab { background: #232a31; color: #a6acb9; padding: 6px 14px; margin-right: 2px;
               border-top-left-radius: 6px; border-top-right-radius: 6px; }
QTabBar::tab:selected { background: #303841; color: #ffffff; border-bottom: 2px solid #5fb4b4; }
QTabBar::tab:hover:!selected { background: #2b333c; color: #d8dee9; }
QLineEdit { background: #232a31; color: #d8dee9; border: 1px solid #3b4550; border-radius: 5px; padding: 3px 6px; }
QLineEdit:focus { border-color: #5fb4b4; }
QPlainTextEdit, QTextEdit, QTextBrowser, QListWidget, QTreeWidget, QTreeView, QTableWidget { border: 1px solid #2b333c; border-radius: 6px; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: #4f5b66; border-radius: 5px; min-height: 28px; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }
QScrollBar::handle:horizontal { background: #4f5b66; border-radius: 5px; min-width: 28px; }
QScrollBar::handle:hover { background: #65737e; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QMenuBar { background: #1f252c; }
QMenuBar::item { padding: 4px 10px; border-radius: 4px; }
QMenuBar::item:selected { background: #343e48; }
QMenu { background: #232a31; border: 1px solid #3b4550; border-radius: 6px; padding: 4px; }
QMenu::item { padding: 5px 22px; border-radius: 4px; }
QMenu::item:selected { background: #5fb4b4; color: #1b2128; }
QMenu::separator { height: 1px; background: #3b4550; margin: 4px 8px; }
QSplitter::handle { background: #1f252c; }
QToolTip { background: #232a31; color: #d8dee9; border: 1px solid #4f5b66; padding: 4px; }
QGroupBox { border: 1px solid #3b4550; border-radius: 6px; margin-top: 10px; padding-top: 6px; }
QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; color: #a6acb9; }
QStatusBar { background: #1b2128; color: #a6acb9; }
)" + QString(SettingsHelper::isColorfulButtons() ? R"(
QPushButton#compile { background: #6699cc; color: #1b2128; border: none; font-weight: bold; }
QPushButton#compile:hover { background: #82aedb; }
QPushButton#runOnly { background: #99c794; color: #1b2128; border: none; font-weight: bold; }
QPushButton#runOnly:hover { background: #b0d6ab; }
QPushButton#run { background: #5fb4b4; color: #1b2128; border: none; font-weight: bold; }
QPushButton#run:hover { background: #7cc6c6; }
QPushButton#submitButton { background: #f99157; color: #1b2128; border: none; font-weight: bold; }
QPushButton#submitButton:hover { background: #fbab7e; }
QPushButton#compile:disabled, QPushButton#runOnly:disabled, QPushButton#run:disabled,
QPushButton#submitButton:disabled { background: #3b4550; color: #65737e; }
)"
                                                 : "");
}

QPalette StyleManager::darkFusionPalette()
{
    QPalette darkPalette = defaultPalette;

    QColor darkColor = QColor(45, 45, 45);
    QColor disabledColor = QColor(127, 127, 127);

    darkPalette.setColor(QPalette::Window, darkColor);
    darkPalette.setColor(QPalette::WindowText, Qt::white);
    darkPalette.setColor(QPalette::Base, QColor(18, 18, 18));
    darkPalette.setColor(QPalette::AlternateBase, darkColor);
    darkPalette.setColor(QPalette::ToolTipBase, QColor(18, 18, 18));
    darkPalette.setColor(QPalette::ToolTipText, Qt::white);
    darkPalette.setColor(QPalette::Text, Qt::white);
    darkPalette.setColor(QPalette::Disabled, QPalette::Text, disabledColor);
    darkPalette.setColor(QPalette::Button, darkColor);
    darkPalette.setColor(QPalette::ButtonText, Qt::white);
    darkPalette.setColor(QPalette::Disabled, QPalette::ButtonText, disabledColor);
    darkPalette.setColor(QPalette::BrightText, Qt::red);
    darkPalette.setColor(QPalette::Link, QColor(42, 130, 218));
    darkPalette.setColor(QPalette::Highlight, QColor(42, 130, 218));
    darkPalette.setColor(QPalette::HighlightedText, Qt::white);
    darkPalette.setColor(QPalette::Disabled, QPalette::HighlightedText, disabledColor);

    return darkPalette;
}

QPalette StyleManager::lightFusionPalette()
{
    QPalette lightPalette = defaultPalette;

    QColor lightColor = QColor(210, 210, 210);
    QColor disabledColor = QColor(128, 128, 128);

    lightPalette.setColor(QPalette::Window, lightColor);
    lightPalette.setColor(QPalette::WindowText, Qt::black);
    lightPalette.setColor(QPalette::Base, QColor(237, 237, 237));
    lightPalette.setColor(QPalette::AlternateBase, lightColor);
    lightPalette.setColor(QPalette::ToolTipBase, QColor(237, 237, 237));
    lightPalette.setColor(QPalette::ToolTipText, Qt::black);
    lightPalette.setColor(QPalette::Text, Qt::black);
    lightPalette.setColor(QPalette::Disabled, QPalette::Text, disabledColor);
    lightPalette.setColor(QPalette::Button, lightColor);
    lightPalette.setColor(QPalette::ButtonText, Qt::black);
    lightPalette.setColor(QPalette::Disabled, QPalette::ButtonText, disabledColor);
    lightPalette.setColor(QPalette::BrightText, Qt::red);
    lightPalette.setColor(QPalette::Link, QColor(213, 115, 37));
    lightPalette.setColor(QPalette::Highlight, QColor(213, 115, 37));
    lightPalette.setColor(QPalette::HighlightedText, Qt::white);
    lightPalette.setColor(QPalette::Disabled, QPalette::HighlightedText, disabledColor);

    return lightPalette;
}

} // namespace Core
