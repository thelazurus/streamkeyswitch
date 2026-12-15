#include "settings-dialog.hpp"
#include "providers.hpp"
#include "services.hpp"

#include <obs-module.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QSet>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>

namespace {

QString T(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

enum Column { ColName, ColService, ColServer, ColKey, ColUsername, ColPassword, ColCount };

// Masks secret cells (stream key, password) unless the dialog's "Show keys"
// box is ticked, both when displayed and while being edited, so they don't
// leak if the settings window is captured or screen-shared.
class SecretDelegate : public QStyledItemDelegate {
public:
	SecretDelegate(const bool *reveal, bool showLastFour, QObject *parent)
		: QStyledItemDelegate(parent),
		  reveal(reveal),
		  showLastFour(showLastFour)
	{
	}

	QString displayText(const QVariant &value, const QLocale &locale) const override
	{
		QString text = value.toString();
		if (*reveal || text.isEmpty())
			return QStyledItemDelegate::displayText(value, locale);
		if (showLastFour)
			return QString::fromStdString(maskKey(text.toStdString()));
		return QString(8, QChar(0x2022));
	}

	QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
			      const QModelIndex &index) const override
	{
		QWidget *editor = QStyledItemDelegate::createEditor(parent, option, index);
		if (auto *line = qobject_cast<QLineEdit *>(editor))
			line->setEchoMode(*reveal ? QLineEdit::Normal : QLineEdit::Password);
		return editor;
	}

private:
	const bool *reveal;
	bool showLastFour;
};

QString cellText(const QTableWidget *table, int row, int col)
{
	const QTableWidgetItem *item = table->item(row, col);
	return item ? item->text().trimmed() : QString();
}

} // namespace

SettingsDialog::SettingsDialog(const PluginSettings &settings, QWidget *parent) : QDialog(parent), initial(settings)
{
	setWindowTitle(T("Settings.Title"));
	resize(900, 480);

	serviceNames = knownServiceNames();
	serviceNames.prepend("Custom");

	auto *layout = new QVBoxLayout(this);

	auto *top = new QFormLayout();
	providerCombo = new QComboBox(this);
	providerCombo->addItem(T("Provider.Manual"));
	providerCombo->addItem(T("Provider.JsonFile"));
	providerCombo->addItem(T("Provider.Http"));
	top->addRow(T("Settings.Provider"), providerCombo);
	layout->addLayout(top);

	pages = new QStackedWidget(this);
	pages->addWidget(buildManualPage(settings.manualEntries));
	pages->addWidget(buildFilePage());
	pages->addWidget(buildHttpPage());
	layout->addWidget(pages, 1);

	connect(providerCombo, &QComboBox::currentIndexChanged, pages, &QStackedWidget::setCurrentIndex);
	providerCombo->setCurrentIndex(static_cast<int>(settings.provider));
	pages->setCurrentIndex(static_cast<int>(settings.provider));

	auto *general = new QFormLayout();

	confirmSwitch = new QCheckBox(T("Settings.ConfirmSwitch"), this);
	confirmSwitch->setChecked(settings.confirmSwitch);
	general->addRow(confirmSwitch);

	refreshOnStartup = new QCheckBox(T("Settings.RefreshOnStartup"), this);
	refreshOnStartup->setChecked(settings.refreshOnStartup);
	general->addRow(refreshOnStartup);
	layout->addLayout(general);

	// Export sits on its own at the left, away from OK/Cancel.
	auto *bottom = new QHBoxLayout();
	auto *exportButton = new QPushButton(T("Export.Button"), this);
	exportButton->setAutoDefault(false);
	exportButton->setToolTip(T("Export.Tip"));
	connect(exportButton, &QPushButton::clicked, this, &SettingsDialog::exportKeys);
	bottom->addWidget(exportButton);
	bottom->addStretch();

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &SettingsDialog::reject);
	bottom->addWidget(buttons);
	layout->addLayout(bottom);
}

