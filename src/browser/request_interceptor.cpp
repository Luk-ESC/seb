#include "request_interceptor.h"
#include "../diagnostics.h"

#include <QUrl>

namespace seb::browser {

RequestInterceptor::RequestInterceptor(const seb::SebSettings &settings)
    : settings_(settings)
    , filter_(settings.browser.filter)
    , keyGenerator_(settings)
{
}

void RequestInterceptor::interceptRequest(contracts::IRequest &request)
{
    const QUrl requestUrl = request.requestUrl();
    if (!requestUrl.isValid()) {
        return;
    }

    if (requestUrl.scheme() == QStringLiteral("mailto")) {
        request.block(true);
        return;
    }

    if (requestUrl.scheme() == QStringLiteral("seb") || requestUrl.scheme() == QStringLiteral("sebs")) {
        if (settings_.browser.allowConfigurationDownloads) {
            request.redirect(replaceSebScheme(requestUrl));
        } else {
            request.block(true);
        }
        return;
    }

    const FilterDecision decision = filter_.evaluate(requestUrl, request.resourceType());
    if (decision == FilterDecision::Block) {
        seb::diagnostics::log("request.blocked", {{"url", seb::diagnostics::url(requestUrl)}});
        request.block(true);
        return;
    }

    const bool appendHeaders = shouldAppendHeaders(request);
    if (seb::diagnostics::enabled() && (request.resourceType() == contracts::ResourceType::MainFrame ||
        request.resourceType() == contracts::ResourceType::NavigationPreloadMainFrame)) {
        // url_normalized is the exact string fed into the key hash — log it so we
        // can compare against what the server (e.g. Moodle's $FULLME) expects.
        const QString normalizedUrl = requestUrl.adjusted(QUrl::RemoveFragment).toString();
        seb::diagnostics::log("request.main_frame", {{"url", seb::diagnostics::url(requestUrl)},
            {"url_fingerprint", seb::diagnostics::fingerprint(requestUrl.toString())},
            {"url_normalized", normalizedUrl},
            {"config_fingerprint", seb::diagnostics::fingerprint(settings_.browser.configurationKey)},
            {"config_header", appendHeaders && settings_.browser.sendConfigurationKey && !settings_.browser.configurationKey.isEmpty()},
            {"browser_header", appendHeaders && settings_.browser.sendBrowserExamKey},
            {"browser_key_override", !settings_.browser.customBrowserExamKey.isEmpty()}});
    }
    if (appendHeaders) {
        if (settings_.browser.sendConfigurationKey && !settings_.browser.configurationKey.isEmpty()) {
            request.setHttpHeader("X-SafeExamBrowser-ConfigKeyHash", keyGenerator_.configurationKeyHash(requestUrl));
        }
        if (settings_.browser.sendBrowserExamKey) {
            request.setHttpHeader("X-SafeExamBrowser-RequestHash", keyGenerator_.requestHash(requestUrl));
        }
    }
}

bool RequestInterceptor::shouldAppendHeaders(const contracts::IRequest &request) const
{
    const auto type = request.resourceType();
    if (type == contracts::ResourceType::MainFrame ||
        type == contracts::ResourceType::NavigationPreloadMainFrame) {
        return true;
    }

    return sameHost(request.firstPartyUrl(), request.requestUrl());
}

bool RequestInterceptor::sameHost(const QUrl &lhs, const QUrl &rhs)
{
    return lhs.isValid() && rhs.isValid() && lhs.host().compare(rhs.host(), Qt::CaseInsensitive) == 0;
}

QUrl RequestInterceptor::replaceSebScheme(const QUrl &url)
{
    QUrl replaced(url);
    if (url.scheme() == QStringLiteral("seb")) {
        replaced.setScheme(QStringLiteral("http"));
    } else if (url.scheme() == QStringLiteral("sebs")) {
        replaced.setScheme(QStringLiteral("https"));
    }
    return replaced;
}


}  // namespace seb::browser
