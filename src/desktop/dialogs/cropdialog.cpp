// SPDX-License-Identifier: GPL-3.0-or-later
#include "desktop/dialogs/cropdialog.h"
#include "desktop/utils/widgetutils.h"
#include <QAction>
#include <QActionGroup>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <functional>

namespace dialogs {

CropDialog::CropDialog(
	const CropActions &actions, const QVariantHash &cfg, QWidget *parent)
	: QDialog(parent)
	, m_actions(actions)
{
	setWindowTitle(tr("Configure Crop"));
	utils::makeModal(this);
	resize(400, 350);

	QVBoxLayout *layout = new QVBoxLayout(this);

	QLabel *label = new QLabel(
		tr("Drag to reorder the actions in the menu. The default action will "
		   "be used when you click the apply button, press enter or "
		   "double-click the crop area."));
	label->setTextFormat(Qt::PlainText);
	label->setWordWrap(true);
	layout->addWidget(label);

	QFormLayout *form = new QFormLayout;
	layout->addLayout(form);

	m_defaultActionCombo = new QComboBox;
	m_defaultActionCombo->addItem(tr("Show menu"), QVariant());
	for(const QAction *action : m_actions.getConfigurableActions()) {
		m_defaultActionCombo->addItem(
			scrubActionText(action), QVariant(action->objectName()));
	}
	form->addRow(tr("Default action:"), m_defaultActionCombo);

	m_actionList = new QListWidget;
	m_actionList->setDragDropMode(QAbstractItemView::InternalMove);
	m_actionList->setSelectionMode(QAbstractItemView::ExtendedSelection);
	m_actionList->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
	m_actionList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
	utils::bindKineticScrolling(m_actionList);
	layout->addWidget(m_actionList, 1);

	QDialogButtonBox *buttons = new QDialogButtonBox(
		QDialogButtonBox::Ok | QDialogButtonBox::Cancel |
		QDialogButtonBox::Reset);
	layout->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, this, &CropDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &CropDialog::reject);
	connect(
		buttons->button(QDialogButtonBox::Reset), &QPushButton::clicked, this,
		&CropDialog::resetActions);

	loadActions(cfg);

	connect(this, &CropDialog::accepted, this, &CropDialog::emitConfig);
}

QMenu *CropDialog::makeMenu(
	const CropActions &actions, const QVariantHash &cfg, QWidget *parent)
{
	QMenu *menu = new QMenu(parent);

	for(QAction *action : getConfiguredActionsFor(actions, cfg)) {
		menu->addAction(action);
	}

	menu->addSeparator();
	menu->addAction(actions.cancelAction);
	menu->addSeparator();
	menu->addAction(actions.cropConfigure);
	menu->addAction(actions.cropColor);

	QMenu *guidesMenu = menu->addMenu(
		QCoreApplication::translate("MainWindow", "Guides", "cropguides"));
	for(QAction *action : actions.cropGuidesGroup->actions()) {
		guidesMenu->addAction(action);
	}

	return menu;
}

void CropDialog::emitConfig()
{
	Q_EMIT saveActionsRequested(getConfig());
}

QVariantHash CropDialog::getConfig() const
{
	QVariantList actions;
	int actionCount = m_actionList->count();
	actions.reserve(actionCount);
	for(int i = 0; i < actionCount; ++i) {
		QListWidgetItem *item = m_actionList->item(i);
		actions.append(QVariantHash({
			{QStringLiteral("name"), item->data(Qt::UserRole).toString()},
		}));
	}

	QVariantHash cfg = {{QStringLiteral("actions"), actions}};

	QString defaultAction = m_defaultActionCombo->currentData().toString();
	if(!defaultAction.isEmpty()) {
		cfg.insert(QStringLiteral("default"), defaultAction);
	}

	return cfg;
}

void CropDialog::loadActions(const QVariantHash &cfg)
{
	int defaultActionIndex = 0;
	QString cfgDefault = cfg.value(QStringLiteral("default")).toString();
	for(int i = 0, count = m_defaultActionCombo->count(); i < count; ++i) {
		if(m_defaultActionCombo->itemData(i).toString() == cfgDefault) {
			defaultActionIndex = i;
			break;
		}
	}
	m_defaultActionCombo->setCurrentIndex(defaultActionIndex);

	m_actionList->clear();
	for(const QAction *action : getConfiguredActionsFor(m_actions, cfg)) {
		addAction(action);
	}
}

void CropDialog::resetActions()
{
	QMessageBox *box = utils::showQuestion(
		this, tr("Reset"),
		tr("Really revert crop configuration to its default state?"));
	connect(
		box, &QMessageBox::accepted, this,
		std::bind(&CropDialog::loadActions, this, QVariantHash()));
}

void CropDialog::addAction(const QAction *action)
{
	QListWidgetItem *item = new QListWidgetItem;
	item->setIcon(action->icon());
	item->setText(scrubActionText(action));
	item->setData(Qt::UserRole, action->objectName());
	item->setFlags(
		Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
	m_actionList->addItem(item);
}

QVector<QAction *> CropDialog::getConfiguredActionsFor(
	const CropActions &actions, const QVariantHash &cfg)
{
	QVariantList cfgActions = cfg.value(QStringLiteral("actions")).toList();
	QVector<QAction *> available = actions.getConfigurableActions();
	QVector<QAction *> result;
	result.reserve(available.size());

	for(const QVariant &v : cfgActions) {
		QHash actionCfg = v.toHash();
		QString name = actionCfg.value(QStringLiteral("name")).toString();
		for(int i = 0, count = available.size(); i < count; ++i) {
			if(available[i]->objectName() == name) {
				result.append(available.takeAt(i));
				break;
			}
		}
	}

	for(QAction *action : available) {
		result.append(action);
	}

	return result;
}

QString CropDialog::scrubActionText(const QAction *action)
{
	return utils::scrubEllipses(utils::scrubAccelerators(action->text()));
}

}
