// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QString>
namespace shdigi::ios {
// Opens the iPadOS share sheet for a local file (Save to Files, AirDrop, Mail…).
bool shareFile(const QString& path, QString& error);
}
