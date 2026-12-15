#pragma once

#include "plugin-state.hpp"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QSpinBox;
class QStackedWidget;
class QTableWidget;

class SettingsDialog : public QDialog {
	Q_OBJECT

public:
	SettingsDialog(const PluginSettings &settings, QWidget *parent = nullptr);

	PluginSettings settings() const;

	void accept() override;

private:
	QWidget *buildManualPage(const StreamKeyList &entries);
	QWidget *buildFilePage();
	QWidget *buildHttpPage();
	void addRow(const StreamKeyEntry &entry);
	StreamKeyList manualEntries() const;
	void exportKeys();
	void importKeys();
	void updateAuthCells(int row);

	PluginSettings initial;

	QComboBox *providerCombo;
	QStackedWidget *pages;

	QTableWidget *table;
	QStringList serviceNames;
	QCheckBox *showKeys;
	bool revealSecrets = false;

	QLineEdit *filePath;

	QLineEdit *httpUrl;
	QLineEdit *httpHeaderName;
	QLineEdit *httpHeaderValue;
	QSpinBox *httpTimeout;

	QCheckBox *refreshOnStartup;
	QCheckBox *confirmSwitch;
};
