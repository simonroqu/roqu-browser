/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Time.h>
#include <LibCore/File.h>
#include <LibURL/URL.h>
#include <LibWebView/SavedLogins.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/LadybirdButton.h>
#include <UI/Qt/PasswordStore.h>
#include <UI/Qt/Popover.h>
#include <UI/Qt/StringUtils.h>

#include <QButtonGroup>
#include <QFile>
#include <QFileDialog>
#include <QGridLayout>
#include <QLabel>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird::PasswordStore {

// ponytail: talks to the keyring through libsecret's secret-tool instead of D-Bus; link libsecret if that's too slow.
static QStringList const keyring_attributes { "application", "org.ladybird.Ladybird", "type", "saved-logins" };

static Vector<WebView::SavedLogin> s_logins;
static bool s_loaded { false };

// Pages that finished loading before the keyring answered, filled once it has.
struct PendingFill {
    URL::URL url;
    u64 view_id { 0 };
};
static Vector<PendingFill> s_pending_fills;

static void send_fill_script(URL::URL const& url, u64 view_id)
{
    if (auto script = WebView::saved_login_fill_script(s_logins, url); script.has_value())
        HubConnection::the().async_view_run_javascript(view_id, script.release_value());
}

static void finish_loading()
{
    s_loaded = true;
    for (auto const& pending : s_pending_fills)
        send_fill_script(pending.url, pending.view_id);
    s_pending_fills.clear();
}

static ErrorOr<Vector<WebView::SavedLogin>> logins_from_keyring_output(QProcess& process)
{
    if (process.exitStatus() != QProcess::NormalExit)
        return Error::from_string_literal("secret-tool crashed");
    auto output = process.readAllStandardOutput();
    // secret-tool exits with 1 and says nothing when there's no item yet.
    if (process.exitCode() != 0) {
        if (output.isEmpty() && process.readAllStandardError().isEmpty())
            return Vector<WebView::SavedLogin> {};
        return Error::from_string_literal("secret-tool could not read the keyring");
    }
    return WebView::parse_saved_logins(StringView { output.constData(), static_cast<size_t>(output.size()) });
}

void load()
{
    auto* process = new QProcess;
    QObject::connect(process, &QProcess::finished, [process] {
        if (auto logins = logins_from_keyring_output(*process); logins.is_error())
            warnln("Could not load saved logins: {}", logins.error());
        else
            s_logins = logins.release_value();
        finish_loading();
        process->deleteLater();
    });
    QObject::connect(process, &QProcess::errorOccurred, [process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        warnln("Could not load saved logins: secret-tool is not installed (package libsecret)");
        finish_loading();
        process->deleteLater();
    });
    process->start("secret-tool", QStringList { "lookup" } + keyring_attributes);
}

// Adds new_logins to the keyring.
static ErrorOr<void> save_logins(Vector<WebView::SavedLogin> new_logins)
{
    // Read the keyring again, so logins saved since the browser started (or that it could not load) are kept.
    QProcess lookup;
    lookup.start("secret-tool", QStringList { "lookup" } + keyring_attributes);
    if (!lookup.waitForFinished(-1))
        return Error::from_string_literal("secret-tool is not installed (package libsecret)");
    auto logins = TRY(logins_from_keyring_output(lookup));
    WebView::merge_saved_logins(logins, move(new_logins));

    QProcess store;
    store.start("secret-tool", QStringList { "store", "--label=Roqu Browser saved logins" } + keyring_attributes);
    auto json = WebView::serialize_saved_logins(logins);
    store.write(json.bytes_as_string_view().characters_without_null_termination(), static_cast<qint64>(json.bytes().size()));
    store.closeWriteChannel();
    if (!store.waitForFinished(-1) || store.exitStatus() != QProcess::NormalExit || store.exitCode() != 0)
        return Error::from_string_literal("secret-tool could not write to the keyring");

    s_logins = move(logins);
    return {};
}

static ErrorOr<size_t> import_csv_file(QString const& path)
{
    auto file = TRY(Core::File::open(ak_byte_string_from_qstring(path), Core::File::OpenMode::Read));
    auto csv = TRY(file->read_until_eof());
    auto new_logins = TRY(WebView::parse_login_csv(csv));
    auto count = new_logins.size();
    TRY(save_logins(move(new_logins)));
    return count;
}

// ponytail: every browser keeps its passwords encrypted its own way, so they come in through the CSV each one
// exports, not from its profile.
struct ImportSource {
    char const* name;
    char const* export_steps;
};
static constexpr ImportSource import_sources[] = {
    { "Zen", "Open about:logins in Zen, click ⋯ at the top right and choose Export Passwords." },
    { "Firefox", "Open about:logins in Firefox, click ⋯ at the top right and choose Export Passwords." },
    { "LibreWolf", "Open about:logins in LibreWolf, click ⋯ at the top right and choose Export Passwords." },
    { "Chrome", "Open chrome://password-manager/settings in Chrome and click Download file under Export passwords." },
    { "Chromium", "Open chrome://password-manager/settings in Chromium and click Download file under Export passwords." },
    { "Brave", "Open brave://password-manager/settings in Brave and click Download file under Export passwords." },
    { "Vivaldi", "Open vivaldi://password-manager/settings in Vivaldi and click Download file under Export passwords." },
    { "Edge", "Open edge://wallet/passwords in Edge, click ⋯ next to Passwords and choose Export passwords." },
    { "Safari", "In Safari, choose File → Export → Passwords, then copy the file to this computer." },
    { "Bitwarden", "In the Bitwarden web vault, open Tools → Export vault and pick the .csv format." },
    { "Other", "Any CSV with url, username and password columns works." },
};

