// SPDX-License-Identifier: GPL-3.0-or-later
#include "desktop/utils/widgetutils.h"
#include "desktop/main.h"
#include "desktop/utils/longpresseventfilter.h"
#include "desktop/utils/qtguicompat.h"
#include "desktop/widgets/kis_slider_spin_box.h"
#include "libclient/config/config.h"
#include "libclient/view/enums.h"
#include "libshared/util/qtcompat.h"
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QAction>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCursor>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QFormLayout>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeySequence>
#include <QLabel>
#include <QPaintEvent>
#include <QPainter>
#include <QPair>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollBar>
#include <QSpinBox>
#include <QStyle>
#include <QStyleHints>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#ifdef Q_OS_ANDROID
#	include "libclient/utils/androidutils.h"
#endif

namespace utils {

ScopedUpdateDisabler::ScopedUpdateDisabler(QWidget *widget)
	: m_widget{widget}
	, m_wasEnabled{widget && widget->updatesEnabled()}
{
	if(m_wasEnabled) {
		widget->setUpdatesEnabled(false);
	}
}

ScopedUpdateDisabler::~ScopedUpdateDisabler()
{
	if(m_wasEnabled) {
		m_widget->setUpdatesEnabled(true);
	}
}


EncapsulatedLayout::EncapsulatedLayout()
	: QHBoxLayout()
{
	setDirection(LeftToRight);
}

QSizePolicy::ControlTypes EncapsulatedLayout::controlTypes() const
{
	if(m_controlTypes) {
		return *m_controlTypes;
	} else {
		return QHBoxLayout::controlTypes();
	}
}

void EncapsulatedLayout::setControlTypes(QSizePolicy::ControlTypes types)
{
	m_controlTypes = types;
}

// On macOS only, `QBoxLayout::effectiveMargins` adds extra hidden margins
// to the layout. This is purportedly to avoid the macOS widget decorations
// being cropped (or, I suppose, overdrawing onto other widgets), but it really
// only succeeds in breaking grid alignment since (a) controls in modern macOS
// don’t have giant shadows like they used to, and (b) the layouts are nested
// and so have plenty of space for decorations.
// The best way to deal with this is to rewrite all of Qt layouts from scratch
// (and probably also the macOS style), which is a bit beyond the scope of this
// project, so this workaround is fine.
#ifdef Q_OS_MACOS
int EncapsulatedLayout::heightForWidth(int width) const
{
	return adjustHeightForWidth(QHBoxLayout::heightForWidth(width));
}

void EncapsulatedLayout::invalidate()
{
	m_dirty = true;
	QHBoxLayout::invalidate();
}

QSize EncapsulatedLayout::maximumSize() const
{
	auto maxSize = adjustSizeHint(QHBoxLayout::maximumSize());

	if(alignment() & Qt::AlignHorizontal_Mask) {
		maxSize.setWidth(QLAYOUTSIZE_MAX);
	}
	if(alignment() & Qt::AlignVertical_Mask) {
		maxSize.setHeight(QLAYOUTSIZE_MAX);
	}

	return maxSize;
}

int EncapsulatedLayout::minimumHeightForWidth(int width) const
{
	return adjustHeightForWidth(QHBoxLayout::minimumHeightForWidth(width));
}

QSize EncapsulatedLayout::minimumSize() const
{
	return adjustSizeHint(QHBoxLayout::minimumSize());
}

// Since we override the size hint to stop the layout from growing, we
// also have to undo `QBoxLayout` correcting all the widget geometry for the
// extra fake layout margins that no longer exist.
void EncapsulatedLayout::setGeometry(const QRect &rect)
{
	recoverEffectiveMargins();

	const auto c = count();

	// Since QHBoxLayout does not expect anything to meddle with the geometry of
	// the widgets that it controls, it is necessary to restore the original
	// geometries or else widgets will start marching in the direction of any
	// asymmetrical margin correction every time the layout resizes. This
	// suggests that reusing QBoxLayout is probably a really truly bad idea.
	if(m_topMargin || m_bottomMargin) {
		for(auto i = 0; i < c; ++i) {
			auto *item = itemAt(i);
			if(auto *widget = item->widget()) {
				auto oldGeometry =
					widget->property("encapsulatedLayoutGeometry").toRect();
				if(oldGeometry.isValid()) {
					widget->setGeometry(oldGeometry);
				}
			}
		}
	}

	// This fixes the geometry of the layout box
	QHBoxLayout::setGeometry(rect.adjusted(
		-m_leftMargin, -m_topMargin, -m_rightMargin, -m_bottomMargin));

	// This fixes the position and size of all the widgets inside the layout box
	// that were adjusted with the extra `QBoxLayoutPrivate::effectiveMargins`
	//
	// TODO: Adjusting the left (and probably right) margin causes e.g.
	// checkboxes to misalign with other ones in the same form layout that are
	// not using `EncapsulatedLayout`. It also causes required whitespace on the
	// right side of inline widgets to disappear. The approach being used here
	// is cursed so it could just be implemented incorrectly, but it is also
	// possible `QBoxLayout` does something different depending on the direction
	// of the layout. Since this component is horizontal-only for now anyway,
	// just only adjust the top/bottom since those definitely need fixing.
	if(m_topMargin || m_bottomMargin) {
		for(auto i = 0; i < c; ++i) {
			auto *item = itemAt(i);
			if(auto *widget = item->widget()) {
				widget->setProperty(
					"encapsulatedLayoutGeometry", widget->geometry());
				item->setGeometry(item->geometry().adjusted(
					0, -m_topMargin, 0, m_topMargin + m_bottomMargin));
			}
		}
	}
}

QSize EncapsulatedLayout::sizeHint() const
{
	return adjustSizeHint(QHBoxLayout::sizeHint());
}

int EncapsulatedLayout::adjustHeightForWidth(int height) const
{
	if(height == -1) {
		return height;
	}

	recoverEffectiveMargins();
	return height - m_topMargin - m_bottomMargin;
}

QSize EncapsulatedLayout::adjustSizeHint(QSize size) const
{
	recoverEffectiveMargins();
	size.rwidth() -= m_leftMargin + m_rightMargin;
	size.rheight() -= m_topMargin + m_bottomMargin;

	return size;
}

void EncapsulatedLayout::recoverEffectiveMargins() const
{
	if(m_dirty) {
		m_dirty = false;
	} else {
		return;
	}

	m_leftMargin = 0;
	m_rightMargin = 0;
	m_topMargin = 0;
	m_bottomMargin = 0;

	// This is basically `QBoxLayoutPrivate::effectiveMargins`
	const auto c = count();
	auto *first = itemAt(0);
	auto *last = itemAt(c - 1);
	if(direction() == QBoxLayout::RightToLeft) {
		std::swap(first, last);
	}
	if(auto *widget = first->widget()) {
		m_leftMargin = first->geometry().left() - widget->geometry().left();
	}
	if(auto *widget = last->widget()) {
		m_rightMargin = last->geometry().right() - widget->geometry().right();
	}
	for(auto i = 0; i < c; ++i) {
		auto *item = itemAt(i);
		if(auto *widget = item->widget()) {
			const auto itemGeom = item->geometry();
			const auto widgetGeom = widget->geometry();
			m_topMargin = qMax(m_topMargin, itemGeom.top() - widgetGeom.top());
			m_bottomMargin =
				qMax(m_bottomMargin, widgetGeom.bottom() - itemGeom.bottom());
		}
	}
}
#endif


KineticScroller::KineticScroller(
	QAbstractScrollArea *parent, Qt::ScrollBarPolicy horizontalScrollBarPolicy,
	Qt::ScrollBarPolicy verticalScrollBarPolicy, int kineticScrollGesture,
	int kineticScrollThreshold, int kineticScrollHideBars)
	: QObject(parent)
	, m_scrollArea(parent)
	, m_horizontalScrollBarPolicy(horizontalScrollBarPolicy)
	, m_verticalScrollBarPolicy(verticalScrollBarPolicy)
	, m_kineticScrollGesture(int(view::KineticScrollGesture::None))
	, m_kineticScrollSensitivity(-1)
	, m_kineticScrollHideBars(false)
{
	reset(
		kineticScrollGesture, toSensitivity(kineticScrollThreshold),
		kineticScrollHideBars);
}

void KineticScroller::setVerticalScrollBarPolicy(
	Qt::ScrollBarPolicy verticalScrollBarPolicy)
{
	if(verticalScrollBarPolicy != m_verticalScrollBarPolicy) {
		m_verticalScrollBarPolicy = verticalScrollBarPolicy;
		if(!isKineticScrollingEnabled(m_kineticScrollGesture) ||
		   !m_kineticScrollHideBars) {
			m_scrollArea->setVerticalScrollBarPolicy(verticalScrollBarPolicy);
		}
	}
}

void KineticScroller::setKineticScrollGestureDelayed(int kineticScrollGesture)
{
	if(kineticScrollGesture != m_kineticScrollGesture) {
		QTimer::singleShot(0, this, [this, kineticScrollGesture] {
			reset(
				kineticScrollGesture, m_kineticScrollSensitivity,
				m_kineticScrollHideBars);
			QCoreApplication::processEvents();
		});
	}
}

void KineticScroller::setKineticScrollThresholdDelayed(
	int kineticScrollThreshold)
{
	int kineticScrollSensitivity = toSensitivity(kineticScrollThreshold);
	if(kineticScrollSensitivity != m_kineticScrollSensitivity) {
		QTimer::singleShot(0, this, [this, kineticScrollSensitivity] {
			reset(
				m_kineticScrollGesture, kineticScrollSensitivity,
				m_kineticScrollHideBars);
			QCoreApplication::processEvents();
		});
	}
}

void KineticScroller::setKineticScrollHideBarsDelayed(
	bool kineticScrollHideBars)
{
	if(kineticScrollHideBars != m_kineticScrollHideBars) {
		QTimer::singleShot(0, this, [this, kineticScrollHideBars] {
			reset(
				m_kineticScrollGesture, m_kineticScrollSensitivity,
				kineticScrollHideBars);
			QCoreApplication::processEvents();
		});
	}
}

void KineticScroller::disableKineticScrollingOnWidget(QWidget *widget)
{
	widget->installEventFilter(this);
}

// SPDX-SnippetBegin
// SPDX-License-Identifier: GPL-3.0-or-later
// SDPX—SnippetName: Based on the kinetic scroll event filter from Krita
bool KineticScroller::eventFilter(QObject *watched, QEvent *event)
{
	switch(event->type()) {
	case QEvent::Enter:
		ungrabViewport();
		break;
	case QEvent::Leave: {
		QScroller::ScrollerGestureType gestureType;
		if(isKineticScrollingEnabled(m_kineticScrollGesture, &gestureType)) {
			grabViewport(gestureType);
		}
		break;
	}
	default:
		break;
	}
	return QObject::eventFilter(watched, event);
}

void KineticScroller::reset(
	int kineticScrollGesture, int kineticScrollSensitivity,
	bool kineticScrollHideBars)
{
	ScopedUpdateDisabler disabler(m_scrollArea);
	QScroller::ScrollerGestureType gestureType;
	bool isEnabled =
		isKineticScrollingEnabled(kineticScrollGesture, &gestureType);
	bool wasEnabled = isKineticScrollingEnabled(m_kineticScrollGesture);
	if(isEnabled) {
		if(wasEnabled) {
			disableKineticScrolling();
		}
		enableKineticScrolling(
			gestureType, kineticScrollSensitivity, kineticScrollHideBars);
	} else {
		disableKineticScrolling();
	}
	m_kineticScrollGesture = kineticScrollGesture;
	m_kineticScrollSensitivity = kineticScrollSensitivity;
	m_kineticScrollHideBars = kineticScrollHideBars;
}

void KineticScroller::enableKineticScrolling(
	QScroller::ScrollerGestureType gestureType, int kineticScrollSensitivity,
	bool kineticScrollHideBars)
{
	if(kineticScrollHideBars) {
		m_scrollArea->setHorizontalScrollBarPolicy(
			Qt::ScrollBarPolicy::ScrollBarAlwaysOff);
		m_scrollArea->setVerticalScrollBarPolicy(
			Qt::ScrollBarPolicy::ScrollBarAlwaysOff);
	} else if(gestureType != QScroller::TouchGesture) {
		m_scrollArea->setHorizontalScrollBarPolicy(m_horizontalScrollBarPolicy);
		m_scrollArea->setVerticalScrollBarPolicy(m_verticalScrollBarPolicy);
		setEventFilter(m_scrollArea->horizontalScrollBar(), true);
		setEventFilter(m_scrollArea->verticalScrollBar(), true);
	}

	setScrollPerPixel(true);

	QScroller *scroller = makeViewportScroller();
	if(scroller) {
		// XXX: this leaks memory, see QTBUG-82355.
		grabViewport(gestureType);
		scroller->setScrollerProperties(
			getScrollerPropertiesForSensitivity(kineticScrollSensitivity));
	}
}

void KineticScroller::disableKineticScrolling()
{
	m_scrollArea->setHorizontalScrollBarPolicy(m_horizontalScrollBarPolicy);
	m_scrollArea->setVerticalScrollBarPolicy(m_verticalScrollBarPolicy);
	setEventFilter(m_scrollArea->horizontalScrollBar(), false);
	setEventFilter(m_scrollArea->verticalScrollBar(), false);
	if(hasViewportScroller()) {
		ungrabViewport();
	}
}

QScroller *KineticScroller::makeViewportScroller()
{
	QWidget *viewport = m_scrollArea->viewport();
	return viewport ? QScroller::scroller(viewport) : nullptr;
}

bool KineticScroller::hasViewportScroller() const
{
	QWidget *viewport = m_scrollArea->viewport();
	return viewport && QScroller::hasScroller(viewport);
}

void KineticScroller::grabViewport(QScroller::ScrollerGestureType gestureType)
{
	QWidget *viewport = m_scrollArea->viewport();
	if(viewport) {
		QScroller::grabGesture(viewport, gestureType);
	}
}

void KineticScroller::ungrabViewport()
{
	QWidget *viewport = m_scrollArea->viewport();
	if(viewport) {
		QScroller::ungrabGesture(viewport);
	}
}

void KineticScroller::setScrollPerPixel(bool scrollPerPixel)
{
	QAbstractItemView *itemView =
		qobject_cast<QAbstractItemView *>(m_scrollArea);
	if(itemView) {
		itemView->setVerticalScrollMode(
			scrollPerPixel ? QAbstractItemView::ScrollPerPixel
						   : QAbstractItemView::ScrollPerItem);
	}
}

void KineticScroller::setEventFilter(QObject *target, bool install)
{
	if(target) {
		if(install) {
			target->installEventFilter(this);
		} else {
			target->removeEventFilter(this);
		}
	}
}

QScrollerProperties KineticScroller::getScrollerPropertiesForSensitivity(
	int kineticScrollSensitivity)
{
	QScrollerProperties properties;

	// DragStartDistance seems to be based on meter per second; though
	// it's not explicitly documented, other QScroller values are in
	// that metric. To start kinetic scrolling, with minimal
	// sensitivity, we expect a drag of 10 mm, with minimum sensitivity
	// any > 0 mm.
	float mm = 0.001f;
	float resistance = 1.0f - (kineticScrollSensitivity / 100.0f);
	float mousePressEventDelay = 1.0f - 0.75f * resistance;
	// If the mouse press event delay is too large, it also ends up delaying
	// long-presses. Cap the value there for consistency.
#ifdef Q_OS_ANDROID
	int maxDelayMs = utils::androidLongPressTimeout();
#else
	// This doesn't handle the case where the interval changes in the style
	// hints while the application is running, but that's too rare to bother.
	int maxDelayMs = qApp->styleHints()->mousePressAndHoldInterval();
#endif
	float maxDelay = float(maxDelayMs) / 1000.0f;
	if(mousePressEventDelay > maxDelay) {
		mousePressEventDelay = maxDelay;
	}
	float resistanceCoefficient = 10.0f;
	float dragVelocitySmoothFactor = 1.0f;
	float minimumVelocity = 0.0f;
	float axisLockThresh = 1.0f;
	float maximumClickThroughVelocity = 0.0f;
	float flickAccelerationFactor = 1.5f;
	float overshootDragResistanceFactor = 0.1f;
	float overshootDragDistanceFactor = 0.3f;
	float overshootScrollDistanceFactor = 0.1f;
	float overshootScrollTime = 0.4f;

	properties.setScrollMetric(
		QScrollerProperties::DragStartDistance,
		resistance * resistanceCoefficient * mm);
	properties.setScrollMetric(
		QScrollerProperties::DragVelocitySmoothingFactor,
		dragVelocitySmoothFactor);
	properties.setScrollMetric(
		QScrollerProperties::MinimumVelocity, minimumVelocity);
	properties.setScrollMetric(
		QScrollerProperties::AxisLockThreshold, axisLockThresh);
	properties.setScrollMetric(
		QScrollerProperties::MaximumClickThroughVelocity,
		maximumClickThroughVelocity);
	properties.setScrollMetric(
		QScrollerProperties::MousePressEventDelay, mousePressEventDelay);
	properties.setScrollMetric(
		QScrollerProperties::AcceleratingFlickSpeedupFactor,
		flickAccelerationFactor);

	properties.setScrollMetric(
		QScrollerProperties::VerticalOvershootPolicy,
		QScrollerProperties::OvershootAlwaysOn);
	properties.setScrollMetric(
		QScrollerProperties::OvershootDragResistanceFactor,
		overshootDragResistanceFactor);
	properties.setScrollMetric(
		QScrollerProperties::OvershootDragDistanceFactor,
		overshootDragDistanceFactor);
	properties.setScrollMetric(
		QScrollerProperties::OvershootScrollDistanceFactor,
		overshootScrollDistanceFactor);
	properties.setScrollMetric(
		QScrollerProperties::OvershootScrollTime, overshootScrollTime);

	return properties;
}

int KineticScroller::toSensitivity(int kineticScrollThreshold)
{
	return 100 - qBound(0, kineticScrollThreshold, 100);
}

// SPDX-SnippetEnd

bool KineticScroller::isKineticScrollingEnabled(
	int kineticScrollGesture, QScroller::ScrollerGestureType *outGestureType)
{
	QScroller::ScrollerGestureType gestureType;
	switch(kineticScrollGesture) {
	case int(view::KineticScrollGesture::LeftClick):
		gestureType = QScroller::LeftMouseButtonGesture;
		break;
	case int(view::KineticScrollGesture::MiddleClick):
		gestureType = QScroller::MiddleMouseButtonGesture;
		break;
	case int(view::KineticScrollGesture::RightClick):
		gestureType = QScroller::RightMouseButtonGesture;
		break;
	case int(view::KineticScrollGesture::Touch):
		gestureType = QScroller::TouchGesture;
		break;
	default:
		return false;
	}
	if(outGestureType) {
		*outGestureType = gestureType;
	}
	return true;
}


// TODO: This needs to update when the style changes
static int indentSize(QWidget *widget)
{
	QStyle *style = widget->style();
	QStyleOption option;
	return style->subElementRect(QStyle::SE_CheckBoxContents, &option, nullptr)
		.left();
}

FormNote::FormNote(
	const QString &text, bool indent, const QIcon &icon, bool link)
	: QWidget()
	, m_text(text)
	, m_icon(icon)
	, m_link(link)
	, m_indent(indent ? indentSize(this) : 0)
{
	setContentsMargins(0, 0, 0, 0);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	if(m_link) {
		setCursor(Qt::PointingHandCursor);
	}
}

void FormNote::setContentsVisible(bool contentsVisible)
{
	if(contentsVisible != m_contentsVisible) {
		m_contentsVisible = contentsVisible;
		update();
	}
}

QSize FormNote::sizeHint() const
{
	return QSize(m_indent + m_iconSize + m_width, m_height);
}

QSize FormNote::minimumSizeHint() const
{
	return QSize(1, m_height);
}

void FormNote::paintEvent(QPaintEvent *event)
{
	Q_UNUSED(event);
	if(m_contentsVisible) {
		QPainter painter(this);

		if(m_link) {
			QFont font = painter.font();
			font.setUnderline(true);
			painter.setFont(font);
		} else {
			painter.setOpacity(0.7);
		}

		if(!m_icon.isNull()) {
			m_icon.paint(&painter, QRect(0, 0, m_iconSize, m_iconSize));
		}

		painter.setPen(palette().color(QPalette::Text));
		painter.drawText(
			QRect(m_indent + m_iconSize, 0, m_width, m_height), m_text);
	}
}

void FormNote::resizeEvent(QResizeEvent *event)
{
	if(!m_icon.isNull()) {
		m_iconSize =
			style()->pixelMetric(QStyle::PM_SmallIconSize, nullptr, this);
		m_indent = style()->pixelMetric(
			QStyle::PM_LayoutHorizontalSpacing, nullptr, this);
	}
	int width = event->size().width() - m_indent - m_iconSize;
	QSize size = QFontMetrics(font())
					 .boundingRect(
						 QRect(0, 0, width <= 0 ? 0xffff : width, 0xffff),
						 Qt::TextWordWrap, m_text)
					 .size();
	if(size != QSize(m_width, m_height)) {
		m_width = size.width();
		m_height = qMax(m_iconSize, size.height());
		setFixedHeight(m_height);
	}
}

void FormNote::mousePressEvent(QMouseEvent *event)
{
	if(m_link && event->button() == Qt::LeftButton) {
		event->accept();
		emit linkClicked();
	}
}

void FormNote::mouseDoubleClickEvent(QMouseEvent *event)
{
	mousePressEvent(event);
}


void showWindow(QWidget *widget, bool maximized, bool isMainWindow)
{
	// On platforms with a single main window (Android, Emscripten), we want to
	// show it always in full screen, since there's no point in ever moving it.
#ifdef SINGLE_MAIN_WINDOW
	if(isMainWindow) {
#ifdef Q_OS_ANDROID
		// On Android, full-screening is handled on the application level
		// instead. Qt kind of tries to fake it through the window, but that
		// just screws everything up.
		widget->showMaximized();
#else
		widget->showFullScreen();
#endif
		return;
	}
#else
	Q_UNUSED(isMainWindow);
#endif

#ifdef Q_OS_ANDROID
#	ifdef DRAWPILE_KRITA_PATCHED_QT
	// On Krita's patched Qt, we have a window border on Android. That's kind of
	// hacked in though, so it doesn't handle maximizing very well, we have to
	// do it manually by removing the margins.
	QScreen *screen = compat::widgetScreen(*widget);
	if(screen) {
		QRect r = screen->availableGeometry();
		if(maximized || isSmallScreenModeSize(r.size())) {
			widget->setGeometry(r.marginsRemoved(QMargins(3, 25, 3, 3)));
		}
		widget->show();
	} else {
		widget->showMaximized();
	}
#	else
	// On an unpatched Qt, there's no way to move or resize windows, so always
	// just maximize them.
	Q_UNUSED(maximized);
	widget->showMaximized();
#	endif
#else
	// On other platforms than Android, we don't need to do any stunts with our
	// windows, just maximize them as requested.
	if(maximized) {
		widget->showMaximized();
	} else {
		widget->show();
	}
#endif

#ifdef __EMSCRIPTEN__
	widget->raise(); // Depending on the parent, this doesn't happen by default.
#endif
}

void showMessageBox(QMessageBox *msgbox)
{
	msgbox->show();
#ifdef __EMSCRIPTEN__
	msgbox->raise(); // As in showWindow above.
#endif
}

void maximizeExistingWindow(QWidget *widget)
{
#ifdef Q_OS_ANDROID
	// Qt just does absolutely nothing if the widget is already visible. Setting
	// the window state to maximized also does nothing . Making the window
	// full-screen does work, but on some devices it makes the widget larger
	// than the screen viewport, so that also isn't an option.
	widget->hide();
#endif
	widget->showMaximized();
}

bool isWidgetOnSmallScreen(const QWidget *widget)
{
	if(widget) {
		QScreen *screen = compat::widgetOrPrimaryScreen(*widget);
		if(screen) {
			return isSmallScreenModeSize(screen->availableSize());
		}
	}
#ifdef Q_OS_ANDROID
	return true;
#else
	return false;
#endif
}

bool isSmallScreenModeSize(const QSize &s)
{
	static constexpr int DESKTOP_MODE_MIN_WIDTH = 1200;
	static constexpr int DESKTOP_MODE_MIN_HEIGHT = 700;
	return s.isEmpty() || s.width() < DESKTOP_MODE_MIN_WIDTH ||
		   s.height() < DESKTOP_MODE_MIN_HEIGHT;
}

void setWidgetRetainSizeWhenHidden(QWidget *widget, bool retainSize)
{
	QSizePolicy sp = widget->sizePolicy();
	sp.setRetainSizeWhenHidden(retainSize);
	widget->setSizePolicy(sp);
}

void setWidgetLongPressEnabled(QWidget *widget, bool enabled)
{
	widget->setProperty(LongPressEventFilter::ENABLED_PROPERTY, enabled);
}

void setButtonCheckedSignalsBlocked(QAbstractButton *button, bool checked)
{
	if(button) {
		QSignalBlocker blocker(button);
		button->setChecked(checked);
	}
}

void setSpinnerValueSignalsBlocked(QSpinBox *spinBox, int value)
{
	if(spinBox) {
		QSignalBlocker blocker(spinBox);
		spinBox->setValue(value);
	}
}

void setDoubleSpinnerValueSignalsBlocked(QDoubleSpinBox *spinBox, double value)
{
	if(spinBox) {
		QSignalBlocker blocker(spinBox);
		spinBox->setValue(value);
	}
}

void clickButtonGroupSignalsBlocked(QButtonGroup *group, int id)
{
	if(group) {
		QAbstractButton *button = group->button(id);
		if(button) {
			QSignalBlocker blocker(group);
			button->click();
		}
	}
}

bool moveIfOnScreen(QWidget *widget, const QPoint &pos)
{
	for(QScreen *screen : dpApp().screens()) {
		if(screen->availableGeometry().contains(pos)) {
			widget->move(pos);
			return true;
		}
	}
	return false;
}

bool setGeometryIfOnScreen(QWidget *widget, const QRect &geometry)
{
	if(!geometry.isEmpty()) {
		// Make sure at least half of the window is on screen.
		int requiredWidth = qMax(1, geometry.width() / 2);
		int requiredHeight = qMax(1, geometry.height() / 2);
		for(QScreen *screen : dpApp().screens()) {
			QRect r = screen->availableGeometry().intersected(geometry);
			if(r.width() >= requiredWidth && r.height() >= requiredHeight) {
				widget->setGeometry(geometry);
				return true;
			}
		}
	}
	return false;
}

bool sizeFitsOnScreen(QWidget *widget, const QSize &size)
{
	if(widget) {
		QScreen *screen = compat::widgetOrPrimaryScreen(*widget);
		if(screen) {
			QSize availableSize = screen->availableSize();
			int availableWidth = availableSize.width();
			int availableHeight = availableSize.height();
#if defined(Q_OS_ANDROID) && defined(DRAWPILE_KRITA_PATCHED_QT)
			// Krita's Qt has borders around windows.
			availableWidth -= 6;
			availableHeight -= 28;
#endif
			return size.width() <= availableWidth &&
				   size.height() <= availableHeight;
		}
	}
	return false;
}

QRect moveRectToFit(const QRect &subjectRect, const QRect &boundingRect)
{
	QRect rect = subjectRect;

	if(rect.x() + rect.width() > boundingRect.x() + boundingRect.width()) {
		rect.moveRight(boundingRect.x() + boundingRect.width() - 1);
	} else if(rect.x() < boundingRect.x()) {
		rect.moveLeft(boundingRect.x());
	}

	if(rect.y() + rect.height() > boundingRect.y() + boundingRect.height()) {
		rect.moveBottom(boundingRect.y() + boundingRect.height() - 1);
	} else if(rect.y() < boundingRect.y()) {
		rect.moveTop(boundingRect.y());
	}

	return rect;
}

QRectF moveRectToFitF(const QRectF &subjectRect, const QRectF &boundingRect)
{
	QRectF rect = subjectRect;

	if(rect.x() + rect.width() > boundingRect.x() + boundingRect.width()) {
		rect.moveRight(boundingRect.x() + boundingRect.width() - 1.0);
	} else if(rect.x() < boundingRect.x()) {
		rect.moveLeft(boundingRect.x());
	}

	if(rect.y() + rect.height() > boundingRect.y() + boundingRect.height()) {
		rect.moveBottom(boundingRect.y() + boundingRect.height() - 1.0);
	} else if(rect.y() < boundingRect.y()) {
		rect.moveTop(boundingRect.y());
	}

	return rect;
}

void centerOnParent(QWidget *widget)
{
	if(widget) {
		QWidget *parentWidget = widget->parentWidget();
		if(parentWidget) {
			QRect geometry = widget->geometry();
			geometry.moveCenter(parentWidget->geometry().center());
			widget->move(geometry.topLeft());
		}
	}
}

void initSortingHeader(QHeaderView *header, int sortColumn, Qt::SortOrder order)
{
	header->setSortIndicator(sortColumn, order);
#if QT_VERSION >= QT_VERSION_CHECK(6, 1, 0)
	header->setSortIndicatorClearable(true);
#endif
}

KineticScroller *bindKineticScrolling(QAbstractScrollArea *scrollArea)
{
	return bindKineticScrollingWith(
		scrollArea, Qt::ScrollBarAsNeeded, Qt::ScrollBarAsNeeded);
}

KineticScroller *bindKineticScrollingWith(
	QAbstractScrollArea *scrollArea,
	Qt::ScrollBarPolicy horizontalScrollBarPolicy,
	Qt::ScrollBarPolicy verticalScrollBarPolicy)
{
	if(scrollArea) {
		config::Config *cfg = dpAppConfig();
		KineticScroller *scroller = new KineticScroller(
			scrollArea, horizontalScrollBarPolicy, verticalScrollBarPolicy,
			cfg->getKineticScrollGesture(), cfg->getKineticScrollThreshold(),
			cfg->getKineticScrollHideBars());
		CFG_BIND_SET(
			cfg, KineticScrollGesture, scroller,
			KineticScroller::setKineticScrollGestureDelayed);
		CFG_BIND_SET(
			cfg, KineticScrollThreshold, scroller,
			KineticScroller::setKineticScrollThresholdDelayed);
		CFG_BIND_SET(
			cfg, KineticScrollHideBars, scroller,
			KineticScroller::setKineticScrollHideBarsDelayed);
		return scroller;
	} else {
		return nullptr;
	}
}

QFormLayout *addFormSection(QBoxLayout *layout)
{
	QFormLayout *formLayout = new QFormLayout;
	layout->addLayout(formLayout);
	return formLayout;
}

static int getSpacerSpacingFrom(const QWidget *parent, const QStyle *style)
{
	int rawSpacing =
		style->pixelMetric(QStyle::PM_LayoutVerticalSpacing, nullptr, parent);
	// This can be negative on macOS apparently, so we use a measured value.
	return rawSpacing < 0 ? 13 : rawSpacing * 3 / 2;
}

static int getSpacerSpacing(QLayout *layout)
{
	QWidget *parent = layout->parentWidget();
	return getSpacerSpacingFrom(parent, parent->style());
}

static int getSpacing(
	bool lastIsEmpty, bool currentIsEmpty, QSizePolicy::ControlTypes last,
	QSizePolicy::ControlTypes current, Qt::Orientation orientation,
	QWidget *parent)
{
	const QStyle *style = parent ? parent->style() : QApplication::style();

	// Post-spacer
	if(lastIsEmpty && !(current & QSizePolicy::Line)) {
		return 0;
	}

	// Spacer
	if(currentIsEmpty) {
		return getSpacerSpacingFrom(parent, style);
	}

	// Widget or layout
	int spacing = style->combinedLayoutSpacing(
		last, current, orientation, nullptr, parent);

	// TODO: This is all really just hacks for the Fusion style that should
	// probably be going into a proxy style
	if(spacing == -1) {
		const QStyle::PixelMetric pm =
			(orientation == Qt::Horizontal ? QStyle::PM_LayoutHorizontalSpacing
										   : QStyle::PM_LayoutVerticalSpacing);

		spacing = style->pixelMetric(pm, nullptr, parent);

		if(orientation == Qt::Vertical) {
			if((last | current) & QSizePolicy::Line) {
				spacing *= 2;
			} else if((last & current & QSizePolicy::RadioButton)) {
				spacing = 0;
			} else if((last & current & QSizePolicy::CheckBox)) {
				spacing /= 2;
			} else if(
				(last & QSizePolicy::CheckBox) &&
				(current & QSizePolicy::ComboBox)) {
				spacing /= 2;
			}
		}
	}

	return spacing;
}

QSpacerItem *addFormSpacer(QLayout *layout, QSizePolicy::Policy vPolicy)
{
	QSpacerItem *spacer = new QSpacerItem(
		0, getSpacerSpacing(layout), QSizePolicy::Minimum, vPolicy);
	layout->addItem(spacer);
	return spacer;
}

QFrame *makeSeparator()
{
	QFrame *separator = new QFrame;
	separator->setForegroundRole(QPalette::Dark);
	separator->setFrameShape(QFrame::HLine);
	return separator;
}

void addFormSeparator(QBoxLayout *layout)
{
	addFormSpacer(layout);
	layout->addWidget(makeSeparator());
	addFormSpacer(layout);
}

EncapsulatedLayout *encapsulate(const QString &label, QWidget *child)
{
	auto *layout = new EncapsulatedLayout;
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);

