//
// Copyright (c) 2009-2010 Mikko Mononen memon@inside.org
//
// This software is provided 'as-is', without any express or implied
// warranty.  In no event will the authors be held liable for any damages
// arising from the use of this software.
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it
// freely, subject to the following restrictions:
// 1. The origin of this software must not be misrepresented; you must not
//    claim that you wrote the original software. If you use this software
//    in a product, an acknowledgment in the product documentation would be
//    appreciated but is not required.
// 2. Altered source versions must be plainly marked as such, and must not be
//    misrepresented as being the original software.
// 3. This notice may not be removed or altered from any source distribution.
//

#include "Recast.h"
#include "RecastAlloc.h"
#include <assert.h>

#include <string.h> // for memcpy and memset

static void updateDistanceToBoundary(
	unsigned char* distanceToBoundary, const int spanIndex, const int neighborSpanIndex, const int distance)
{
	if (neighborSpanIndex < 0)
	{
		return;
	}
	const unsigned char newDistance
		= (unsigned char)rcMin((int)distanceToBoundary[neighborSpanIndex] + distance, 255);
	if (newDistance < distanceToBoundary[spanIndex])
	{
		distanceToBoundary[spanIndex] = newDistance;
	}
}

bool rcErodeWalkableArea(rcContext* context, const int erosionRadius, rcCompactHeightfield& compactHeightfield)
{
	assert(context != NULL);

	rcScopedTimer timer(context, RC_TIMER_ERODE_AREA);

	unsigned char* distanceToBoundary = (unsigned char*)rcAlloc(sizeof(unsigned char) * compactHeightfield.spanCount,
	                                                            RC_ALLOC_TEMP);
	if (!distanceToBoundary)
	{
		context->log(RC_LOG_ERROR, "erodeWalkableArea: Out of memory 'dist' (%d).", compactHeightfield.spanCount);
		return false;
	}
	memset(distanceToBoundary, 0xff, sizeof(unsigned char) * compactHeightfield.spanCount);
	
	// Mark boundary cells.
	for (int spanIndex = 0; spanIndex < compactHeightfield.spanCount; ++spanIndex)
	{
		if (compactHeightfield.areas[spanIndex] == RC_NULL_AREA)
		{
			distanceToBoundary[spanIndex] = 0;
			continue;
		}

		for (int direction = 0; direction < 4; ++direction)
		{
			const int neighborSpanIndex = compactHeightfield.neighbors[spanIndex * 4 + direction];
			if (neighborSpanIndex < 0 || compactHeightfield.areas[neighborSpanIndex] == RC_NULL_AREA)
			{
				distanceToBoundary[spanIndex] = 0;
				break;
			}
		}
	}
	
	// Pass 1
	for (int spanIndex = 0; spanIndex < compactHeightfield.spanCount; ++spanIndex)
	{
		const int west = compactHeightfield.neighbors[spanIndex * 4];
		updateDistanceToBoundary(distanceToBoundary, spanIndex, west, 2);
		if (west >= 0)
		{
			updateDistanceToBoundary(
				distanceToBoundary, spanIndex, compactHeightfield.neighbors[west * 4 + 3], 3);
		}
		const int north = compactHeightfield.neighbors[spanIndex * 4 + 3];
		updateDistanceToBoundary(distanceToBoundary, spanIndex, north, 2);
		if (north >= 0)
		{
			updateDistanceToBoundary(
				distanceToBoundary, spanIndex, compactHeightfield.neighbors[north * 4 + 2], 3);
		}
	}

	// Pass 2
	for (int spanIndex = compactHeightfield.spanCount - 1; spanIndex >= 0; --spanIndex)
	{
		const int east = compactHeightfield.neighbors[spanIndex * 4 + 2];
		updateDistanceToBoundary(distanceToBoundary, spanIndex, east, 2);
		if (east >= 0)
		{
			updateDistanceToBoundary(
				distanceToBoundary, spanIndex, compactHeightfield.neighbors[east * 4 + 1], 3);
		}
		const int south = compactHeightfield.neighbors[spanIndex * 4 + 1];
		updateDistanceToBoundary(distanceToBoundary, spanIndex, south, 2);
		if (south >= 0)
		{
			updateDistanceToBoundary(
				distanceToBoundary, spanIndex, compactHeightfield.neighbors[south * 4], 3);
		}
	}

	const unsigned char minBoundaryDistance = (unsigned char)(erosionRadius * 2);
	for (int spanIndex = 0; spanIndex < compactHeightfield.spanCount; ++spanIndex)
	{
		if (distanceToBoundary[spanIndex] < minBoundaryDistance)
		{
			compactHeightfield.areas[spanIndex] = RC_NULL_AREA;
		}
	}

	rcFree(distanceToBoundary);
	
	return true;
}

