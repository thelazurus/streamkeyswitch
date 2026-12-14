#pragma once

#include "providers.hpp"

#include <QWidget>

#include <memory>

class QComboBox;
class QLabel;
class QPushButton;

// Dock panel: pick a stream key from the provider and apply it.
class SwitcherDock : public QWidget {
	Q_OBJECT

public:
	explicit SwitcherDock(QWidget *parent = nullptr);

public slots:
	void refresh();
	void applySelected();
	void applyIndex(int index);
	void applyRelative(int delta);
	void openSettings();
	void updateActive();

private:
	void rebuildList();
	void setStatus(const QString &message, bool isError);

	QComboBox *combo;
	QLabel *activeLabel;
	QLabel *statusLabel;
	QPushButton *applyButton;
	QPushButton *refreshButton;

	std::unique_ptr<KeyProvider> provider;
	bool fetching = false;
	unsigned generation = 0;
};