static constexpr int IMPORT_POPOVER_WIDTH = 380;

// Picks the browser to import from and tells how to export its passwords, like the browser's other popovers.
class PasswordImportPopover final : public Popover {
public:
    AK_ALLOC_WITH_KMALLOC;

    Function<void(size_t source_index)> on_choose_file;

    explicit PasswordImportPopover(QWidget* parent)
        : Popover(parent)
    {
        card().setObjectName("LadybirdMessagePopover");
        card().setFixedWidth(IMPORT_POPOVER_WIDTH);

        auto* layout = new QVBoxLayout(&card());
        layout->setContentsMargins(16, 16, 16, 16);
        layout->setSpacing(6);

        auto* title = new QLabel("Import passwords", &card());
        title->setObjectName("LadybirdMessagePopoverTitle");
        layout->addWidget(title);

        auto* body = new QLabel("Which browser are your passwords in?", &card());
        body->setObjectName("LadybirdMessagePopoverBody");
        layout->addWidget(body);
        layout->addSpacing(6);

        auto* choices = new QGridLayout;
        choices->setSpacing(6);
        auto* group = new QButtonGroup(this);
        group->setExclusive(true);
        for (size_t i = 0; i < array_size(import_sources); ++i) {
            auto* choice = new QPushButton(QString::fromUtf8(import_sources[i].name), &card());
            choice->setObjectName("LadybirdPasswordImportChoice");
            choice->setCheckable(true);
            choice->setFocusPolicy(Qt::NoFocus);
            choice->setAttribute(Qt::WA_LayoutUsesWidgetRect);
            group->addButton(choice, static_cast<int>(i));
            choices->addWidget(choice, static_cast<int>(i / 3), static_cast<int>(i % 3));
        }
        layout->addLayout(choices);
        layout->addSpacing(6);

        m_steps = new QLabel(&card());
        m_steps->setObjectName("LadybirdPasswordImportSteps");
        m_steps->setWordWrap(true);
        m_steps->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(m_steps);

        layout->addSpacing(8);
        auto* buttons = new QHBoxLayout;
        buttons->setSpacing(8);
        buttons->addStretch();
        layout->addLayout(buttons);

        auto* cancel = new QPushButton("Cancel", &card());
        cancel->setObjectName("LadybirdMessagePopoverDismissButton");
        cancel->setAttribute(Qt::WA_LayoutUsesWidgetRect);
        cancel->setFocusPolicy(Qt::NoFocus);
        QObject::connect(cancel, &QPushButton::clicked, this, [this] { close(); });
        buttons->addWidget(cancel);

        auto* choose = new QPushButton("Choose File…", &card());
        choose->setObjectName("LadybirdMessagePopoverAcceptButton");
        choose->setAttribute(Qt::WA_LayoutUsesWidgetRect);
        choose->setDefault(true);
        QObject::connect(choose, &QPushButton::clicked, this, [this, group] {
            auto index = static_cast<size_t>(group->checkedId());
            close();
            if (on_choose_file)
                on_choose_file(index);
        });
        buttons->addWidget(choose);

        QObject::connect(group, &QButtonGroup::idClicked, this, [this](int id) {
            m_steps->setText(QString::fromUtf8(import_sources[id].export_steps));
        });
        group->button(0)->click();
    }

private:
    QLabel* m_steps { nullptr };
};

// Shows popover below the Ladybird button of the window, and deletes it once it closes.
static void show_below_ladybird_button(BrowserWindow& window, Popover* popover)
{
    popover->setPalette(window.palette());
    popover->setStyleSheet(ChromeStyle::password_import_popover_style_sheet(window.palette()));
    popover->on_visibility_change = [popover](bool visible) {
        if (!visible)
            popover->deleteLater();
    };
    auto place = [&] {
        popover->adjustSize();
        move_popover_below(*popover, window.ladybird_button(), PopoverAlignment::Leading, window.ladybird_button().tile_rect());
    };
    place();
    popover->show();
    place();
    popover->raise();
}

static void show_message(BrowserWindow& window, QString const& title, QString const& body, QString const& dismiss, QString const& accept, Function<void()> on_accept)
{
    auto* popover = new MessagePopover(&window, IMPORT_POPOVER_WIDTH, title, body, MessagePopover::Action { dismiss, {} }, MessagePopover::Action { accept, move(on_accept) });
    show_below_ladybird_button(window, popover);
}