	auto text = label.split("%1");

	if(text.size() > 0 && !text.first().isEmpty()) {
		auto *left = new QLabel(text.first());
		left->setBuddy(child);
		layout->addWidget(left);
	}

	layout->addWidget(child);

	if(text.size() > 1 && !text.at(1).isEmpty()) {
		auto *right = new QLabel(text.at(1));
		right->setBuddy(child);
		layout->addWidget(right);
	}

	layout->addStretch();

	return layout;
}

EncapsulatedLayout *indent(QWidget *child)
{
	EncapsulatedLayout *layout = new EncapsulatedLayout;
	layout->setSpacing(0);
	layout->setContentsMargins(indentSize(child), 0, 0, 0);
	layout->addWidget(child);
	return layout;
}

void encapsulateSpinBoxPrefixSuffix(QSpinBox *spinBox, const QString &text)
{
	QString splitter = QStringLiteral("%1");
	compat::sizetype index = text.indexOf(splitter);
	if(index == compat::sizetype(-1)) {
		spinBox->setPrefix(text);
		spinBox->setSuffix(QString());
	} else {
		spinBox->setPrefix(text.mid(0, index));
		spinBox->setSuffix(text.mid(index + splitter.length()));
	}
}

void encapsulateDoubleSpinBoxPrefixSuffix(
	QDoubleSpinBox *spinBox, const QString &text)
{
	QString splitter = QStringLiteral("%1");
	compat::sizetype index = text.indexOf(splitter);
	if(index == compat::sizetype(-1)) {
		spinBox->setPrefix(text);
		spinBox->setSuffix(QString());
	} else {
		spinBox->setPrefix(text.mid(0, index));
		spinBox->setSuffix(text.mid(index + splitter.length()));
	}
}

