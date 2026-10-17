// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DESKTOP_ACTIONS_CROPACTIONS_H
#define DESKTOP_ACTIONS_CROPACTIONS_H
#include <QVector>

class QAction;
class QActionGroup;

namespace actions {

struct CropActions {
	QAction *cancelAction = nullptr;
	QAction *cropSelect = nullptr;
	QAction *cropCanvas = nullptr;
	QAction *cropLayers = nullptr;
	QAction *cropExport = nullptr;
	QAction *cropFlipbook = nullptr;
	QAction *cropTimelapse = nullptr;
	QAction *cropConfigure = nullptr;
	QAction *cropColor = nullptr;
	QActionGroup *cropGuidesGroup = nullptr;

	QVector<QAction *> getConfigurableActions() const
	{
		return {
			cropSelect, cropCanvas,	  cropLayers,
			cropExport, cropFlipbook, cropTimelapse,
		};
	}
};

}

#endif
