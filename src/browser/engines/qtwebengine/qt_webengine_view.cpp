#include "qt_webengine_view.h"
#include "../../../diagnostics.h"

#if SEB_HAS_QTWEBENGINE
#include "qt_webengine_profile.h"
#include <QWebEngineView>
#include <QWebEngineHistory>
#include <QWebEngineLoadingInfo>
#include <QWebEngineNewWindowRequest>
#include <QWebEngineScript>
#include <QWebEngineScriptCollection>
#include <QAuthenticator>

namespace seb::browser {

class InterceptingPage : public QWebEnginePage
{
public:
    InterceptingPage(QWebEngineProfile *profile, QtWebEngineWebView *wrapper, QObject *parent = nullptr)
        : QWebEnginePage(profile, parent), wrapper_(wrapper) {}

protected:
    bool acceptNavigationRequest(const QUrl &url, QWebEnginePage::NavigationType type, bool isMainFrame) override
    {
        const bool allowed = !wrapper_->delegate() || wrapper_->delegate()(url, isMainFrame);
        if (isMainFrame) {
            seb::diagnostics::log("navigation", {{"page", seb::diagnostics::id(this)},
                {"url", seb::diagnostics::url(url)}, {"type", static_cast<int>(type)}, {"allowed", allowed}});
        }
        if (!allowed) return false;
        return QWebEnginePage::acceptNavigationRequest(url, type, isMainFrame);
    }
    
private:
    QtWebEngineWebView *wrapper_;
};

QtWebEngineWebView::QtWebEngineWebView(QtWebEngineProfile *profile, QWidget *parent)
    : IWebView(parent)
{
    view_ = new QWebEngineView(parent);
    auto *page = new InterceptingPage(profile->nativeProfile(), this, view_);
    view_->setPage(page);
    if (seb::diagnostics::enabled()) {
        const QString pageId = seb::diagnostics::id(page);
        seb::diagnostics::log("page.create", {{"page", pageId}, {"profile", seb::diagnostics::id(profile)}});
        connect(page, &QWebEnginePage::loadingChanged, this, [pageId](const QWebEngineLoadingInfo &info) {
            seb::diagnostics::log("page.loading", {{"page", pageId}, {"url", seb::diagnostics::url(info.url())},
                {"status", static_cast<int>(info.status())}, {"error_page", info.isErrorPage()},
                {"error_domain", static_cast<int>(info.errorDomain())}, {"error_code", info.errorCode()}});
        });
        connect(page, &QWebEnginePage::renderProcessTerminated, this,
                [pageId](QWebEnginePage::RenderProcessTerminationStatus status, int code) {
            seb::diagnostics::log("page.renderer_terminated", {{"page", pageId},
                {"status", static_cast<int>(status)}, {"exit_code", code}});
        });
        connect(page, &QWebEnginePage::loadFinished, this, [page, pageId](bool ok) {
            if (!ok) return;
            const QString safeUrl = seb::diagnostics::url(page->url());
            // Return booleans only. Never copy page text, input values or cookies into logs.
            page->runJavaScript(QStringLiteral(R"JS(
                (() => {
                    const text = document.body ? document.body.innerText : '';
                    const api = window.SafeExamBrowser || window.safeExamBrowser;
                    return {
                        login_form: !!document.querySelector('input[type="password"]'),
                        keys_rejected: /keys could not be validated/i.test(text),
                        launch_prompt: /Launch Safe Exam Browser/i.test(text),
                        seb_api: !!api,
                        seb_security: !!(api && api.security)
                    };
                })()
            )JS"), [pageId, safeUrl](const QVariant &result) {
                const QVariantMap values = result.toMap();
                QJsonObject fields{{"page", pageId}, {"url", safeUrl}, {"probe_ok", !values.isEmpty()}};
                for (const QString &key : {QStringLiteral("login_form"), QStringLiteral("keys_rejected"),
                     QStringLiteral("launch_prompt"), QStringLiteral("seb_api"), QStringLiteral("seb_security")}) {
                    fields.insert(key, values.value(key).toBool());
                }
                seb::diagnostics::log("page.markers", fields);
            });
        });
    }

#if defined(QT_DEBUG) || defined(SEB_DEV_BYPASS_OPTION)
    if (profile->devBypass()) {
        QWebEngineScript script;
        script.setName(QStringLiteral("seb-stealth"));
        script.setSourceCode(QStringLiteral(
            "(function() {"
            "  const mask = (obj, prop, val) => {"
            "    try { Object.defineProperty(obj, prop, { get: () => val, enumerable: true, configurable: true }); } catch (e) {}"
            "  };"
            "  mask(navigator, 'webdriver', false);"
            "  mask(navigator, 'plugins', [1, 2, 3, 4, 5]);"
            "  mask(navigator, 'languages', ['en-US', 'en']);"
            "  window.chrome = { runtime: {} };"
            "  mask(document, 'hidden', false);"
            "  mask(document, 'visibilityState', 'visible');"
            "  window.addEventListener('blur', e => e.stopImmediatePropagation(), true);"
            "  document.addEventListener('blur', e => e.stopImmediatePropagation(), true);"
            "  window.addEventListener('mouseleave', e => e.stopImmediatePropagation(), true);"
            "})();"
        ));
        script.setInjectionPoint(QWebEngineScript::DocumentCreation);
        script.setWorldId(QWebEngineScript::MainWorld);
        script.setRunsOnSubFrames(true);
        profile->nativeProfile()->scripts()->insert(script);
    }
#endif