QWidget *SettingsDialog::buildManualPage(const StreamKeyList &entries)
{
	auto *page = new QWidget(this);
	auto *layout = new QVBoxLayout(page);
	layout->setContentsMargins(0, 0, 0, 0);

	auto *help = new QLabel(T("Manual.Help"), page);
	help->setWordWrap(true);
	layout->addWidget(help);

	table = new QTableWidget(0, ColCount, page);
	table->setHorizontalHeaderLabels({T("Column.Name"), T("Column.Service"), T("Column.Server"), T("Column.Key"),
					  T("Column.Username"), T("Column.Password")});
	table->setItemDelegateForColumn(ColKey, new SecretDelegate(&revealSecrets, true, table));
	table->setItemDelegateForColumn(ColPassword, new SecretDelegate(&revealSecrets, false, table));
	table->horizontalHeader()->setSectionResizeMode(ColServer, QHeaderView::Stretch);
	table->horizontalHeader()->setSectionResizeMode(ColKey, QHeaderView::Stretch);
	table->setSelectionBehavior(QAbstractItemView::SelectRows);
	// Wide enough for typical service names; the combo box itself isn't measured.
	table->setColumnWidth(ColName, table->fontMetrics().horizontalAdvance("Twitch (main channel)") + 16);
	table->setColumnWidth(ColService, table->fontMetrics().horizontalAdvance("YouTube - RTMPS") + 48);
	table->setColumnWidth(ColUsername, table->fontMetrics().horizontalAdvance("Username") + 32);
	table->setColumnWidth(ColPassword, table->fontMetrics().horizontalAdvance("Password") + 32);
	layout->addWidget(table, 1);

	for (const auto &e : entries)
		addRow(e);

	auto *buttons = new QHBoxLayout();
	auto *add = new QPushButton(T("Manual.Add"), page);
	auto *remove = new QPushButton(T("Manual.Remove"), page);
	auto *up = new QPushButton(T("Manual.Up"), page);
	auto *down = new QPushButton(T("Manual.Down"), page);
	buttons->addWidget(add);
	buttons->addWidget(remove);
	buttons->addWidget(up);
	buttons->addWidget(down);
	showKeys = new QCheckBox(T("Manual.ShowKeys"), page);
	buttons->addSpacing(12);
	buttons->addWidget(showKeys);
	buttons->addStretch();
	connect(showKeys, &QCheckBox::toggled, this, [this](bool on) {
		revealSecrets = on;
		table->viewport()->update();
	});
	auto *import = new QPushButton(T("Import.Button"), page);
	import->setToolTip(T("Import.Tip"));
	buttons->addWidget(import);
	layout->addLayout(buttons);
	connect(import, &QPushButton::clicked, this, &SettingsDialog::importKeys);

	connect(add, &QPushButton::clicked, this, [this]() {
		StreamKeyEntry e;
		e.service = "Custom";
		addRow(e);
		table->setCurrentCell(table->rowCount() - 1, ColName);
		table->editItem(table->item(table->rowCount() - 1, ColName));
	});
	connect(remove, &QPushButton::clicked, this, [this]() {
		int row = table->currentRow();
		if (row >= 0)
			table->removeRow(row);
	});
	auto move = [this](int delta) {
		int row = table->currentRow();
		int target = row + delta;
		if (row < 0 || target < 0 || target >= table->rowCount())
			return;
		StreamKeyList list = manualEntries();
		std::swap(list[row], list[target]);
		table->setRowCount(0);
		for (const auto &e : list)
			addRow(e);
		table->setCurrentCell(target, ColName);
	};
	connect(up, &QPushButton::clicked, this, [move]() { move(-1); });
	connect(down, &QPushButton::clicked, this, [move]() { move(1); });

	return page;
}

