// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QString>
#include <optional>

// Stores credentials in the operating system's secure store: the Keychain on
// macOS/iOS and Credential Manager on Windows. Other platforms fall back to
// the owner-only application settings file. Results are cached for the life
// of the process so frequent profile reads do not query the OS store.
// Setting SHDIGI_SECRET_STORE=memory keeps secrets in process memory only
// (used by the tests so they never touch the user's real keychain).
namespace SecretStore {
[[nodiscard]] std::optional<QString> read(const QString& key);
[[nodiscard]] bool write(const QString& key, const QString& value);
bool remove(const QString& key);
}  // namespace SecretStore
