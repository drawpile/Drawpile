// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DESKTOP_TOOLWIDGETS_TRANSFORMSETTINGS_H
#define DESKTOP_TOOLWIDGETS_TRANSFORMSETTINGS_H
#include "desktop/toolwidgets/toolsettings.h"

class BlendModeManager;
class KisDoubleSliderSpinBox;
class KisSliderSpinBox;
class QAction;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QMenu;
class QPushButton;
class QTabWidget;

namespace canvas {
class CanvasModel;
}

namespace view {
class CanvasWrapper;
}

namespace widgets {
class GroupedToolButton;
}

namespace tools {

class TransformTool;

class TransformSettings final : public ToolSettings {
	Q_OBJECT
public:
	TransformSettings(ToolController *ctrl, QObject *parent = nullptr);

	QString toolType() const override { return QStringLiteral("transform"); }

	bool affectsCanvas() override { return true; }
	bool affectsLayer() override { return false; }
	bool requiresSelection() override { return !m_hadTransform; }

	void setActions(
		QAction *mirror, QAction *flip, QAction *rotatecw, QAction *rotateccw,
		QAction *shrinktoview, QAction *stamp);

	QAction *showPivotAction() { return m_showPivotAction; }
	QAction *resetPivotAction() { return m_resetPivotAction; }

	void setCanvasView(view::CanvasWrapper *canvasView)
	{
		m_canvasView = canvasView;
	}

	void setCompatibilityMode(bool compatibilityMode) override;

	ToolProperties saveToolSettings() override;
	void restoreToolSettings(const ToolProperties &cfg) override;

	void pushSettings() override;
	void toggleEraserMode() override;
	void toggleAlphaPreserve() override;
	void toggleBlendMode(int blendMode) override;

	void quickAdjust2(qreal adjustment, bool wheel) override;
	void stepAdjust2(bool increase) override;

	QWidget *getHeaderWidget() override { return m_headerWidget; }

signals:
	void blendModeChanged(int blendMode);
	void opacityChanged(qreal opacity);
	void requiresSelectionChanged();

protected:
	QWidget *createUiWidget(QWidget *parent) override;

private:
	void refreshIcons();

	void mirror();
	void flip();
	void rotateCw();
	void rotateCcw();
	void shrinkToView();
	void stamp();

	void setModel(canvas::CanvasModel *canvas);
	void handleTransformChanged();
	void updateEnabled(unsigned int arrangeFlags);
	void
	updateEnabledFrom(canvas::CanvasModel *canvas, unsigned int arrangeFlags);
	void updateHandles(int mode);
	void showHandles();
	void updateInterpolationSettings();

	void updateConstrain(bool constrain);
	void updateCenter(bool center);

	void updateOpacity(int value);
	void setOpacity(qreal opacity);

	void resetPivot();

	void updatePosX(int x);
	void updatePosY(int y);
	void updatePivotX(int x);
	void updatePivotY(int y);
	void updateScaleX(int x);
	void updateScaleY(int y);
	void updateRotation(int degrees);
	void updateKeepAspect(bool keep);

	TransformTool *tool();

	QWidget *m_headerWidget = nullptr;
	QMenu *m_headerMenu = nullptr;
	QAction *m_showPivotAction = nullptr;
	QAction *m_resetPivotAction = nullptr;
	widgets::GroupedToolButton *m_mirrorButton = nullptr;
	widgets::GroupedToolButton *m_flipButton = nullptr;
	widgets::GroupedToolButton *m_rotateCwButton = nullptr;
	widgets::GroupedToolButton *m_rotateCcwButton = nullptr;
	widgets::GroupedToolButton *m_shrinkToViewButton = nullptr;
	QTabWidget *m_tabs = nullptr;
	QWidget *m_settingsPage = nullptr;
	QWidget *m_adjustPage = nullptr;
	QButtonGroup *m_previewGroup = nullptr;
	widgets::GroupedToolButton *m_fastButton = nullptr;
	widgets::GroupedToolButton *m_accurateButton = nullptr;
	widgets::GroupedToolButton *m_pseudoFastButton = nullptr;
	widgets::GroupedToolButton *m_showHandlesButton = nullptr;
	widgets::GroupedToolButton *m_scaleButton = nullptr;
	widgets::GroupedToolButton *m_distortButton = nullptr;
	QButtonGroup *m_handlesGroup = nullptr;
	widgets::GroupedToolButton *m_alphaPreserveButton = nullptr;
	QComboBox *m_blendModeCombo = nullptr;
	widgets::GroupedToolButton *m_constrainButton = nullptr;
	widgets::GroupedToolButton *m_centerButton = nullptr;
	QComboBox *m_interpolationCombo = nullptr;
	KisSliderSpinBox *m_binaryThresholdSlider = nullptr;
	KisDoubleSliderSpinBox *m_cleanEdgeLineWidthSlider = nullptr;
	KisSliderSpinBox *m_opacitySlider = nullptr;
	KisSliderSpinBox *m_rotationSlider = nullptr;
	KisSliderSpinBox *m_xPosSpinner = nullptr;
	KisSliderSpinBox *m_yPosSpinner = nullptr;
	KisSliderSpinBox *m_xPivotSpinner = nullptr;
	KisSliderSpinBox *m_yPivotSpinner = nullptr;
	KisSliderSpinBox *m_xScaleSpinner = nullptr;
	KisSliderSpinBox *m_yScaleSpinner = nullptr;
	QCheckBox *m_keepAspectBox = nullptr;
	QPushButton *m_applyButton = nullptr;
	QPushButton *m_cancelButton = nullptr;
	BlendModeManager *m_blendModeManager = nullptr;
	view::CanvasWrapper *m_canvasView = nullptr;
	qreal m_quickAdjust2 = 0.0;
	qreal m_actualScaleX = 0.0;
	qreal m_actualScaleY = 0.0;
	qreal m_aspectRatio = 0.0;
	bool m_handleButtonsVisible = true;
	bool m_hadTransform = false;
};

}

#endif