FormNote *
formNote(const QString &text, QSizePolicy::ControlType type, const QIcon &icon)
{
	return new FormNote(
		text, type == QSizePolicy::CheckBox || type == QSizePolicy::RadioButton,
		icon, false);
}

void setSpacingControlType(
	EncapsulatedLayout *layout, QSizePolicy::ControlTypes type)
{
	layout->setControlTypes(type);
}

void setSpacingControlType(QWidget *widget, QSizePolicy::ControlType type)
{
	QSizePolicy policy = widget->sizePolicy();
	policy.setControlType(type);
	widget->setSizePolicy(policy);
}

QButtonGroup *addRadioGroup(
	QFormLayout *form, const QString &label, bool horizontal,
	std::initializer_list<std::pair<const QString &, int>> items)
{
	QButtonGroup *group = new QButtonGroup(form->parentWidget());

	EncapsulatedLayout *layout = nullptr;
	if(horizontal) {
		layout = new EncapsulatedLayout;
		layout->setSpacing(getSpacing(
			false, false, QSizePolicy::RadioButton, QSizePolicy::RadioButton,
			Qt::Horizontal, form->parentWidget()));
	}

	bool first = true;
	for(const auto [text, id] : items) {
		auto *button = new QRadioButton(text);
		group->addButton(button, id);
		if(horizontal) {
			layout->addWidget(button);
		} else {
			form->addRow(first ? label : nullptr, button);
			first = false;
		}
	}

	if(horizontal) {
		layout->addStretch();
		form->addRow(label, layout);
	}

	return group;
}

