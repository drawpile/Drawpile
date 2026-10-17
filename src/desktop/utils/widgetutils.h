// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef WIDGETUTILS_H
#define WIDGETUTILS_H
#include <QHBoxLayout>
#include <QIcon>
#include <QMessageBox>
#include <QObject>
#include <QScroller>
#include <QSizePolicy>
#include <QWidget>
#include <functional>
#include <optional>

class QAction;
class QAbstractScrollArea;
class QBoxLayout;
class QButtonGroup;
class QCheckBox;
class QCursor;
class QDialog;
class QDoubleSpinBox;
class QFormLayout;
class QFrame;
class QHeaderView;
class QKeySequence;
class QLabel;
class QPushButton;
class QSpacerItem;
class QSpinBox;
class QWidget;

namespace utils {

class ScopedUpdateDisabler {
public:
	ScopedUpdateDisabler(QWidget *widget);
	~ScopedUpdateDisabler();

private:
	QWidget *m_widget;
	bool m_wasEnabled;
};


/// @brief Like `QHBoxLayout`, but allows the control type to be overridden to
/// provide more sensible spacing, and on macOS, fixes broken layouts caused by
/// fake extra layout margins.
class EncapsulatedLayout final : public QHBoxLayout {
	Q_OBJECT
public:
	EncapsulatedLayout();

	QSizePolicy::ControlTypes controlTypes() const override;
	void setControlTypes(QSizePolicy::ControlTypes controlTypes);

private:
	std::optional<QSizePolicy::ControlTypes> m_controlTypes;

#ifdef Q_OS_MACOS
public:
	int heightForWidth(int width) const override;
	void invalidate() override;
	QSize maximumSize() const override;
	int minimumHeightForWidth(int width) const override;
	QSize minimumSize() const override;
	void setGeometry(const QRect &rect) override;
	QSize sizeHint() const override;

private:
	int adjustHeightForWidth(int width) const;
	QSize adjustSizeHint(QSize size) const;
	void recoverEffectiveMargins() const;

	mutable bool m_dirty = true;
	mutable int m_leftMargin, m_topMargin, m_bottomMargin, m_rightMargin = 0;
#endif
};


// SPDX-SnippetBegin
// SPDX-License-Identifier: GPL-3.0-or-later
// SDPX—SnippetName: Based on the kinetic scroll event filter from Krita
class KineticScroller : public QObject {
	Q_OBJECT
public:
	KineticScroller(
		QAbstractScrollArea *parent,
		Qt::ScrollBarPolicy horizontalScrollBarPolicy,
		Qt::ScrollBarPolicy verticalScrollBarPolicy, int kineticScrollGesture,
		int kineticScrollThreshold, int kineticScrollHideBars);

	void
	setVerticalScrollBarPolicy(Qt::ScrollBarPolicy verticalScrollBarPolicy);

	// These delay setting the parameters until the next event loop iteration
	// and process events afterwards. This avoids crashes on Windows.
	void setKineticScrollGestureDelayed(int kineticScrollGesture);
	void setKineticScrollThresholdDelayed(int kineticScrollThreshold);
	void setKineticScrollHideBarsDelayed(bool kineticScrollHideBars);

	void disableKineticScrollingOnWidget(QWidget *widget);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void reset(
		int kineticScrollGesture, int kineticScrollSensitivity,
		bool kineticScrollHideBars);

	void enableKineticScrolling(
		QScroller::ScrollerGestureType gestureType,
		int kineticScrollSensitivity, bool kineticScrollHideBars);

	void disableKineticScrolling();

	QScroller *makeViewportScroller();
	bool hasViewportScroller() const;
	void grabViewport(QScroller::ScrollerGestureType gestureType);
	void ungrabViewport();
	void setScrollPerPixel(bool scrollPerPixel);
	void setEventFilter(QObject *target, bool install);

	static QScrollerProperties
	getScrollerPropertiesForSensitivity(int kineticScrollSensitivity);

	static int toSensitivity(int kineticScrollThreshold);
	static bool isKineticScrollingEnabled(
		int kineticScrollGesture,
		QScroller::ScrollerGestureType *outGestureType = nullptr);