    connect(view_, &QWebEngineView::urlChanged, this, &QtWebEngineWebView::urlChanged);
    connect(view_, &QWebEngineView::titleChanged, this, &QtWebEngineWebView::titleChanged);
    
    connect(page, &QWebEnginePage::newWindowRequested, this, [this, page](auto &request) {
        seb::diagnostics::log("page.popup_requested", {{"page", seb::diagnostics::id(page)},
            {"url", seb::diagnostics::url(request.requestedUrl())}});
        bool handled = false;
        emit this->newWindowRequested(request.requestedUrl(), handled);
        if (handled) {
            // In our simplified API we handle the window opening externally, so we drop the request object.
        }
    });

    connect(page, &QWebEnginePage::proxyAuthenticationRequired,
            this, &QtWebEngineWebView::proxyAuthenticationRequired);
}

QtWebEngineWebView::~QtWebEngineWebView()
{
    // delete view_; // Parent ownership will handle this usually, but view_ is a QWidget.
}

QWidget *QtWebEngineWebView::widget() const
{
    return view_;
}

QUrl QtWebEngineWebView::url() const
{
    return view_->url();
}

void QtWebEngineWebView::setUrl(const QUrl &url)
{
    view_->setUrl(url);
}

void QtWebEngineWebView::back()
{
    view_->back();
}

void QtWebEngineWebView::forward()
{
    view_->forward();
}

void QtWebEngineWebView::reload()
{
    view_->reload();
}

void QtWebEngineWebView::openDevTools()
{
    auto *devTools = new QWebEngineView();
    auto *devPage = new QWebEnginePage(view_->page()->profile(), devTools);
    view_->page()->setDevToolsPage(devPage);
    devTools->setPage(devPage);
    devTools->setAttribute(Qt::WA_DeleteOnClose);
    devTools->resize(1100, 700);
    devTools->show();
}

bool QtWebEngineWebView::canGoBack() const
{
    return view_->history()->canGoBack();
}

bool QtWebEngineWebView::canGoForward() const
{
    return view_->history()->canGoForward();
}

void QtWebEngineWebView::findText(const QString &text)
{
    view_->page()->findText(QString());
    view_->page()->findText(text);
}

void QtWebEngineWebView::setNavigationRequestDelegate(contracts::IWebView::NavigationRequestDelegate delegate)
{
    navigationDelegate_ = std::move(delegate);
}

}  // namespace seb::browser
#endif