QCheckBox *addCheckable(
	const QString &accessibleName, EncapsulatedLayout *layout, QWidget *child)
{
	QCheckBox *check = new QCheckBox;
#if QT_CONFIG(accessibility)
	check->setAccessibleName(accessibleName);
#else
	Q_UNUSED(accessibleName);
#endif
	if(layout->count() > 0) {
		QLabel *label = qobject_cast<QLabel *>(layout->itemAt(0)->widget());
		if(label) {
			check->setText(label->text());
			layout->removeWidget(label);
			delete label;
		}
	}
	layout->insertWidget(0, check);
	child->setEnabled(false);
	QObject::connect(check, &QCheckBox::toggled, child, &QWidget::setEnabled);
	setSpacingControlType(layout, QSizePolicy::CheckBox);
	return check;
}

void setLabelLargeIconPixmap(QLabel *label, const QIcon &icon, QWidget *parent)
{
	QWidget *widget = parent ? parent : label;
	QStyle *style = widget->style();
	int labelSize =
		style->pixelMetric(QStyle::PM_LargeIconSize, nullptr, widget);
	label->setPixmap(icon.pixmap(labelSize));
}

QLabel *makeIconLabel(const QIcon &icon, QWidget *parent)
{
	QLabel *label = new QLabel;
	setLabelLargeIconPixmap(label, icon, parent);
	label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	return label;
}

