// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LIBCLIENT_UTILS_TRANSFORMPARAMS_H
#define LIBCLIENT_UTILS_TRANSFORMPARAMS_H
#include <Qt>

struct TransformParams {
	qreal binaryThreshold = 0.0;
	qreal cleanEdgeLineWidth = 1.0;
	int interpolation = 0;
	bool accurate = false;

	bool operator==(const TransformParams &other) const
	{
		return binaryThreshold == other.binaryThreshold &&
			   cleanEdgeLineWidth == other.cleanEdgeLineWidth &&
			   interpolation == other.interpolation &&
			   accurate == other.accurate;
	}

	bool operator!=(const TransformParams &other) const
	{
		return !(*this == other);
	}
};

#endif
