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

#ifndef UTIL_COMPILEHINTS_HPP
#define UTIL_COMPILEHINTS_HPP

#include <QStringList>

namespace Util
{
/**
 * Plain-English hints for common C++ compiler errors (GCC and Clang), e.g.
 * "Line 12: a ';' is missing ...". At most `limit` hints, without duplicates.
 */
QStringList compileErrorHints(const QString &compilerOutput, int limit = 6);
} // namespace Util

#endif // UTIL_COMPILEHINTS_HPP