void setPushButtonAction(QPushButton *button, QAction *action)
{
	if(button && action) {
		auto updateButton = [button, action] {
			button->setIcon(action->icon());
			button->setText(action->text());
			button->setToolTip(action->toolTip());
			button->setStatusTip(action->statusTip());
			button->setEnabled(action->isEnabled());
			button->setCheckable(action->isCheckable());
			button->setChecked(action->isChecked());
		};
		QObject::connect(action, &QAction::changed, button, updateButton);
		QObject::connect(
			button, &QPushButton::clicked, action,
			[action, buttonPtr = QPointer<QPushButton>(button),
			 actionPtr = QPointer<QAction>(action), updateButton] {
				action->trigger();
				// Triggering the action may have updated it in a roundabout
				// way, like because it's in a QActionGroup.
				if(buttonPtr && actionPtr) {
					updateButton();
				}
			});
		updateButton();
	}
}

void makeModal(QWidget *widget, Modality modality)
{
	if(widget) {
		widget->setWindowModality(
			modality == Modality::Application ? Qt::ApplicationModal
											  : Qt::WindowModal);
#ifdef Q_OS_MACOS
		QString quitActionName = QStringLiteral("drawpile_quit_modal");
		QAction *quitAction = widget->findChild<QAction *>(
			quitActionName, Qt::FindDirectChildrenOnly);
		if(!quitAction) {
			quitAction = new QAction(
				QCoreApplication::translate("MainWindow", "Close"), widget);
			quitAction->setShortcut(QStringLiteral("Ctrl+Q"));
			QObject::connect(
				quitAction, &QAction::triggered, widget, &QWidget::close);
			widget->addAction(quitAction);
		}
#endif
	}
}

