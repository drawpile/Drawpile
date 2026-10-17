// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DESKTOP_DIALOGS_CROPDIALOG_H
#define DESKTOP_DIALOGS_CROPDIALOG_H
#include "desktop/actions/cropactions.h"
#include <QDialog>
#include <QIcon>
#include <QString>
#include <QVector>

class QComboBox;
class QListWidget;
class QMenu;

namespace dialogs {

class CropDialog : public QDialog {
	Q_OBJECT
public:
	using CropActions = actions::CropActions;

	explicit CropDialog(
		const CropActions &actions, const QVariantHash &cfg,
		QWidget *parent = nullptr);

	static QMenu *makeMenu(
		const CropActions &actions, const QVariantHash &cfg,
		QWidget *parent = nullptr);

Q_SIGNALS:
	void saveActionsRequested(const QVariantHash &cfg);

private:
	void emitConfig();
	QVariantHash getConfig() const;

	void loadActions(const QVariantHash &cfg);
	void resetActions();
	void addAction(const QAction *action);

	static QVector<QAction *> getConfiguredActionsFor(
		const CropActions &actions, const QVariantHash &cfg);

	static QString scrubActionText(const QAction *action);

	CropActions m_actions;
	QComboBox *m_defaultActionCombo;
	QListWidget *m_actionList;
};

}

#endif