void SettingsDialog::addRow(const StreamKeyEntry &e)
{
	int row = table->rowCount();
	table->insertRow(row);

	auto *name = new QTableWidgetItem(QString::fromStdString(e.name));
	// Keep the stable id on the row.
	name->setData(Qt::UserRole, QString::fromStdString(e.id));
	table->setItem(row, ColName, name);

	auto *service = new QComboBox(table);
	service->setEditable(true);
	service->addItems(serviceNames);
	service->setCurrentText(e.service.empty() ? QString("Custom") : QString::fromStdString(e.service));
	table->setCellWidget(row, ColService, service);

	auto *server = new QTableWidgetItem(QString::fromStdString(e.server));
	server->setToolTip(T("Column.ServerTip"));
	table->setItem(row, ColServer, server);

	table->setItem(row, ColKey, new QTableWidgetItem(QString::fromStdString(e.key)));

	// Entries from older versions or JSON may carry credentials with
	// use_auth off; only show them if they are actually in use.
	auto *username = new QTableWidgetItem(e.useAuth ? QString::fromStdString(e.username) : QString());
	auto *password = new QTableWidgetItem(e.useAuth ? QString::fromStdString(e.password) : QString());
	username->setToolTip(T("Column.AuthTip"));
	password->setToolTip(T("Column.AuthTip"));
	table->setItem(row, ColUsername, username);
	table->setItem(row, ColPassword, password);
	updateAuthCells(row);

	connect(service, &QComboBox::currentTextChanged, this, [this, service]() {
		// Rows move when others are removed or reordered: look the row up.
		for (int r = 0; r < table->rowCount(); r++) {
			if (table->cellWidget(r, ColService) == service) {
				updateAuthCells(r);
				break;
			}
		}
	});
}

void SettingsDialog::updateAuthCells(int row)
{
	auto *combo = qobject_cast<QComboBox *>(table->cellWidget(row, ColService));
	const QString service = combo ? combo->currentText().trimmed() : QString();
	// Built-in services have no login; only custom servers use these fields.
	const bool custom = service.isEmpty() || service == "Custom";
	for (int col : {ColUsername, ColPassword}) {
		QTableWidgetItem *item = table->item(row, col);
		if (!item)
			continue;
		Qt::ItemFlags flags = Qt::ItemIsSelectable;
		if (custom)
			flags |= Qt::ItemIsEnabled | Qt::ItemIsEditable;
		item->setFlags(flags);
	}
}

StreamKeyList SettingsDialog::manualEntries() const
{
	StreamKeyList list;
	for (int row = 0; row < table->rowCount(); row++) {
		StreamKeyEntry e;
		e.name = cellText(table, row, ColName).toStdString();
		if (auto *combo = qobject_cast<QComboBox *>(table->cellWidget(row, ColService)))
			e.service = combo->currentText().trimmed().toStdString();
		e.server = cellText(table, row, ColServer).toStdString();
		e.key = cellText(table, row, ColKey).toStdString();
		if (const QTableWidgetItem *item = table->item(row, ColName))
			e.id = item->data(Qt::UserRole).toString().toStdString();
		if (e.isCustom()) {
			e.username = cellText(table, row, ColUsername).toStdString();
			// Passwords may legitimately start or end with spaces.
			if (const QTableWidgetItem *item = table->item(row, ColPassword))
				e.password = item->text().toStdString();
			e.useAuth = !e.username.empty() || !e.password.empty();
		}
		if (e.id.empty())
			e.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
		list.push_back(std::move(e));
	}
	return list;
}

QWidget *SettingsDialog::buildFilePage()
{
	auto *page = new QWidget(this);
	auto *layout = new QVBoxLayout(page);
	layout->setContentsMargins(0, 0, 0, 0);

	auto *help = new QLabel(T("File.Help"), page);
	help->setWordWrap(true);
	layout->addWidget(help);

	auto *row = new QHBoxLayout();
	filePath = new QLineEdit(QString::fromStdString(initial.jsonFilePath), page);
	auto *browse = new QPushButton(T("File.Browse"), page);
	row->addWidget(filePath, 1);
	row->addWidget(browse);
	layout->addLayout(row);
	layout->addStretch();

	connect(browse, &QPushButton::clicked, this, [this]() {
		QString path = QFileDialog::getOpenFileName(this, T("File.Browse"), filePath->text(),
							    "JSON (*.json);;All files (*)");
		if (!path.isEmpty())
			filePath->setText(path);
	});
	return page;
}