void disableNativeMessageBox(QMessageBox &msgbox)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
	// Native dialogs have broken on Android and macOS before.
	msgbox.setOption(QMessageBox::Option::DontUseNativeDialog);
#else
	Q_UNUSED(msgbox);
#endif
}

QMessageBox *makeMessage(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText, QMessageBox::Icon icon,
	QMessageBox::StandardButtons buttons)
{
	QMessageBox *msgbox = new QMessageBox(parent);
	disableNativeMessageBox(*msgbox);
	msgbox->setAttribute(Qt::WA_DeleteOnClose);
	msgbox->setWindowModality(Qt::ApplicationModal);
	msgbox->setIcon(icon);
	msgbox->setWindowTitle(title);
	msgbox->setText(text);
	msgbox->setInformativeText(informativeText);
	msgbox->setStandardButtons(buttons);
	return msgbox;
}

QMessageBox *makeQuestion(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText)
{
	return makeMessage(
		parent, title, text, informativeText, QMessageBox::Question,
		QMessageBox::Yes | QMessageBox::No);
}

QMessageBox *makeInformation(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText)
{
	return makeMessage(
		parent, title, text, informativeText, QMessageBox::Information,
		QMessageBox::Ok);
}

QMessageBox *makeInformationWithSaveButton(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText)
{
	return makeMessage(
		parent, title, text, informativeText, QMessageBox::Information,
		QMessageBox::Save);
}

QMessageBox *makeWarning(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText)
{
	return makeMessage(
		parent, title, text, informativeText, QMessageBox::Warning,
		QMessageBox::Ok);
}

QMessageBox *makeCritical(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText)
{
	return makeMessage(
		parent, title, text, informativeText, QMessageBox::Critical,
		QMessageBox::Ok);
}

QMessageBox *showQuestion(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText)
{
	QMessageBox *msgbox = makeQuestion(parent, title, text, informativeText);
	showMessageBox(msgbox);
	return msgbox;
}

QMessageBox *showInformation(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText)
{
	QMessageBox *msgbox = makeInformation(parent, title, text, informativeText);
	showMessageBox(msgbox);
	return msgbox;
}

QMessageBox *showWarning(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText)
{
	QMessageBox *msgbox = makeWarning(parent, title, text, informativeText);
	showMessageBox(msgbox);
	return msgbox;
}

QMessageBox *showCritical(
	QWidget *parent, const QString &title, const QString &text,
	const QString &informativeText)
{
	QMessageBox *msgbox = makeCritical(parent, title, text, informativeText);
	showMessageBox(msgbox);
	return msgbox;
}

QMessageBox *
showUnhandledErrorMessageBox(QWidget *parent, const QString &errorMessage)
{
	QString objectName = QStringLiteral("unhandlederrorbox");
	QMessageBox *box = parent->findChild<QMessageBox *>(
		objectName, Qt::FindDirectChildrenOnly);
	if(box) {
		qWarning(
			"Unhandled error while another one is being presented: %s",
			qUtf8Printable(errorMessage));
	} else {
		box = utils::makeWarning(
			parent,
			QCoreApplication::translate(
				"dialogs::ProjectDialog", "Unexpected Error"),
			errorMessage);
		box->setInformativeText(
			QCoreApplication::translate(
				"dialogs::ProjectDialog",
				"This is probably a bug in Drawpile."));
		box->setObjectName(objectName);
		box->show();
	}
	return box;
}

void setActionText(QAction *action, const QString &text)
{
	if(action) {
		action->setText(text);
		if(!action->shortcut().isEmpty()) {
			action->setToolTip(
				utils::makeActionShortcutText(text, action->shortcut()));
		}
	}
}

QString makeActionShortcutText(QString text, const QKeySequence &shortcut)
{
	// In languages with non-latin alphabets, it's a common
	// convention to add a keyboard shortcut like this:
	// English: &File
	// Japanese: ファイル(&F)
	int i = text.lastIndexOf(QStringLiteral("(&"));
	if(i > 0) {
		text.truncate(i);
	}

	static const QRegularExpression acceleratorRegex(QStringLiteral("&([^&])"));
	text.replace(acceleratorRegex, QStringLiteral("\\1"));

	if(shortcut.isEmpty()) {
		return text;
	} else {
		//: This makes an action and a keyboard shortcut, like "Undo
		//: (Ctrl+Z)". %1 is the action, %2 is the shortcut. You only
		//: need to change this if your language uses different spaces
		//: or parentheses, otherwise just leave it as-is.
		return QCoreApplication::translate("MainWindow", "%1 (%2)")
			.arg(text, shortcut.toString(QKeySequence::NativeText));
	}
}

QString scrubAccelerators(const QString &text)
{
	return makeActionShortcutText(text, QKeySequence());
}

QString scrubEllipses(QString text)
{
	static const QRegularExpression ellipsesRegex(QStringLiteral("…|\\.{3,}"));
	text.replace(ellipsesRegex, QString());
	return text;
}

QString scrubActionText(const QString &text)
{
	return scrubEllipses(scrubAccelerators(text));
}

QString toHtmlWithLink(
	const QString &text, const QString &link, const QString &extraAttrs)
{
	static const QRegularExpression linkRegex(
		QStringLiteral("\\[([^\\[\\]]+)\\]"));
	QString html = text;
#ifdef Q_OS_ANDROID
	// Hearts don't work on Android.
	static const QRegularExpression heartRegex(QStringLiteral("♥\\s+"));
	html.replace(heartRegex, QString());
#endif
	html = html.toHtmlEscaped();
	html.replace(
		linkRegex, QStringLiteral("<a href=\"%1\" %2>\\1</a>")
					   .arg(link.toHtmlEscaped(), extraAttrs));
	return html;
}


