#include "settings-dialog.hpp"
#include "providers.hpp"

#include <obs-module.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

namespace {

QString T(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

enum Column { ColName, ColService, ColServer, ColKey, ColCount };

// Names of the built-in services OBS knows about (rtmp_common "service" list).
QStringList knownServices()
{
	QStringList names;
	obs_properties_t *props = obs_get_service_properties("rtmp_common");
	if (!props)
		return names;
	obs_property_t *list = obs_properties_get(props, "service");
	if (list) {
		size_t count = obs_property_list_item_count(list);
		for (size_t i = 0; i < count; i++) {
			const char *name = obs_property_list_item_string(list, i);
			if (name && *name)
				names << QString::fromUtf8(name);
		}
	}
	obs_properties_destroy(props);
	return names;
}

QString cellText(const QTableWidget *table, int row, int col)
{
	const QTableWidgetItem *item = table->item(row, col);
	return item ? item->text().trimmed() : QString();
}

} // namespace

SettingsDialog::SettingsDialog(const PluginSettings &settings, QWidget *parent)
	: QDialog(parent), initial(settings)
{
	setWindowTitle(T("Settings.Title"));
	resize(760, 480);

	serviceNames = knownServices();
	serviceNames.removeAll("Custom");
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
	liveBehavior = new QComboBox(this);
	liveBehavior->addItem(T("Live.Ask"));
	liveBehavior->addItem(T("Live.Restart"));
	liveBehavior->addItem(T("Live.Block"));
	liveBehavior->setCurrentIndex(static_cast<int>(settings.liveBehavior));
	general->addRow(T("Settings.LiveBehavior"), liveBehavior);

	confirmSwitch = new QCheckBox(T("Settings.ConfirmSwitch"), this);
	confirmSwitch->setChecked(settings.confirmSwitch);
	general->addRow(confirmSwitch);

	refreshOnStartup = new QCheckBox(T("Settings.RefreshOnStartup"), this);
	refreshOnStartup->setChecked(settings.refreshOnStartup);
	general->addRow(refreshOnStartup);
	layout->addLayout(general);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &SettingsDialog::reject);
	layout->addWidget(buttons);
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
	table->setHorizontalHeaderLabels(
		{T("Column.Name"), T("Column.Service"), T("Column.Server"), T("Column.Key")});
	table->horizontalHeader()->setSectionResizeMode(ColServer, QHeaderView::Stretch);
	table->horizontalHeader()->setSectionResizeMode(ColKey, QHeaderView::Stretch);
	table->setSelectionBehavior(QAbstractItemView::SelectRows);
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
	buttons->addStretch();
	layout->addLayout(buttons);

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
	// Keep the stable id (and auth fields, not editable here) on the row.
	name->setData(Qt::UserRole, QString::fromStdString(e.id));
	name->setData(Qt::UserRole + 1, e.useAuth);
	name->setData(Qt::UserRole + 2, QString::fromStdString(e.username));
	name->setData(Qt::UserRole + 3, QString::fromStdString(e.password));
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
		if (const QTableWidgetItem *item = table->item(row, ColName)) {
			e.id = item->data(Qt::UserRole).toString().toStdString();
			e.useAuth = item->data(Qt::UserRole + 1).toBool();
			e.username = item->data(Qt::UserRole + 2).toString().toStdString();
			e.password = item->data(Qt::UserRole + 3).toString().toStdString();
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
	s.liveBehavior = static_cast<LiveBehavior>(liveBehavior->currentIndex());
	return s;
}

void SettingsDialog::accept()
{
	PluginSettings s = settings();

	if (s.provider == ProviderType::Manual) {
		for (size_t i = 0; i < s.manualEntries.size(); i++) {
			const auto &e = s.manualEntries[i];
			if (e.name.empty() || e.key.empty() || (e.isCustom() && e.server.empty())) {
				QMessageBox::warning(this, windowTitle(), T("Manual.Invalid").arg(i + 1));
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
