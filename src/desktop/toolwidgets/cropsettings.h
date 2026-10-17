// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DESKTOP_TOOLWIDGETS_CROPSETTINGS_H
#define DESKTOP_TOOLWIDGETS_CROPSETTINGS_H
#include "desktop/actions/cropactions.h"
#include "desktop/toolwidgets/toolsettings.h"

class KisSliderSpinBox;
class QAction;
class QActionGroup;
class QButtonGroup;
class QCheckBox;
class QMenu;
class QPushButton;

namespace widgets {
class GroupedToolButton;
}

namespace tools {

class CropSettings final : public ToolSettings {
	Q_OBJECT
public:
	using CropActions = actions::CropActions;

	CropSettings(ToolController *ctrl, QObject *parent = nullptr);

	QString toolType() const override { return QStringLiteral("crop"); }

	bool affectsCanvas() override { return false; }
	bool affectsLayer() override { return false; }

	void pushSettings() override;
	ToolProperties saveToolSettings() override;
	void restoreToolSettings(const ToolProperties &cfg) override;

	QWidget *getHeaderWidget() override { return m_headerWidget; }

	void setActions(const CropActions &actions);

	void showCropMenu(QPoint globalPos);

protected:
	QWidget *createUiWidget(QWidget *parent) override;

private:
	static constexpr int POSITION_SPINNER_MIN = -9999999;
	static constexpr int POSITION_SPINNER_MAX = 9999999;
	static constexpr int SIZE_SPINNER_MIN = 1;
	static constexpr int SIZE_SPINNER_MAX = 9999999;

	void pushSelectionOp();
	void updateSelectionOp(int op);
	void showCropColorDialog();
	void prepareApplyMenu();
	void updatePositionRanges();
	void setCropDefaultAction(const QString &name);
	void setCropGuides(int cropGuides);
	void updateCropDefaultAction(QAction *action);
	void updateCropGuides(QAction *action);
	void updateWidth(int width);
	void updateHeight(int height);
	qreal getTargetAspectRatio();
	void setCropArea(QRect cropArea);
	void pushCropArea();

	QRect getPositionRange(int width, int height);
	QSize getCanvasSize();

	static void setSpinner(
		KisSliderSpinBox *spinner, bool enabled, int value, int min, int max);

	CropActions m_actions;
	QWidget *m_headerWidget = nullptr;
	widgets::GroupedToolButton *m_headerMenuButton = nullptr;
	QButtonGroup *m_headerGroup = nullptr;
	KisSliderSpinBox *m_xSpinner = nullptr;
	KisSliderSpinBox *m_ySpinner = nullptr;
	widgets::GroupedToolButton *m_centerButton = nullptr;
	KisSliderSpinBox *m_widthSpinner = nullptr;
	KisSliderSpinBox *m_heightSpinner = nullptr;
	widgets::GroupedToolButton *m_constrainButton = nullptr;
	QCheckBox *m_constrainToCanvasBox = nullptr;
	QPushButton *m_applyButton = nullptr;
	QPushButton *m_cancelButton = nullptr;
	QPushButton *m_useSelectionButton = nullptr;
	QPushButton *m_useLayerBoundsButton = nullptr;
	QPushButton *m_usePreviousButton = nullptr;
	QMenu *m_headerMenu = nullptr;
	QMenu *m_cropMenu = nullptr;
	QMenu *m_noCropMenu = nullptr;
	QMenu *m_applyMenu = nullptr;
	QMenu *m_defaultsMenu = nullptr;
	QMenu *m_guidesMenu = nullptr;
	bool m_enabled = false;
};

}

#endif