namespace {
static QString appendLanguageQueryParam(const QString &s)
{
	const QString &language = dpApp().language();
	if(language.isEmpty()) {
		return s;
	} else {
		return QStringLiteral("%1?lang=%2").arg(s, language.toHtmlEscaped());
	}
}
}

QString getHelpLink()
{
	return appendLanguageQueryParam(
		QStringLiteral("https://drawpile.net/help/"));
}

QString getDonationLink()
{
	return appendLanguageQueryParam(
		QStringLiteral("https://drawpile.net/donate/"));
}

namespace {
static QDialog *getInputTextWith(
	QWidget *parent, const QString &title, const QString &label,
	const QString &text, const std::function<void(const QString &)> &fn,
	QLineEdit::EchoMode echoMode)
{
	QInputDialog *dlg = new QInputDialog(parent);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	dlg->setWindowTitle(title);
	dlg->setLabelText(label);
	dlg->setInputMode(QInputDialog::TextInput);
	dlg->setTextEchoMode(echoMode);
	dlg->setTextValue(text);
	QObject::connect(dlg, &QInputDialog::textValueSelected, parent, fn);
	dlg->show();
	return dlg;
}

static QDialog *raiseExistingDialog(QWidget *parent, const QString &objectName)
{
	if(parent && !objectName.isEmpty()) {
		QDialog *existingDlg = parent->findChild<QDialog *>(
			objectName, Qt::FindDirectChildrenOnly);
		if(existingDlg) {
			existingDlg->activateWindow();
			existingDlg->raise();
			return existingDlg;
		}
	}
	return nullptr;
}
}

QDialog *getInputText(
	QWidget *parent, const QString &title, const QString &label,
	const QString &text, const std::function<void(const QString &)> &fn)
{
	return getInputTextWith(parent, title, label, text, fn, QLineEdit::Normal);
}

QDialog *getInputPassword(
	QWidget *parent, const QString &title, const QString &label,
	const QString &text, const std::function<void(const QString &)> &fn)
{
	return getInputTextWith(
		parent, title, label, text, fn, QLineEdit::Password);
}

QDialog *getInputInt(
	QWidget *parent, const QString &title, const QString &label, int value,
	int minValue, int maxValue, const std::function<void(int)> &fn)
{
	QDialog *dlg = new QDialog(parent);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	dlg->setWindowTitle(title);

	QVBoxLayout *layout = new QVBoxLayout(dlg);
	layout->setSizeConstraint(QLayout::SetMinAndMaxSize);

	QLabel *inputLabel = new QLabel(label);
	layout->addWidget(inputLabel);

	KisSliderSpinBox *inputSpinner = new KisSliderSpinBox;
	inputSpinner->setIndeterminate(true);
	inputSpinner->setRange(minValue, maxValue);
	inputSpinner->setValue(value);
	inputLabel->setBuddy(inputSpinner);
	layout->addWidget(inputSpinner);

	QDialogButtonBox *buttons =
		new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	layout->addWidget(buttons);

	QObject::connect(
		buttons, &QDialogButtonBox::accepted, dlg, &QDialog::accept);
	QObject::connect(
		buttons, &QDialogButtonBox::rejected, dlg, &QDialog::reject);
	QObject::connect(dlg, &QDialog::accepted, parent, [fn, inputSpinner] {
		fn(inputSpinner->value());
	});

	dlg->show();
	return dlg;
}

QDialog *getOrRaiseInputInt(
	QWidget *parent, const QString &objectName, const QString &title,
	const QString &label, int value, int minValue, int maxValue,
	const std::function<void(int)> &fn)
{
	if(QDialog *existingDlg = raiseExistingDialog(parent, objectName)) {
		return existingDlg;
	} else {
		QDialog *dlg =
			getInputInt(parent, title, label, value, minValue, maxValue, fn);
		dlg->setObjectName(objectName);
		return dlg;
	}
}

QDialog *getInputDouble(
	QWidget *parent, const QString &title, const QString &label, int decimals,
	double value, double minValue, double maxValue,
	const std::function<void(double)> &fn)
{
	QDialog *dlg = new QDialog(parent);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	dlg->setWindowTitle(title);

	QVBoxLayout *layout = new QVBoxLayout(dlg);
	layout->setSizeConstraint(QLayout::SetMinAndMaxSize);

	QLabel *inputLabel = new QLabel(label);
	layout->addWidget(inputLabel);

	KisDoubleSliderSpinBox *inputSpinner = new KisDoubleSliderSpinBox;
	inputSpinner->setIndeterminate(true);
	inputSpinner->setRange(minValue, maxValue, decimals);
	inputSpinner->setValue(value);
	inputLabel->setBuddy(inputSpinner);
	layout->addWidget(inputSpinner);

	QDialogButtonBox *buttons =
		new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	layout->addWidget(buttons);

	QObject::connect(
		buttons, &QDialogButtonBox::accepted, dlg, &QDialog::accept);
	QObject::connect(
		buttons, &QDialogButtonBox::rejected, dlg, &QDialog::reject);
	QObject::connect(dlg, &QDialog::accepted, parent, [fn, inputSpinner] {
		fn(inputSpinner->value());
	});

	dlg->show();
	return dlg;
}

QDialog *getOrRaiseInputDouble(
	QWidget *parent, const QString &objectName, const QString &title,
	const QString &label, int decimals, double value, double minValue,
	double maxValue, const std::function<void(double)> &fn)
{
	if(QDialog *existingDlg = raiseExistingDialog(parent, objectName)) {
		return existingDlg;
	} else {
		QDialog *dlg = getInputDouble(
			parent, title, label, decimals, value, minValue, maxValue, fn);
		dlg->setObjectName(objectName);
		return dlg;
	}
}

bool openOrQuestionUrl(QWidget *parent, const QUrl &url)
{
	if(!url.isValid() || url.isLocalFile() || url.isRelative()) {
		return false;
	}

	QString scheme = url.scheme();
	if((scheme.compare(QStringLiteral("http"), Qt::CaseInsensitive) != 0 &&
		scheme.compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0)) {
		return false;
	}

	QString host = url.host();
	if(host.isEmpty()) {
		return false;
	}

	if(host.compare(QStringLiteral("drawpile.net"), Qt::CaseInsensitive) == 0 ||
	   host.endsWith(QStringLiteral(".drawpile.net"), Qt::CaseInsensitive)) {
		QDesktopServices::openUrl(url);
	} else {
		QMessageBox *box = makeQuestion(
			parent, QCoreApplication::translate("LinkCheck", "Open Link"),
			QCoreApplication::translate(
				"LinkCheck",
				"This link will take you to the website at \"%1\", which is "
				"not run by Drawpile. Are you sure you want to go there?")
				.arg(host));
		box->setTextFormat(Qt::PlainText);
		box->button(QMessageBox::Yes)
			->setText(
				QCoreApplication::translate("LinkCheck", "Yes, visit website"));
		box->button(QMessageBox::No)
			->setText(QCoreApplication::translate("LinkCheck", "No, cancel"));
		QObject::connect(
			box, &QMessageBox::accepted, parent,
			std::bind(&QDesktopServices::openUrl, url));
		box->show();
	}
	return true;
}