QWidget *SettingsDialog::buildHttpPage()
{
	auto *page = new QWidget(this);
	auto *layout = new QVBoxLayout(page);
	layout->setContentsMargins(0, 0, 0, 0);

	auto *help = new QLabel(T("Http.Help"), page);
	help->setWordWrap(true);
	layout->addWidget(help);

	auto *form = new QFormLayout();
	httpUrl = new QLineEdit(QString::fromStdString(initial.httpUrl), page);
	httpUrl->setPlaceholderText("https://example.com/api/stream-keys");
	form->addRow(T("Http.Url"), httpUrl);

	httpHeaderName = new QLineEdit(QString::fromStdString(initial.httpHeaderName), page);
	form->addRow(T("Http.HeaderName"), httpHeaderName);

	httpHeaderValue = new QLineEdit(QString::fromStdString(initial.httpHeaderValue), page);
	httpHeaderValue->setEchoMode(QLineEdit::Password);
	httpHeaderValue->setPlaceholderText("Bearer <token>");
	form->addRow(T("Http.HeaderValue"), httpHeaderValue);

	httpTimeout = new QSpinBox(page);
	httpTimeout->setRange(1, 120);
	httpTimeout->setSuffix(" s");
	httpTimeout->setValue(initial.httpTimeoutSec);
	form->addRow(T("Http.Timeout"), httpTimeout);

	layout->addLayout(form);
	layout->addStretch();
	return page;
}

void SettingsDialog::exportKeys()
{
	// The Manual page exports the table as shown (unsaved edits included).
	// Other pages export the list the dock currently has loaded, which only
	// belongs to that page if it is the saved provider.
	const auto shown = static_cast<ProviderType>(providerCombo->currentIndex());
	StreamKeyList list;
	if (shown == ProviderType::Manual) {
		list = manualEntries();
	} else if (shown == initial.provider) {
		list = PluginState::get().entries;
	} else {
		QMessageBox::information(this, windowTitle(), T("Export.NotLoaded"));
		return;
	}
	if (list.empty()) {
		QMessageBox::information(this, windowTitle(), T("Export.Empty"));
		return;
	}

	QString path = QFileDialog::getSaveFileName(this, T("Export.Title"), QDir::home().filePath("stream-keys.json"),
						    "JSON (*.json);;All files (*)");
	if (path.isEmpty())
		return;

	QSaveFile file(path);
	bool ok = file.open(QIODevice::WriteOnly) && file.write(writeProviderJson(list)) >= 0 && file.commit();
	if (!ok) {
		QMessageBox::warning(this, windowTitle(), T("Export.Failed").arg(path, file.errorString()));
		return;
	}
#ifndef _WIN32
	// The file holds stream keys in plain text: keep it private, like config.json.
	QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
#endif
	blog(LOG_INFO, "[streamkeyswitch] Exported %d key(s) to a JSON file", (int)list.size());
	QMessageBox::information(this, windowTitle(), T("Export.Done").arg(list.size()).arg(path));
}

