#include "switcher-dock.hpp"
#include "settings-dialog.hpp"
#include "switcher.hpp"

#include <obs-module.h>
#include <obs-frontend-api.h>

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>
#include <QEvent>
#include <QVBoxLayout>

namespace {

QString T(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

QString describe(const StreamKeyEntry &e)
{
	QString dest = e.isCustom() ? QString::fromStdString(e.server) : QString::fromStdString(e.service);
	return QString("%1 — %2 (%3)")
		.arg(QString::fromStdString(e.name), dest, QString::fromStdString(maskKey(e.key)));
}

} // namespace

SwitcherDock::SwitcherDock(QWidget *parent) : QWidget(parent)
{
	// OBS themes colour dock contents via "OBSDock > QWidget { background: ... }".
	// Qt only applies stylesheet backgrounds to QWidget subclasses that opt in,
	// so without this the dock shows the darker window colour.
	setAttribute(Qt::WA_StyledBackground, true);

	auto *layout = new QVBoxLayout(this);

	activeLabel = new QLabel(this);
	activeLabel->setWordWrap(true);
	activeLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
	layout->addWidget(activeLabel);

	combo = new QComboBox(this);
	// Keep the minimum width small so the dock can be squeezed like OBS's
	// built-in docks; long entries are elided by the combo box.
	combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	combo->setMinimumContentsLength(4);
	combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	combo->setPlaceholderText(T("Dock.NoKeys"));
	layout->addWidget(combo);

	auto *buttons = new QHBoxLayout();
	applyButton = new QPushButton(T("Dock.Apply"), this);
	applyButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	refreshButton = makeIconButton("refreshIconSmall", "icon-refresh", T("Dock.Refresh"));
	settingsButton = makeIconButton("configIconSmall", "icon-gear", T("Dock.Settings"));
	buttons->addWidget(applyButton, 1);
	buttons->addWidget(refreshButton);
	buttons->addWidget(settingsButton);
	layout->addLayout(buttons);

	statusLabel = new QLabel(this);
	statusLabel->setWordWrap(true);
	layout->addWidget(statusLabel);
	layout->addStretch();

	connect(applyButton, &QPushButton::clicked, this, &SwitcherDock::applySelected);
	connect(refreshButton, &QToolButton::clicked, this, &SwitcherDock::refresh);
	connect(settingsButton, &QToolButton::clicked, this, &SwitcherDock::openSettings);

	auto &switcher = Switcher::get();
	connect(&switcher, &Switcher::statusMessage, this, &SwitcherDock::setStatus);
	connect(&switcher, &Switcher::activeEntryChanged, this, &SwitcherDock::updateActive);
	connect(&switcher, &Switcher::liveStateChanged, this, &SwitcherDock::updateLiveState);

	provider = createProvider(PluginState::get().settings, this);
	rebuildList();
}

QToolButton *SwitcherDock::makeIconButton(const char *themeId, const char *themeClass, const QString &text)
{
	// Compact tool buttons, like the icon buttons in OBS's built-in docks.
	auto *button = new QToolButton(this);
	// OBS 30 themes style icons by "themeID"; OBS 31+ themes use "class".
	button->setProperty("themeID", themeId);
	button->setProperty("class", themeClass);
	button->setToolTip(text);
	button->setAccessibleName(text);
	button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	return button;
}

void SwitcherDock::applyIconFallbacks()
{
	// If the current theme provides no icon, show the text instead so the
	// button is never blank.
	for (QToolButton *button : {refreshButton, settingsButton}) {
		button->ensurePolished();
		button->setText(button->toolTip());
		button->setToolButtonStyle(button->icon().isNull() ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
	}
}

void SwitcherDock::showEvent(QShowEvent *event)
{
	QWidget::showEvent(event);
	applyIconFallbacks();
}

void SwitcherDock::changeEvent(QEvent *event)
{
	QWidget::changeEvent(event);
	if (event->type() == QEvent::StyleChange && isVisible())
		applyIconFallbacks();
}

void SwitcherDock::rebuildList()
{
	const auto &state = PluginState::get();
	QString previous = combo->currentData().toString();

	combo->clear();
	for (const auto &e : state.entries)
		combo->addItem(describe(e), QString::fromStdString(e.id));

	int idx = combo->findData(QString::fromStdString(Switcher::get().currentEntryId()));
	if (idx < 0)
		idx = combo->findData(previous);
	// With a placeholder set, Qt 6 does not auto-select the first item.
	if (idx < 0 && combo->count() > 0)
		idx = 0;
	combo->setCurrentIndex(idx);

	updateActive();
	updateLiveState();
}

void SwitcherDock::updateLiveState()
{
	const bool live = Switcher::get().isLive();
	applyButton->setEnabled(!live && combo->count() > 0);
	combo->setEnabled(!live);
	if (live)
		setStatus(T("Dock.LiveLocked"), false);
	else if (statusLabel->text() == T("Dock.LiveLocked"))
		setStatus(QString(), false);
}

void SwitcherDock::updateActive()
{
	std::string id = Switcher::get().currentEntryId();
	const auto &state = PluginState::get();
	for (const auto &e : state.entries) {
		if (e.id == id) {
			activeLabel->setText(T("Dock.Active").arg(QString::fromStdString(e.name)));
			int idx = combo->findData(QString::fromStdString(id));
			if (idx >= 0)
				combo->setCurrentIndex(idx);
			return;
		}
	}
	activeLabel->setText(T("Dock.Active").arg(T("Dock.ActiveUnknown")));
}

void SwitcherDock::setStatus(const QString &message, bool isError)
{
	statusLabel->setStyleSheet(isError ? "color: #e05555;" : "");
	statusLabel->setText(message);
}

void SwitcherDock::refresh()
{
	if (fetching)
		return;
	fetching = true;
	refreshButton->setEnabled(false);
	setStatus(T("Status.Refreshing"), false);

	const unsigned gen = ++generation;
	provider->fetch([this, gen](bool ok, StreamKeyList entries, QString error) {
		if (gen != generation)
			return; // provider was reconfigured while this fetch was in flight
		fetching = false;
		refreshButton->setEnabled(true);
		if (!ok) {
			setStatus(T("Status.RefreshFailed").arg(error), true);
			blog(LOG_WARNING, "[streamkeyswitch] refresh failed: %s", error.toUtf8().constData());
			return;
		}
		auto &state = PluginState::get();
		state.entries = std::move(entries);
		state.save();
		rebuildList();
		setStatus(T("Status.Refreshed").arg(state.entries.size()), false);
	});
}

void SwitcherDock::applyIndex(int index)
{
	if (Switcher::get().isLive()) {
		setStatus(T("Status.BlockedLive"), true);
		return;
	}
	const auto &entries = PluginState::get().entries;
	if (index < 0 || index >= (int)entries.size()) {
		setStatus(T("Status.NoSuchKey").arg(index + 1), true);
		return;
	}
	combo->setCurrentIndex(index);
	StreamKeyEntry entry = entries[index]; // copy: list may change during dialogs
	Switcher::get().requestSwitch(entry, window());
}

void SwitcherDock::applySelected()
{
	applyIndex(combo->currentIndex());
}

void SwitcherDock::applyRelative(int delta)
{
	const auto &entries = PluginState::get().entries;
	const int count = (int)entries.size();
	if (count == 0)
		return;

	int current = -1;
	std::string activeId = Switcher::get().currentEntryId();
	for (int i = 0; i < count; i++) {
		if (entries[i].id == activeId) {
			current = i;
			break;
		}
	}
	if (current < 0)
		current = delta > 0 ? -1 : 0;
	applyIndex(((current + delta) % count + count) % count);
}

void SwitcherDock::openSettings()
{
	auto &state = PluginState::get();
	SettingsDialog dialog(state.settings, window());
	if (dialog.exec() != QDialog::Accepted)
		return;

	state.settings = dialog.settings();
	state.save();
	provider = createProvider(state.settings, this);
	generation++;
	fetching = false;
	refresh();
}
