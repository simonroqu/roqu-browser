/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/File.h>
#include <LibWebView/SavedLogins.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/PasswordStore.h>
#include <UI/Qt/StringUtils.h>

#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QProcess>
#include <QStandardPaths>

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

static ErrorOr<size_t> import_csv_file(QString const& path)
{
    auto file = TRY(Core::File::open(ak_byte_string_from_qstring(path), Core::File::OpenMode::Read));
    auto csv = TRY(file->read_until_eof());
    auto new_logins = TRY(WebView::parse_login_csv(csv));
    auto count = new_logins.size();

    // Read the keyring again, so logins saved since the browser started (or that it could not load) are kept.
    QProcess lookup;
    lookup.start("secret-tool", QStringList { "lookup" } + keyring_attributes);
    if (!lookup.waitForFinished(-1))
        return Error::from_string_literal("secret-tool is not installed (package libsecret)");
    auto logins = TRY(logins_from_keyring_output(lookup));
    WebView::merge_saved_logins(logins, move(new_logins));

    QProcess store;
    store.start("secret-tool", QStringList { "store", "--label=Ladybird saved logins" } + keyring_attributes);
    auto json = WebView::serialize_saved_logins(logins);
    store.write(json.bytes_as_string_view().characters_without_null_termination(), static_cast<qint64>(json.bytes().size()));
    store.closeWriteChannel();
    if (!store.waitForFinished(-1) || store.exitStatus() != QProcess::NormalExit || store.exitCode() != 0)
        return Error::from_string_literal("secret-tool could not write to the keyring");

    s_logins = move(logins);
    return count;
}

// ponytail: every browser keeps its passwords encrypted its own way, so they come in through the CSV each one
// exports, not from its profile.
struct ImportSource {
    char const* name;
    char const* export_steps;
};
static constexpr ImportSource import_sources[] = {
    { "Zen", "Open about:logins in Zen, click ⋯ at the top right and choose “Export Passwords…”." },
    { "Firefox", "Open about:logins in Firefox, click ⋯ at the top right and choose “Export Passwords…”." },
    { "LibreWolf", "Open about:logins in LibreWolf, click ⋯ at the top right and choose “Export Passwords…”." },
    { "Chrome", "Open chrome://password-manager/settings in Chrome and click “Download file” under “Export passwords”." },
    { "Chromium", "Open chrome://password-manager/settings in Chromium and click “Download file” under “Export passwords”." },
    { "Brave", "Open brave://password-manager/settings in Brave and click “Download file” under “Export passwords”." },
    { "Vivaldi", "Open vivaldi://password-manager/settings in Vivaldi and click “Download file” under “Export passwords”." },
    { "Microsoft Edge", "Open edge://wallet/passwords in Edge, click ⋯ next to “Passwords” and choose “Export passwords”." },
    { "Safari", "In Safari, choose File → Export → Passwords…, then copy the file to this computer." },
    { "Bitwarden", "In the Bitwarden web vault, open Tools → Export vault and choose the .csv format." },
    { "Other (CSV)", "Export a CSV with the columns url, username and password." },
};

void import_csv(QWidget* parent)
{
    QStringList names;
    for (auto const& source : import_sources)
        names.append(QString::fromUtf8(source.name));

    bool ok = false;
    auto name = QInputDialog::getItem(parent, "Import Passwords", "Import passwords from:", names, 0, false, &ok);
    if (!ok)
        return;
    auto const& source = import_sources[names.indexOf(name)];

    auto steps = QMessageBox::information(parent, "Import Passwords",
        QString::fromUtf8(source.export_steps) + "\n\nThen choose the exported file.",
        QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Ok);
    if (steps != QMessageBox::Ok)
        return;

    auto path = QFileDialog::getOpenFileName(parent, QString("Import Passwords from %1").arg(name), QStandardPaths::writableLocation(QStandardPaths::DownloadLocation), "CSV (*.csv)");
    if (path.isEmpty())
        return;

    auto count = import_csv_file(path);
    if (count.is_error()) {
        QMessageBox::warning(parent, "Import Passwords", qstring_from_ak_string(MUST(String::formatted("Could not import the passwords: {}", count.error()))));
        return;
    }

    auto answer = QMessageBox::question(parent, "Import Passwords",
        QString("Imported %1 logins into the keyring.\n\nThe CSV file still holds every password in plain text. Delete it now?").arg(count.value()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (answer == QMessageBox::Yes)
        QFile::remove(path);
}

void fill_logins(URL::URL const& url, u64 view_id)
{
    if (s_loaded)
        send_fill_script(url, view_id);
    else
        s_pending_fills.append({ url, view_id });
}

}
