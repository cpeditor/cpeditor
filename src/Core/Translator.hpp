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

#ifndef TRANSLATOR_HPP
#define TRANSLATOR_HPP

#include <QLocale>
#include <QObject>

class QTranslator;

namespace Core
{
class Translator : public QObject
{
    Q_OBJECT

  public:
    static void setLocale();

    // Fall back to a CLDR or C locale when the system locale uses U+3007 as zeroDigit.
    static void sanitizeDefaultLocale(const QLocale &systemLocale);

    static QLocale fallbackLocaleForBrokenZeroDigit(const QLocale &locale);

    static QString langSuffix();

    static QString langCode();

  private:
    static QString langName();

    static QTranslator *translator;
};
} // namespace Core

#endif // TRANSLATOR_HPP
