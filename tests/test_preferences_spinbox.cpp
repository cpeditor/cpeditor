/*
 * Copyright (C) 2026 Ashar Khan <ashar786khan@gmail.com>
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

#include "Core/EventLogger.hpp"
#include "Core/Translator.hpp"
#include "Settings/PreferencesWindow.hpp"
#include "Settings/SettingsInfo.hpp"
#include "Settings/SettingsManager.hpp"
#include "Settings/ValueWrapper.hpp"
#include "Widgets/ContestDialog.hpp"
#include <QLineEdit>
#include <QLocale>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTest>
#include <QVariantList>
#include <array>

namespace
{
class LocaleGuard
{
  public:
    LocaleGuard() = default;
    ~LocaleGuard()
    {
        QLocale::setDefault(original);
    }

  private:
    QLocale original;
};
} // namespace

class TestPreferencesSpinBox : public QObject
{
    Q_OBJECT

  private:
    bool initialized = false;

  private slots:
    void initTestCase();
    void spinBoxWrapperUsesAsciiDigitsAcrossLocales() const;
    void preferencesWindowSpinBoxesFormatAndParseAsciiDigits() const;
    void contestDialogSpinBoxUsesAsciiDigits() const;
    void translatorFallbackLocalePreservesOrResetsToAsciiDigits() const;
};

void TestPreferencesSpinBox::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    Core::Log::init(0, false);
    SettingsInfo::updateSettingInfo();
    SettingsManager::init();
    initialized = true;
}

void TestPreferencesSpinBox::spinBoxWrapperUsesAsciiDigitsAcrossLocales() const
{
    QVERIFY(initialized);
    const LocaleGuard guard;

    const std::array<QLocale, 8> locales = {
        QLocale::c(),
        QLocale::system(),
        QLocale(QLocale::Chinese, QLocale::China),
        QLocale(QLocale::Chinese, QLocale::Taiwan),
        QLocale(QLocale::Arabic, QLocale::Egypt),
        QLocale(QLocale::Persian, QLocale::Iran),
        QLocale(QLocale::Bengali, QLocale::Bangladesh),
        QLocale(QLocale::German, QLocale::Germany),
    };

    for (const auto &loc : locales)
    {
        QLocale::setDefault(loc);

        SpinBoxWrapper wrapper;
        wrapper.init(nullptr, QVariantList{-1000000, 3600000, 1000});

        auto *spinBox = qobject_cast<QSpinBox *>(wrapper.coreWidget());
        QVERIFY(spinBox != nullptr);
        QCOMPARE(spinBox->locale(), QLocale::c());
        QCOMPARE(spinBox->locale().zeroDigit(), QStringLiteral("0"));

        wrapper.set(0);
        QCOMPARE(spinBox->text(), QStringLiteral("0"));

        wrapper.set(10000);
        QCOMPARE(spinBox->text(), QStringLiteral("10000"));

        wrapper.set(20000);
        QCOMPARE(spinBox->text(), QStringLiteral("20000"));

        wrapper.set(50000);
        QCOMPARE(spinBox->text(), QStringLiteral("50000"));

        wrapper.set(-42);
        QCOMPARE(spinBox->text(), QStringLiteral("-42"));

        auto *lineEdit = spinBox->findChild<QLineEdit *>();
        QVERIFY(lineEdit != nullptr);
        lineEdit->clear();
        QTest::keyClicks(lineEdit, QStringLiteral("12345"));
        QTest::keyClick(lineEdit, Qt::Key_Return);
        QCOMPARE(wrapper.get(), 12345);
        QCOMPARE(spinBox->text(), QStringLiteral("12345"));

        lineEdit->clear();
        QTest::keyClicks(lineEdit, QStringLiteral("-75"));
        QTest::keyClick(lineEdit, Qt::Key_Return);
        QCOMPARE(wrapper.get(), -75);
        QCOMPARE(spinBox->text(), QStringLiteral("-75"));
    }
}

void TestPreferencesSpinBox::preferencesWindowSpinBoxesFormatAndParseAsciiDigits() const
{
    QVERIFY(initialized);
    const LocaleGuard guard;
    QLocale::setDefault(QLocale(QLocale::Arabic, QLocale::Egypt));

    PreferencesWindow window(nullptr);
    const auto spinBoxes = window.findChildren<QSpinBox *>();
    QVERIFY(!spinBoxes.isEmpty());

    for (auto *spinBox : spinBoxes)
    {
        QCOMPARE(spinBox->locale(), QLocale::c());
        QCOMPARE(spinBox->locale().zeroDigit(), QStringLiteral("0"));
    }

    auto *timeLimitSpinBox = qobject_cast<QSpinBox *>(SettingsManager::getWidget(QStringLiteral("Default Time Limit")));
    QVERIFY(timeLimitSpinBox != nullptr);
    timeLimitSpinBox->setValue(10000);
    QCOMPARE(timeLimitSpinBox->text(), QStringLiteral("10000"));
    auto *timeLimitEdit = timeLimitSpinBox->findChild<QLineEdit *>();
    QVERIFY(timeLimitEdit != nullptr);
    timeLimitEdit->clear();
    QTest::keyClicks(timeLimitEdit, QStringLiteral("25000"));
    QTest::keyClick(timeLimitEdit, Qt::Key_Return);
    QCOMPARE(timeLimitSpinBox->value(), 25000);
    QCOMPARE(timeLimitSpinBox->text(), QStringLiteral("25000"));

    auto *tabWidthSpinBox = qobject_cast<QSpinBox *>(SettingsManager::getWidget(QStringLiteral("Tab Width")));
    QVERIFY(tabWidthSpinBox != nullptr);
    tabWidthSpinBox->setValue(4);
    QCOMPARE(tabWidthSpinBox->text(), QStringLiteral("4"));
}

void TestPreferencesSpinBox::contestDialogSpinBoxUsesAsciiDigits() const
{
    QVERIFY(initialized);
    const LocaleGuard guard;
    QLocale::setDefault(QLocale(QLocale::Arabic, QLocale::Egypt));

    Widgets::ContestDialog dialog(nullptr);
    auto *spinBox = dialog.findChild<QSpinBox *>();
    QVERIFY(spinBox != nullptr);
    QCOMPARE(spinBox->locale(), QLocale::c());

    spinBox->setValue(12);
    QCOMPARE(spinBox->text(), QStringLiteral("12"));
    auto *lineEdit = spinBox->findChild<QLineEdit *>();
    QVERIFY(lineEdit != nullptr);
    lineEdit->clear();
    QTest::keyClicks(lineEdit, QStringLiteral("20"));
    QTest::keyClick(lineEdit, Qt::Key_Return);
    QCOMPARE(spinBox->value(), 20);
    QCOMPARE(spinBox->text(), QStringLiteral("20"));
}

void TestPreferencesSpinBox::translatorFallbackLocalePreservesOrResetsToAsciiDigits() const
{
    QVERIFY(initialized);
    const LocaleGuard guard;

    const QLocale zhCn(QLocale::Chinese, QLocale::China);
    const QLocale zhFallback = Core::Translator::fallbackLocaleForBrokenZeroDigit(zhCn);
    QCOMPARE(zhFallback.language(), QLocale::Chinese);
    QCOMPARE(zhFallback.territory(), QLocale::China);
    QCOMPARE(zhFallback.zeroDigit(), QStringLiteral("0"));

    const QLocale arEg(QLocale::Arabic, QLocale::Egypt);
    const QLocale arFallback = Core::Translator::fallbackLocaleForBrokenZeroDigit(arEg);
    QCOMPARE(arFallback, QLocale::c());
    QCOMPARE(arFallback.zeroDigit(), QStringLiteral("0"));

    QLocale::setDefault(arEg);
    Core::Translator::sanitizeDefaultLocale(zhCn);
    QCOMPARE(QLocale(), arEg);
}

QTEST_MAIN(TestPreferencesSpinBox)

#include "test_preferences_spinbox.moc"
