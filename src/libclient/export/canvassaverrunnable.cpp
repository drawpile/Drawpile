// SPDX-License-Identifier: GPL-3.0-or-later
extern "C" {
#include <dpimpex/save.h>
}
#include "libclient/canvas/paintengine.h"
#include "libclient/drawdance/annotation.h"
#include "libclient/drawdance/geom.h"
#include "libclient/drawdance/global.h"
#include "libclient/drawdance/image.h"
#include "libclient/export/canvassaverrunnable.h"
#include "libclient/io/files.h"
#include "libclient/utils/annotations.h"
#include <QElapsedTimer>
#include <QPainter>
#include <QRandomGenerator>
#ifdef Q_OS_ANDROID
#	include <QDateTime>
#	include <QDir>
#	include <QFile>
#endif

CanvasSaverRunnable::CanvasSaverRunnable(
	const drawdance::CanvasState &canvasState, DP_SaveImageType type,
	const QString &path, QRect crop, int selectionId,
	const canvas::PaintEngine *paintEngine, bool bakeAnnotations,
	QObject *parent)
	: QObject(parent)
	, m_canvasState(canvasState)
	, m_type(type)
	, m_path(path)
	, m_crop(crop)
	, m_selectionId(selectionId)
	, m_bakeAnnotations(bakeAnnotations)
{
	if(paintEngine && DP_save_image_type_is_flat_image(type)) {
		m_vmb = new drawdance::ViewModeBuffer;
		m_vmf = paintEngine->viewModeFilter(*m_vmb, m_canvasState);
	}
}

CanvasSaverRunnable::~CanvasSaverRunnable()
{
	delete m_vmb;
}

void CanvasSaverRunnable::run()
{
	QElapsedTimer timer;
	timer.start();

#ifdef Q_OS_ANDROID
	// Android doesn't support QSaveFile and KArchive doesn't support the
	// Truncate mode required on Android to not leave potential garbage at the
	// end of the file written to, so we have to jigger this stuff ourselves.
	QString tempPath =
		QDir::temp().filePath(QStringLiteral("save_%1_%2")
								  .arg(QDateTime::currentMSecsSinceEpoch())
								  .arg(QRandomGenerator::global()->generate()));
	QByteArray pathBytes = tempPath.toUtf8();
#else
	QByteArray pathBytes = m_path.toUtf8();
#endif

	const char *path = pathBytes.constData();
	drawdance::DrawContext dc = drawdance::DrawContextPool::acquire();
	DP_SaveContext sc =
		DP_save_context_make(m_canvasState.get(), dc.get(), m_type, path);
	sc.in.mask_selection_id = m_selectionId;

	if(m_bakeAnnotations) {
		sc.in.bake_annotation = bakeAnnotation;
	}

	DP_Rect r;
	if(!m_crop.isEmpty() && drawdance::rectQtToDp(m_crop, r)) {
		sc.in.crop_or_null = &r;
	}

	if(m_vmb) {
		sc.in.vmf_or_null = &m_vmf;
	}

	bool ok = DP_save_canvas(&sc);

#ifdef Q_OS_ANDROID
	QFile tempFile(tempPath);
	if(ok) {
		sc.out.result = copyToTargetFile(tempFile);
	}
	if(!tempFile.remove()) {
		qWarning(
			"Error removing temporary file '%s': %s", path,
			qUtf8Printable(tempFile.errorString()));
	}
#else
	Q_UNUSED(ok);
#endif

	switch(sc.out.result) {
	case DP_SAVE_RESULT_SUCCESS:
		Q_EMIT saveSucceeded(timer.elapsed());
		break;
	case DP_SAVE_RESULT_CANCEL:
		Q_EMIT saveCancelled();
		break;
	default:
		Q_EMIT saveFailed(saveResultToErrorString(sc.out.result, m_type));
		break;
	}
}