static void import_from_file(BrowserWindow& window, size_t source_index)
{
    auto name = QString::fromUtf8(import_sources[source_index].name);
    auto path = QFileDialog::getOpenFileName(&window, QString("Import Passwords from %1").arg(name), QStandardPaths::writableLocation(QStandardPaths::DownloadLocation), "CSV (*.csv)");
    if (path.isEmpty())
        return;

    QPointer<BrowserWindow> window_pointer = &window;
    auto count = import_csv_file(path);
    if (!window_pointer)
        return;

    if (count.is_error()) {
        show_message(window, "Couldn’t import passwords", qstring_from_ak_string(MUST(String::formatted("{}", count.error()))),
            "Close", "Choose Another File", [window_pointer, source_index] {
                if (window_pointer)
                    import_from_file(*window_pointer, source_index);
            });
        return;
    }

    auto title = count.value() == 1 ? QString("Imported 1 password") : QString("Imported %1 passwords").arg(count.value());
    show_message(window, title, "They’re saved in your system keyring now. The exported file still holds every password in plain text.",
        "Keep File", "Delete File", [path] { QFile::remove(path); });
}

void import_csv(BrowserWindow& window)
{
    auto* popover = new PasswordImportPopover(&window);
    QPointer<BrowserWindow> window_pointer = &window;
    popover->on_choose_file = [window_pointer](size_t source_index) {
        // The file dialog opens after the popover is gone, as a popup closes when another window takes focus.
        QTimer::singleShot(0, [window_pointer, source_index] {
            if (window_pointer)
                import_from_file(*window_pointer, source_index);
        });
    };
    show_below_ladybird_button(window, popover);
}

void fill_logins(URL::URL const& url, u64 view_id)
{
    if (s_loaded)
        send_fill_script(url, view_id);
    else
        s_pending_fills.append({ url, view_id });
}

static void save_offered_login(QPointer<BrowserWindow> window_pointer, WebView::SavedLogin const& login)
{
    auto result = save_logins({ login });
    if (!result.is_error() || !window_pointer)
        return;
    show_message(*window_pointer, "Couldn’t save password", qstring_from_ak_string(MUST(String::formatted("{}", result.error()))),
        "Close", "Try Again", [window_pointer, login] { save_offered_login(window_pointer, login); });
}

// The username submitted alone in the first step of a login in two steps, for the password of the next step.
struct UsernameStep {
    String site;
    String username;
    UnixDateTime time;
};
static Optional<UsernameStep> s_username_step;
// How long a username submitted alone waits for its password.
static constexpr auto USERNAME_STEP_LIFETIME = AK::Duration::from_seconds(600);

void offer_to_save(BrowserWindow& window, URL::URL const& url, String username, String password)
{
    // Not before the keyring has answered, so nothing gets lost.
    if (!s_loaded || (url.scheme() != "https"sv && url.scheme() != "http"sv))
        return;

    auto site = WebView::saved_login_site(url);
    auto now = UnixDateTime::now();
    if (password.is_empty()) {
        s_username_step = UsernameStep { move(site), move(username), now };
        return;
    }
    // A password alone, as in the second step of a login, belongs to the username of the first step on its site.
    if (username.is_empty() && s_username_step.has_value() && s_username_step->site == site && now - s_username_step->time < USERNAME_STEP_LIFETIME)
        username = s_username_step->username;
    s_username_step.clear();

    auto change = WebView::submitted_login_change(s_logins, url, username, password);
    auto host = qstring_from_ak_string(MUST(String::from_utf8(url.serialized_host())));
    QPointer<BrowserWindow> window_pointer = &window;
    switch (change.kind) {
    case WebView::SubmittedLoginChange::Kind::None:
        // ponytail: the use counts for the order of the accounts only until the browser restarts, as writing the keyring
        //           on every login would block the window; it's written with the next saved login.
        for (auto& login : s_logins) {
            if (login.username == username && login.password == password)
                login.last_used_ms = now.milliseconds_since_epoch();
        }
        return;
    case WebView::SubmittedLoginChange::Kind::New: {
        auto body = username.is_empty() ? QString("Without a username.") : QString("As %1.").arg(qstring_from_ak_string(username));
        WebView::SavedLogin login { url.origin().serialize(), move(username), move(password), now.milliseconds_since_epoch() };
        show_message(window, QString("Save password for %1?").arg(host), body, "Not Now", "Save", [window_pointer, login = move(login)] {
            save_offered_login(window_pointer, login);
        });
        return;
    }
    case WebView::SubmittedLoginChange::Kind::Update: {
        // The saved login keeps its place, with the new password.
        auto login = s_logins[change.updated_index];
        login.password = move(password);
        login.last_used_ms = now.milliseconds_since_epoch();
        auto body = login.username.is_empty() ? QString("The one saved without a username.") : QString("For %1.").arg(qstring_from_ak_string(login.username));
        show_message(window, QString("Update password for %1?").arg(host), body, "Not Now", "Update", [window_pointer, login = move(login)] {
            save_offered_login(window_pointer, login);
        });
        return;
    }
    }
}

}
