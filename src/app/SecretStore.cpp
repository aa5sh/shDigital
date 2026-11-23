// SPDX-License-Identifier: GPL-3.0-or-later
#include "SecretStore.hpp"

#include <QHash>
#include <QSettings>
#include <QtGlobal>
#include <mutex>

#if defined(Q_OS_MACOS) || defined(Q_OS_IOS)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#elif defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincred.h>
#endif

namespace {
constexpr auto service = "org.aa5sh.shdigital";

std::mutex& cacheMutex() { static std::mutex mutex; return mutex; }
QHash<QString, std::optional<QString>>& cache() {
  static QHash<QString, std::optional<QString>> values;
  return values;
}

bool memoryOnly() {
  static const bool enabled = qEnvironmentVariable("SHDIGI_SECRET_STORE") == QLatin1String("memory");
  return enabled;
}

#if defined(Q_OS_MACOS) || defined(Q_OS_IOS)
struct CfRelease {
  CFTypeRef ref;
  ~CfRelease() { if (ref) CFRelease(ref); }
};

CFStringRef cfString(const QString& text) {
  const auto utf8 = text.toUtf8();
  return CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8*>(utf8.constData()),
                                 utf8.size(), kCFStringEncodingUTF8, false);
}

CFMutableDictionaryRef baseQuery(CFStringRef account) {
  auto* query = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
                                          &kCFTypeDictionaryValueCallBacks);
  CFStringRef serviceName = cfString(QString::fromLatin1(service));
  CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
  CFDictionarySetValue(query, kSecAttrService, serviceName);
  CFDictionarySetValue(query, kSecAttrAccount, account);
  CFRelease(serviceName);
  return query;
}

std::optional<std::optional<QString>> platformRead(const QString& key) {
  CFStringRef account = cfString(key);
  CfRelease accountGuard{account};
  auto* query = baseQuery(account);
  CfRelease queryGuard{query};
  CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
  CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);
  CFTypeRef result = nullptr;
  const auto status = SecItemCopyMatching(query, &result);
  CfRelease resultGuard{result};
  if (status == errSecItemNotFound) return std::optional<QString>{};
  if (status != errSecSuccess || !result) return std::nullopt;
  const auto data = static_cast<CFDataRef>(result);
  return std::optional<QString>{QString::fromUtf8(
      reinterpret_cast<const char*>(CFDataGetBytePtr(data)), CFDataGetLength(data))};
}

bool platformWrite(const QString& key, const QString& value) {
  CFStringRef account = cfString(key);
  CfRelease accountGuard{account};
  const auto utf8 = value.toUtf8();
  CFDataRef data = CFDataCreate(nullptr, reinterpret_cast<const UInt8*>(utf8.constData()), utf8.size());
  CfRelease dataGuard{data};
  auto* query = baseQuery(account);
  CfRelease queryGuard{query};
  auto* update = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
                                           &kCFTypeDictionaryValueCallBacks);
  CfRelease updateGuard{update};
  CFDictionarySetValue(update, kSecValueData, data);
  auto status = SecItemUpdate(query, update);
  if (status == errSecItemNotFound) {
    CFDictionarySetValue(query, kSecValueData, data);
    CFDictionarySetValue(query, kSecAttrAccessible, kSecAttrAccessibleAfterFirstUnlock);
    status = SecItemAdd(query, nullptr);
  }
  return status == errSecSuccess;
}

bool platformRemove(const QString& key) {
  CFStringRef account = cfString(key);
  CfRelease accountGuard{account};
  auto* query = baseQuery(account);
  CfRelease queryGuard{query};
  const auto status = SecItemDelete(query);
  return status == errSecSuccess || status == errSecItemNotFound;
}
#elif defined(Q_OS_WIN)
std::wstring target(const QString& key) {
  return (QString::fromLatin1(service) + QLatin1Char('/') + key).toStdWString();
}

std::optional<std::optional<QString>> platformRead(const QString& key) {
  PCREDENTIALW credential = nullptr;
  if (!CredReadW(target(key).c_str(), CRED_TYPE_GENERIC, 0, &credential)) {
    if (GetLastError() == ERROR_NOT_FOUND) return std::optional<QString>{};
    return std::nullopt;
  }
  const auto value = QString::fromUtf8(reinterpret_cast<const char*>(credential->CredentialBlob),
                                       static_cast<qsizetype>(credential->CredentialBlobSize));
  CredFree(credential);
  return std::optional<QString>{value};
}

bool platformWrite(const QString& key, const QString& value) {
  auto name = target(key);
  auto utf8 = value.toUtf8();
  CREDENTIALW credential{};
  credential.Type = CRED_TYPE_GENERIC;
  credential.TargetName = name.data();
  credential.CredentialBlobSize = static_cast<DWORD>(utf8.size());
  credential.CredentialBlob = reinterpret_cast<LPBYTE>(utf8.data());
  credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
  return CredWriteW(&credential, 0);
}

bool platformRemove(const QString& key) {
  return CredDeleteW(target(key).c_str(), CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
}
#else
// No system credential store is linked on this platform; keep the previous
// owner-only settings-file behavior.
QString settingsKey(const QString& key) { return QStringLiteral("secrets/") + key; }

std::optional<std::optional<QString>> platformRead(const QString& key) {
  const QSettings settings;
  if (!settings.contains(settingsKey(key))) return std::optional<QString>{};
  return std::optional<QString>{settings.value(settingsKey(key)).toString()};
}

bool platformWrite(const QString& key, const QString& value) {
  QSettings settings;
  settings.setValue(settingsKey(key), value);
  settings.sync();
  return settings.status() == QSettings::NoError;
}

bool platformRemove(const QString& key) {
  QSettings settings;
  settings.remove(settingsKey(key));
  return true;
}
#endif
}  // namespace

namespace SecretStore {
std::optional<QString> read(const QString& key) {
  std::lock_guard lock(cacheMutex());
  if (const auto found = cache().constFind(key); found != cache().cend()) return *found;
  if (memoryOnly()) return std::nullopt;
  const auto value = platformRead(key);
  if (!value) return std::nullopt;  // Store unavailable: retry on the next read.
  cache().insert(key, *value);
  return *value;
}

bool write(const QString& key, const QString& value) {
  std::lock_guard lock(cacheMutex());
  if (!memoryOnly() && !platformWrite(key, value)) return false;
  cache().insert(key, value);
  return true;
}

bool remove(const QString& key) {
  std::lock_guard lock(cacheMutex());
  if (!memoryOnly() && !platformRemove(key)) return false;
  cache().insert(key, std::nullopt);
  return true;
}
}  // namespace SecretStore
