// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

namespace html {
//! Sanitize an HTML fragment against the Matrix rich-text allowlist.
QString
sanitize(const QString &raw);
}