QImage CanvasSaverRunnable::flattenCanvas(
	const drawdance::CanvasState &canvasState, QRect crop, int selectionId,
	const canvas::PaintEngine *paintEngine, bool bakeAnnotations,
	bool includeBackground)
{
	drawdance::DrawContext dc = drawdance::DrawContextPool::acquire();
	DP_SaveContext sc =
		DP_save_flatten_context_make(canvasState.get(), dc.get());
	sc.in.mask_selection_id = selectionId;

	if(bakeAnnotations) {
		sc.in.bake_annotation = bakeAnnotation;
	}

	DP_Rect r;
	if(!crop.isEmpty() && drawdance::rectQtToDp(crop, r)) {
		sc.in.crop_or_null = &r;
	}

	DP_Image *img;
	if(paintEngine) {
		drawdance::ViewModeBuffer vmb;
		DP_ViewModeFilter vmf = paintEngine->viewModeFilter(vmb, canvasState);
		sc.in.vmf_or_null = &vmf;
		img = DP_save_flatten(&sc, includeBackground);
	} else {
		img = DP_save_flatten(&sc, includeBackground);
	}

	return drawdance::wrapImage(img);
}

QString CanvasSaverRunnable::saveResultToErrorString(
	DP_SaveResult result, DP_SaveImageType type)
{
	switch(result) {
	case DP_SAVE_RESULT_SUCCESS:
	case DP_SAVE_RESULT_CANCEL:
		return QString{};
	case DP_SAVE_RESULT_BAD_ARGUMENTS:
		return tr("Bad arguments, this is probably a bug in Drawpile.");
	case DP_SAVE_RESULT_BAD_DIMENSIONS:
		return badDimensionsErrorString(
			DP_save_image_type_max_dimension(type),
			QString::fromUtf8(DP_save_image_type_name(type)));
	case DP_SAVE_RESULT_UNKNOWN_FORMAT:
		return tr("Unsupported format.");
	case DP_SAVE_RESULT_FLATTEN_ERROR:
		return tr("Couldn't merge the canvas into a flat image.");
	case DP_SAVE_RESULT_OPEN_ERROR:
		return tr("Couldn't open file for writing.");
	case DP_SAVE_RESULT_WRITE_ERROR:
		return tr(
			"Save operation failed, but the file might have been "
			"partially written.");
	case DP_SAVE_RESULT_INTERNAL_ERROR:
		return tr("Internal error during saving.");
	}
	return tr("Unknown error.");
}

QString CanvasSaverRunnable::badDimensionsErrorString(
	int maxDimension, const QString &format)
{
	//: %1 is a number and %2 is a file format. For example, the message
	//: will say "…must be between 1 and 65535 for JPEG."
	return tr("Canvas size out of bounds, width and height must be between 1 "
			  "and %1 for %2.")
		.arg(QString::number(maxDimension), format);
}


bool CanvasSaverRunnable::copyFileContents(
	QFileDevice &sourceFile, QFileDevice &targetFile)
{
	QString error;
	if(io::copyFileContents(sourceFile, targetFile, error)) {
		return true;
	} else {
		QByteArray errorBytes = error.toUtf8();
		DP_error_set_string(
			errorBytes.constData(), size_t(errorBytes.length()));
		return false;
	}
}

bool CanvasSaverRunnable::bakeAnnotation(
	void *user, DP_Annotation *a, unsigned char *out)
{
	Q_UNUSED(user);
	drawdance::Annotation annotation = drawdance::Annotation::inc(a);
	QImage img(
		out, annotation.width(), annotation.height(),
		QImage::Format_ARGB32_Premultiplied);
	img.fill(0);
	QPainter painter(&img);
	utils::paintAnnotation(
		&painter, annotation.size(), annotation.backgroundColor(),
		annotation.text(), annotation.alias(), annotation.valign());
	return true;
}

#ifdef Q_OS_ANDROID
DP_SaveResult CanvasSaverRunnable::copyToTargetFile(QFile &tempFile) const
{
	if(!tempFile.open(QIODevice::ReadOnly)) {
		DP_error_set(
			"Error opening temp file '%s': %s",
			qUtf8Printable(tempFile.fileName()),
			qUtf8Printable(tempFile.errorString()));
		return DP_SAVE_RESULT_OPEN_ERROR;
	}

	QFile targetFile(m_path);
	if(!targetFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		DP_error_set(
			"Error opening target file '%s': %s",
			qUtf8Printable(targetFile.fileName()),
			qUtf8Printable(targetFile.errorString()));
		tempFile.close();
		return DP_SAVE_RESULT_OPEN_ERROR;
	}

	bool copyOk = copyFileContents(tempFile, targetFile);
	tempFile.close();
	targetFile.close();
	if(copyOk) {
		return DP_SAVE_RESULT_SUCCESS;
	} else {
		return DP_SAVE_RESULT_WRITE_ERROR;
	}
}
#endif