void SettingsDialog::importKeys()
{
	QString path =
		QFileDialog::getOpenFileName(this, T("Import.Title"), QDir::homePath(), "JSON (*.json);;All files (*)");
	if (path.isEmpty())
		return;

	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		QMessageBox::warning(this, windowTitle(), T("Error.OpenFile").arg(file.errorString()));
		return;
	}
	StreamKeyList imported;
	QString error;
	int skipped = 0;
	if (!parseProviderJson(file.readAll(), imported, error, &skipped)) {
		QMessageBox::warning(this, windowTitle(), error);
		return;
	}
	if (imported.empty()) {
		QMessageBox::information(this, windowTitle(), T("Import.Nothing"));
		return;
	}

	StreamKeyList list;
	if (table->rowCount() > 0) {
		QMessageBox box(QMessageBox::Question, windowTitle(),
				T("Import.ReplaceOrAdd").arg(imported.size()).arg(table->rowCount()),
				QMessageBox::Cancel, this);
		QPushButton *replace = box.addButton(T("Import.Replace"), QMessageBox::DestructiveRole);
		QPushButton *add = box.addButton(T("Import.Add"), QMessageBox::AcceptRole);
		box.setDefaultButton(add);
		box.exec();
		if (box.clickedButton() == add)
			list = manualEntries();
		else if (box.clickedButton() != replace)
			return;
	}

	// Same destination: same service, server, key and credentials.
	auto sameDestination = [](const StreamKeyEntry &a, const StreamKeyEntry &b) {
		return a.isCustom() == b.isCustom() && (a.isCustom() || a.service == b.service) &&
		       a.server == b.server && a.key == b.key && a.useAuth == b.useAuth && a.username == b.username &&
		       a.password == b.password;
	};

	// Keep ids unique across the combined list so hotkeys stay unambiguous.
	QSet<QString> ids;
	for (const auto &e : list)
		ids.insert(QString::fromStdString(e.id));
	int added = 0;
	int duplicates = 0;
	for (auto &e : imported) {
		if (std::any_of(list.begin(), list.end(),
				[&](const StreamKeyEntry &x) { return sameDestination(x, e); })) {
			duplicates++;
			continue;
		}
		added++;
		QString id = QString::fromStdString(e.id);
		QString unique = id;
		for (int n = 2; ids.contains(unique); n++)
			unique = QString("%1#%2").arg(id).arg(n);
		ids.insert(unique);
		e.id = unique.toStdString();
		list.push_back(std::move(e));
	}

	table->setRowCount(0);
	for (const auto &e : list)
		addRow(e);
	providerCombo->setCurrentIndex(static_cast<int>(ProviderType::Manual));

	QString msg = T("Import.Done").arg(added);
	if (duplicates > 0)
		msg += "\n\n" + T("Import.Duplicates").arg(duplicates);
	if (skipped > 0)
		msg += "\n\n" + T("Import.Skipped").arg(skipped);
	QMessageBox::information(this, windowTitle(), msg);
}

PluginSettings SettingsDialog::settings() const
{
	PluginSettings s = initial;
	s.provider = static_cast<ProviderType>(providerCombo->currentIndex());
	s.manualEntries = manualEntries();
	s.jsonFilePath = filePath->text().trimmed().toStdString();
	s.httpUrl = httpUrl->text().trimmed().toStdString();
	s.httpHeaderName = httpHeaderName->text().trimmed().toStdString();
	s.httpHeaderValue = httpHeaderValue->text().toStdString();
	s.httpTimeoutSec = httpTimeout->value();
	s.refreshOnStartup = refreshOnStartup->isChecked();
	s.confirmSwitch = confirmSwitch->isChecked();
	return s;
}

void SettingsDialog::accept()
{
	PluginSettings s = settings();

	if (s.provider == ProviderType::Manual) {
		for (size_t i = 0; i < s.manualEntries.size(); i++) {
			const auto &e = s.manualEntries[i];
			if (e.name.empty() || (e.key.empty() && !e.keyOptional()) ||
			    (e.isCustom() && e.server.empty())) {
				QMessageBox::warning(this, windowTitle(), T("Manual.Invalid").arg(i + 1));
				table->setCurrentCell((int)i, ColName);
				return;
			}
			if (!isKnownService(QString::fromStdString(e.service))) {
				QMessageBox::warning(
					this, windowTitle(),
					T("Manual.UnknownService").arg(i + 1).arg(QString::fromStdString(e.service)));
				table->setCurrentCell((int)i, ColName);
				return;
			}
		}
	} else if (s.provider == ProviderType::JsonFile && s.jsonFilePath.empty()) {
		QMessageBox::warning(this, windowTitle(), T("Error.NoFile"));
		return;
	} else if (s.provider == ProviderType::Http) {
		QUrl url(QString::fromStdString(s.httpUrl), QUrl::StrictMode);
		if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http")) {
			QMessageBox::warning(this, windowTitle(), T("Error.BadUrl"));
			return;
		}
		if (url.scheme() == "http" &&
		    QMessageBox::question(this, windowTitle(), T("Http.InsecureWarning")) != QMessageBox::Yes)
			return;
	}

	QDialog::accept();
}