	QAbstractScrollArea *const m_scrollArea;
	Qt::ScrollBarPolicy m_horizontalScrollBarPolicy;
	Qt::ScrollBarPolicy m_verticalScrollBarPolicy;
	int m_kineticScrollGesture;
	int m_kineticScrollSensitivity;
	bool m_kineticScrollHideBars;
};
// SPDX-SnippetEnd

// QLabel refuses to behave, it will just take up excessive vertical space when
// word wrap is enabled despite telling it not to. So we make our own widget.
class FormNote final : public QWidget {
	Q_OBJECT
public:
	FormNote(
		const QString &text, bool indent = false, const QIcon &icon = QIcon(),
		bool link = false);

	void setContentsVisible(bool contentsVisible);

	QSize sizeHint() const override;
	QSize minimumSizeHint() const override;

signals:
	void linkClicked();

protected:
	void paintEvent(QPaintEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
	const QString m_text;
	const QIcon m_icon;
	const bool m_link;
	int m_indent;
	int m_iconSize = 0;
	int m_width = 1;
	int m_height = 1;
	bool m_contentsVisible = true;
};

void showWindow(
	QWidget *widget, bool maximized = false, bool isMainWindow = false);

// Shows the message box, also raises it on Emscripten because depending on who
// the parent is, the dialog may open in the back, behind other stuff.
void showMessageBox(QMessageBox *msgbox);

void maximizeExistingWindow(QWidget *widget);

bool isWidgetOnSmallScreen(const QWidget *widget);

bool isSmallScreenModeSize(const QSize &s);

void setWidgetRetainSizeWhenHidden(QWidget *widget, bool retainSize);

void setWidgetLongPressEnabled(QWidget *widget, bool enabled);

void setButtonCheckedSignalsBlocked(QAbstractButton *button, bool checked);
void setSpinnerValueSignalsBlocked(QSpinBox *spinBox, int value);
void setDoubleSpinnerValueSignalsBlocked(QDoubleSpinBox *spinBox, double value);
void clickButtonGroupSignalsBlocked(QButtonGroup *group, int id);

bool moveIfOnScreen(QWidget *widget, const QPoint &pos);
bool setGeometryIfOnScreen(QWidget *widget, const QRect &geometry);
bool sizeFitsOnScreen(QWidget *widget, const QSize &size);

QRect moveRectToFit(const QRect &subjectRect, const QRect &boundingRect);
QRectF moveRectToFitF(const QRectF &subjectRect, const QRectF &boundingRect);

void centerOnParent(QWidget *widget);

// Sets header to sort by no column (as opposed to the first one) and enables
// clearing the sort indicator if the Qt version is >= 6.1.0.
void initSortingHeader(
	QHeaderView *header, int sortColumn = -1,
	Qt::SortOrder order = Qt::AscendingOrder);

KineticScroller *bindKineticScrolling(QAbstractScrollArea *scrollArea);
KineticScroller *bindKineticScrollingWith(
	QAbstractScrollArea *scrollArea,
	Qt::ScrollBarPolicy horizontalScrollBarPolicy,
	Qt::ScrollBarPolicy verticalScrollBarPolicy);

QFormLayout *addFormSection(QBoxLayout *layout);

QSpacerItem *addFormSpacer(
	QLayout *layout, QSizePolicy::Policy vPolicy = QSizePolicy::Fixed);

QFrame *makeSeparator();

void addFormSeparator(QBoxLayout *layout);

EncapsulatedLayout *encapsulate(const QString &label, QWidget *child);

EncapsulatedLayout *indent(QWidget *child);

void encapsulateSpinBoxPrefixSuffix(QSpinBox *spinBox, const QString &text);
void encapsulateDoubleSpinBoxPrefixSuffix(
	QDoubleSpinBox *spinBox, const QString &text);

FormNote *formNote(
	const QString &text, QSizePolicy::ControlType type = QSizePolicy::Label,
	const QIcon &icon = QIcon());

void setSpacingControlType(
	EncapsulatedLayout *widget, QSizePolicy::ControlTypes type);

void setSpacingControlType(QWidget *widget, QSizePolicy::ControlType type);

QButtonGroup *addRadioGroup(
	QFormLayout *form, const QString &label, bool horizontal,
	std::initializer_list<std::pair<const QString &, int>> items);

QCheckBox *addCheckable(
	const QString &accessibleName, EncapsulatedLayout *layout, QWidget *child);

void setLabelLargeIconPixmap(
	QLabel *label, const QIcon &icon, QWidget *parent = nullptr);

QLabel *makeIconLabel(const QIcon &icon, QWidget *parent = nullptr);

void setPushButtonAction(QPushButton *button, QAction *action);

enum class Modality {
	Window,
	Application,
	// On macOS, window modal dialogs get turned into these ridiculous sheets
	// that don't have a title bar and dim the parent window, so we default to
	// application modal ones there.
#ifdef Q_OS_MACOS
	Default = Modality::Application,
#else
	Default = Modality::Window,
#endif
};

// Makes the dialog modal according to the given modality and on macOS also
// adds a close action bound to Command+Q for convenience.
void makeModal(QWidget *widget, Modality modality = Modality::Default);

void disableNativeMessageBox(QMessageBox &msgbox);

QMessageBox *makeMessage(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText, QMessageBox::Icon icon,
	QMessageBox::StandardButtons buttons);

QMessageBox *makeQuestion(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText = QString());

QMessageBox *makeInformation(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText = QString());

QMessageBox *makeInformationWithSaveButton(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText = QString());

QMessageBox *makeWarning(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText = QString());

QMessageBox *makeCritical(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText = QString());

QMessageBox *showQuestion(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText = QString());

QMessageBox *showInformation(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText = QString());

QMessageBox *showWarning(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText = QString());

QMessageBox *showCritical(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText = QString());

QMessageBox *
showUnhandledErrorMessageBox(QWidget *parent, const QString &errorMessage);

QDialog *getInputText(
	QWidget *parent, const QString &title, const QString &label,
	const QString &text, const std::function<void(const QString &)> &fn);

QDialog *getInputPassword(
	QWidget *parent, const QString &title, const QString &label,
	const QString &text, const std::function<void(const QString &)> &fn);

QDialog *getInputInt(
	QWidget *parent, const QString &title, const QString &label, int value,
	int minValue, int maxValue, const std::function<void(int)> &fn);

QDialog *getOrRaiseInputInt(
	QWidget *parent, const QString &objectName, const QString &title,
	const QString &label, int value, int minValue, int maxValue,
	const std::function<void(int)> &fn);

QDialog *getInputDouble(
	QWidget *parent, const QString &title, const QString &label, int decimals,
	double value, double minValue, double maxValue,
	const std::function<void(double)> &fn);

QDialog *getOrRaiseInputDouble(
	QWidget *parent, const QString &objectName, const QString &title,
	const QString &label, int decimals, double value, double minValue,
	double maxValue, const std::function<void(double)> &fn);

bool openOrQuestionUrl(QWidget *parent, const QUrl &url);

QMessageBox *showFfmpegUnsupportedError(QWidget *parent);

// Sets both the text and the tool tip of the given action to the given text.
void setActionText(QAction *action, const QString &text);

QString makeActionShortcutText(QString text, const QKeySequence &shortcut);
QString scrubAccelerators(const QString &text);
QString scrubEllipses(QString text);
QString scrubActionText(const QString &text);
QString toHtmlWithLink(
	const QString &text, const QString &link,
	const QString &extraAttrs = QString());

QString getHelpLink();
QString getDonationLink();

QIcon makeColorIcon(int size, const QColor &color);
QIcon makeColorIconFor(const QWidget *parent, const QColor &color);

struct MarkerColor {
	QColor color;
	QString name;
	QString layerActionText;
	QString keyFrameActionText;
	QString layerSelectActionText;
	const char *layerActionName;
	const char *keyFrameActionName;
	const char *layerSelectActionName;
};

const QVector<MarkerColor> &markerColors();

QString formatTime(long long seconds);
QString formatSeconds(long long seconds);
QString formatMinutes(long long minutes);
QString formatHours(long long hours);
QString formatDays(long long days);

QString formatWorkMinutes(long long workMinutes);

}

#endif
