#include "app_controller.h"
#include "diagnostics.h"

#include "browser_window.h"
#include "seb_session.h"
#include "ui/runtime_window.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QTimer>
#include <QTextStream>

AppController::AppController(QObject *parent)
    : QObject(parent)
{
}

AppController::~AppController() = default;

bool AppController::launch(const QString &resource, QString *error)
{
    seb::diagnostics::log("configuration.open", {{"active_session", seb::diagnostics::id(session_.get())},
        {"resource", seb::diagnostics::url(QUrl::fromUserInput(resource))}});
    seb::ResourceLoadResult loaded;
    if (resource.trimmed().isEmpty()) {
        loaded.ok = true;
        loaded.settings = seb::defaultSettings();
    } else {
        loaded = seb::loadSettingsFromResource(resource, [this](bool hashed) {
            bool accepted = false;
            const QString text = QInputDialog::getText(
                mainWindow_,
                hashed ? QStringLiteral("SEB Password Required") : QStringLiteral("SEB Password Required"),
                hashed
                    ? QStringLiteral("Enter the administrator password for this client-configuration SEB file.")
                    : QStringLiteral("Enter the password for this SEB configuration file."),
                QLineEdit::Password,
                QString(),
                &accepted);
            return accepted ? text : QString();
        });
    }

    seb::diagnostics::log("configuration.result", {{"ok", loaded.ok}, {"browser_fallback", loaded.openInBrowser},
        {"config_fingerprint", seb::diagnostics::fingerprint(loaded.settings.browser.configurationKey)}});
    if (!loaded.ok) {
        if (error) {
            *error = loaded.error;
        }
        return false;
    }

    if (loaded.openInBrowser && mainWindow_) {
        mainWindow_->navigateTo(loaded.browserUrl);
        return true;
    }

    return applySettings(loaded.settings, loaded.warnings, error);
}

bool AppController::launchResolved(const seb::SebSettings &settings, const QStringList &warnings, QString *error)
{
    return applySettings(settings, warnings, error);
}

bool AppController::applySettings(const seb::SebSettings &settings, const QStringList &warnings, QString *error)
{
    const bool sameConfig = session_ &&
        !session_->settings().browser.configurationKey.isEmpty() &&
        session_->settings().browser.configurationKey == settings.browser.configurationKey;

    seb::diagnostics::log("session.apply", {{"previous_session", seb::diagnostics::id(session_.get())},
        {"start_url", seb::diagnostics::url(QUrl(settings.browser.startUrl))},
        {"config_fingerprint", seb::diagnostics::fingerprint(settings.browser.configurationKey)},
        {"same_config", sameConfig},
        {"send_config_key", settings.browser.sendConfigurationKey},
        {"send_browser_key", settings.browser.sendBrowserExamKey},
        {"clear_cookies_on_start", settings.browser.deleteCookiesOnStartup}});

    // If the same config is re-applied (e.g. Moodle's autoreconfigureseb triggered
    // by a stale key hash on a redirect-following request), reuse the current session
    // and navigate directly to the start URL.  A direct navigation — unlike a
    // redirect-following request — sends the correct key hash, so Moodle will accept
    // it.  Recreating the session would wipe the login cookie from the temp profile.
    if (sameConfig && mainWindow_ && !settings.browser.deleteCookiesOnStartup) {
        seb::diagnostics::log("session.reuse", {{"start_url", seb::diagnostics::url(QUrl(settings.browser.startUrl))}});
        mainWindow_->navigateTo(QUrl(settings.browser.startUrl));
        return true;
    }

    seb::SebSettings finalSettings = settings;

    bool currentBypass = false;
    if (session_) {
        currentBypass = session_->settings().devBypass;
    }

    if (currentBypass || finalSettings.devBypass) {
        seb::applyDevBypassOverrides(finalSettings);
    }

    if (!finalSettings.browser.enableBrowser) {
        if (error) {
            *error = QStringLiteral("The loaded configuration disables the browser.");
        }
        return false;
    }

    QTextStream err(stderr);
    for (const QString &warning : warnings) {
        err << "warning: " << warning << Qt::endl;
    }

    if (!runtimeWindow_) {
        runtimeWindow_ = std::make_unique<RuntimeWindow>();
    }
    runtimeWindow_->setVersionText(
        QCoreApplication::applicationVersion(),
        QCoreApplication::applicationVersion());
    runtimeWindow_->setStatusText(QStringLiteral("Starting Safe Exam Browser"));
    runtimeWindow_->show();
    runtimeWindow_->raise();
    runtimeWindow_->activateWindow();

    QElapsedTimer startupTimer;
    startupTimer.start();

    auto nextSession = std::make_unique<SebSession>(
        finalSettings,
        [this](const QString &resource, QWidget *parent) {
            QString error;
            if (launch(resource, &error)) {
                return true;
            }

            QMessageBox::critical(parent, QStringLiteral("Failed to Open SEB Resource"), error);
            return false;
        },
        this);

    BrowserWindow *nextWindow = nextSession->createWindow(nextSession->initialUrl(), true);
    runtimeWindow_->setStatusText(QStringLiteral("Opening secure browser window"));

    const qint64 remaining = 5000 - startupTimer.elapsed();
    if (remaining > 0) {
        QEventLoop loop;
        QTimer::singleShot(static_cast<int>(remaining), &loop, &QEventLoop::quit);
        loop.exec();
    }

    seb::diagnostics::log("session.replace_window", {{"old_window", seb::diagnostics::id(mainWindow_)},
        {"new_window", seb::diagnostics::id(nextWindow)}, {"new_session", seb::diagnostics::id(nextSession.get())}});
    nextWindow->show();
    runtimeWindow_->hide();

    if (mainWindow_) {
        mainWindow_->hide();
        mainWindow_->deleteLater();
        mainWindow_ = nullptr;
    }

    if (session_) {
        session_.release()->deleteLater();
    }
    
    mainWindow_ = nextWindow;
    session_ = std::move(nextSession);

    return true;
}
