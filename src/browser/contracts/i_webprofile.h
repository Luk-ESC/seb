#pragma once

#include <QObject>
#include <QtGlobal>
#include <QString>
#include <QStringList>

QT_BEGIN_NAMESPACE
class QUrl;
QT_END_NAMESPACE

namespace seb::browser::contracts {
class IRequestInterceptor;
}

namespace seb::browser::contracts {

class IWebProfile : public QObject
{
    Q_OBJECT

public:
    explicit IWebProfile(QObject *parent = nullptr) : QObject(parent) {}
    virtual ~IWebProfile() = default;

    virtual void setPersistentStoragePath(const QString &path) = 0;
    virtual void setCachePath(const QString &path) = 0;
    virtual void setDownloadPath(const QString &path) = 0;
    
    // Settings equivalent to QWebEngineSettings
    virtual void setPdfViewerEnabled(bool enabled) = 0;
    virtual void setSpellCheckEnabled(bool enabled) = 0;
    virtual void setSpellCheckLanguages(const QStringList &languages) = 0;
    virtual void setHttpUserAgent(const QString &userAgent) = 0;
    virtual void setDevBypass(bool enabled) = 0;
    virtual void setUrlRequestInterceptor(IRequestInterceptor *interceptor) = 0;
    virtual void deleteAllCookies() = 0;

signals:
    // The browser owns the request, including authentication and POST data.
    void downloadRequested(const QUrl &url, const QString &suggestedFilename, const QString &mimeType, bool &accepted, QString &downloadDirectory);
    void downloadFinished(const QString &path, bool successful);
};

}  // namespace seb::browser::contracts
