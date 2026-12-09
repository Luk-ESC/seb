#pragma once

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QMutex>
#include <QMutexLocker>
#include <cstdio>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

namespace seb::diagnostics {
inline bool enabled()
{
    static const bool value = qEnvironmentVariableIntValue("SEB_DIAGNOSTICS") == 1;
    return value;
}

inline QString id(const void *object)
{
    return QString::number(reinterpret_cast<quintptr>(object), 16);
}

inline QString fingerprint(const QString &value)
{
    return value.isEmpty() ? QString() : QString::fromLatin1(
        QCryptographicHash::hash(value.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
}

inline QString url(const QUrl &value)
{
    // Never log credentials, query values, fragments or data: payloads.
    if (value.isLocalFile()) return QStringLiteral("file:[local configuration]");
    const QString scheme = value.scheme().toLower();
    if (scheme != "http" && scheme != "https" && scheme != "seb" && scheme != "sebs") {
        return scheme + QStringLiteral(":[redacted]");
    }
    return value.adjusted(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment).toString()
        + (value.hasQuery() ? QStringLiteral("?[redacted]") : QString());
}

inline void log(const char *event, QJsonObject fields = {})
{
    if (!enabled()) return;
    fields.insert(QStringLiteral("event"), QString::fromLatin1(event));
    fields.insert(QStringLiteral("time"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    fields.insert(QStringLiteral("pid"), QCoreApplication::applicationPid());
    // Write directly to stderr: desktop Qt builds may route qInfo to journald,
    // which would otherwise leave the launcher's redirected log empty.
    const QByteArray line = "SEB_DIAG " + QJsonDocument(fields).toJson(QJsonDocument::Compact) + '\n';
    static QMutex mutex;
    const QMutexLocker lock(&mutex);
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stderr);
    std::fflush(stderr);
}
} // namespace seb::diagnostics