QMessageBox *showFfmpegUnsupportedError(QWidget *parent)
{
	return showWarning(
		parent,
		QCoreApplication::translate(
			"dialogs::FfmpegDialog", "Programming Error"),
		QCoreApplication::translate(
			"dialogs::FfmpegDialog",
			"FFmpeg is not supported on this platform."),
		QCoreApplication::translate(
			"dialogs::FfmpegDialog",
			"If you see this message, you found a bug in Drawpile."));
}

QIcon makeColorIcon(int size, const QColor &color)
{
	int half = size / 2;
	QPixmap pixmap(size, size);
	if(color.isValid()) {
		pixmap.fill(color);
		if(color.alpha() != 255) {
			QPainter painter(&pixmap);
			painter.setCompositionMode(
				QPainter::CompositionMode_DestinationOver);
			painter.fillRect(0, 0, half, half, Qt::gray);
			painter.fillRect(half, 0, half, half, Qt::white);
			painter.fillRect(0, half, half, half, Qt::white);
			painter.fillRect(half, half, half, half, Qt::gray);
		}
	} else {
		pixmap.fill(Qt::white);
		QPainter painter(&pixmap);
		painter.fillRect(0, 0, half, half, Qt::gray);
		painter.fillRect(half, half, half, half, Qt::gray);
	}
	return QIcon(pixmap);
}

QIcon makeColorIconFor(const QWidget *parent, const QColor &color)
{
	Q_ASSERT(parent);
	return makeColorIcon(
		parent->style()->pixelMetric(QStyle::PM_ButtonIconSize), color);
}

const QVector<MarkerColor> &markerColors()
{
	static QVector<MarkerColor> instance = {
		{
			Qt::transparent,
			QCoreApplication::translate("MarkerColors", "None"),
			QCoreApplication::translate("MarkerColors", "Unmark layer"),
			QCoreApplication::translate("MarkerColors", "Unmark key frame"),
			QString(),
			"layer-mark-none",
			"key-frame-mark-none",
			nullptr,
		},
		{
			QColor(0xff5491b5),
			QCoreApplication::translate("MarkerColors", "Blue"),
			QCoreApplication::translate("MarkerColors", "Mark layer blue"),
			QCoreApplication::translate("MarkerColors", "Mark key frame blue"),
			QCoreApplication::translate(
				"MarkerColors", "Select blue-marked layer"),
			"layer-mark-blue",
			"key-frame-mark-blue",
			"layer-select-blue",
		},
		{
			QColor(0xff81a73e),
			QCoreApplication::translate("MarkerColors", "Green"),
			QCoreApplication::translate("MarkerColors", "Mark layer green"),
			QCoreApplication::translate("MarkerColors", "Mark key frame green"),
			QCoreApplication::translate(
				"MarkerColors", "Select green-marked layer"),
			"layer-mark-green",
			"key-frame-mark-green",
			"layer-select-green",
		},
		{
			QColor(0xffc9bb3d),
			QCoreApplication::translate("MarkerColors", "Yellow"),
			QCoreApplication::translate("MarkerColors", "Mark layer yellow"),
			QCoreApplication::translate(
				"MarkerColors", "Mark key frame yellow"),
			QCoreApplication::translate(
				"MarkerColors", "Select yellow-marked layer"),
			"layer-mark-yellow",
			"key-frame-mark-yellow",
			"layer-select-yellow",
		},
		{
			QColor(0xffcf8f3e),
			QCoreApplication::translate("MarkerColors", "Orange"),
			QCoreApplication::translate("MarkerColors", "Mark layer orange"),
			QCoreApplication::translate(
				"MarkerColors", "Mark key frame orange"),
			QCoreApplication::translate(
				"MarkerColors", "Select orange-marked layer"),
			"layer-mark-orange",
			"key-frame-mark-orange",
			"layer-select-orange",
		},
		{
			QColor(0xff945c3e),
			QCoreApplication::translate("MarkerColors", "Brown"),
			QCoreApplication::translate("MarkerColors", "Mark layer brown"),
			QCoreApplication::translate("MarkerColors", "Mark key frame brown"),
			QCoreApplication::translate(
				"MarkerColors", "Select brown-marked layer"),
			"layer-mark-brown",
			"key-frame-mark-brown",
			"layer-select-brown",
		},
		{
			QColor(0xffc23535),
			QCoreApplication::translate("MarkerColors", "Red"),
			QCoreApplication::translate("MarkerColors", "Mark layer red"),
			QCoreApplication::translate("MarkerColors", "Mark key frame red"),
			QCoreApplication::translate(
				"MarkerColors", "Select red-marked layer"),
			"layer-mark-red",
			"key-frame-mark-red",
			"layer-select-red",
		},
		{
			QColor(0xff9f5fac),
			QCoreApplication::translate("MarkerColors", "Purple"),
			QCoreApplication::translate("MarkerColors", "Mark layer purple"),
			QCoreApplication::translate(
				"MarkerColors", "Mark key frame purple"),
			QCoreApplication::translate(
				"MarkerColors", "Select purple-marked layer"),
			"layer-mark-purple",
			"key-frame-mark-purple",
			"layer-select-purple",
		},
		{
			QColor(0xff7a7b76),
			QCoreApplication::translate("MarkerColors", "Gray"),
			QCoreApplication::translate("MarkerColors", "Mark layer gray"),
			QCoreApplication::translate("MarkerColors", "Mark key frame gray"),
			QCoreApplication::translate(
				"MarkerColors", "Select gray-marked layer"),
			"layer-mark-gray",
			"key-frame-mark-gray",
			"layer-select-gray",
		},
	};
	return instance;
}

QString formatTime(long long seconds)
{
	QStringList pieces;

	long long days = seconds / 86400LL;
	if(days != 0LL) {
		seconds -= days * 86400LL;
		pieces.append(formatDays(days));
	}

	long long hours = seconds / 3600LL;
	if(hours != 0LL) {
		seconds -= hours * 3600LL;
		pieces.append(formatHours(hours));
	}

	long long minutes = seconds / 60LL;
	if(minutes != 0LL) {
		seconds -= minutes * 60LL;
		pieces.append(formatMinutes(minutes));
	}

	if(seconds != 0LL || pieces.isEmpty()) {
		pieces.append(formatSeconds(seconds));
	}

	//: This string joins the hours, minutes and seconds for the idle time.
	return pieces.join(QCoreApplication::translate("Time", ", "));
}

QString formatSeconds(long long seconds)
{
	return QCoreApplication::translate(
		"Time", "%n second(s)", nullptr, seconds);
}

QString formatMinutes(long long minutes)
{
	return QCoreApplication::translate(
		"Time", "%n minute(s)", nullptr, minutes);
}

QString formatHours(long long hours)
{
	return QCoreApplication::translate("Time", "%n hour(s)", nullptr, hours);
}

QString formatDays(long long days)
{
	return QCoreApplication::translate("Time", "%n days(s)", nullptr, days);
}

QString formatWorkMinutes(long long ownWorkMinutes)
{
	if(ownWorkMinutes >= 0LL) {
		int minutes = int(ownWorkMinutes % 60LL);
		QString minutesString = QCoreApplication::translate(
			"WorkTime", "%n minute(s)", nullptr, minutes);
		if(ownWorkMinutes < 60LL) {
			return minutesString;
		} else {
			int hours = int(ownWorkMinutes / 60LL);
			QString hoursString = QCoreApplication::translate(
				"WorkTime", "%n hour(s)", nullptr, hours);
			// %1 is hours, %2 is minutes. So this turns into something like
			// "1 hour and 15 minutes".
			return QCoreApplication::translate("WorkTime", "%1 and %2")
				.arg(hoursString, minutesString);
		}
	} else {
		//: An unknown work time. Will be shown to the user like "Your work
		//: time: unknown".
		return QCoreApplication::translate("WorkTime", "unknown");
	}
}

}
