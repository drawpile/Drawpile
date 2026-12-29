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
#ifdef DRAWPILE_TIMELAPSE_DIALOG
	QAction *cropTimelapse = nullptr;
#endif
	QAction *cropColor = nullptr;
	QAction *cropUseSelection = nullptr;
	QAction *cropUseLayerBounds = nullptr;
	QAction *cropUsePrevious = nullptr;
	QAction *cropCopy = nullptr;
	QAction *cropPaste = nullptr;
	QActionGroup *cropDefaultsGroup = nullptr;
	QActionGroup *cropGuidesGroup = nullptr;
};

}

#endif
