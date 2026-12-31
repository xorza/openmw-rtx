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

#include <math.h>
#include "Recast.h"
#include "RecastAlloc.h"
#include "RecastAssert.h"

/// Check whether two bounding boxes overlap
///
/// @param[in]	aMin	Min axis extents of bounding box A
/// @param[in]	aMax	Max axis extents of bounding box A
/// @param[in]	bMin	Min axis extents of bounding box B
/// @param[in]	bMax	Max axis extents of bounding box B
/// @returns true if the two bounding boxes overlap.  False otherwise.
static bool overlapBounds(const float* aMin, const float* aMax, const float* bMin, const float* bMax)
{
	return
		aMin[0] <= bMax[0] && aMax[0] >= bMin[0] &&
		aMin[1] <= bMax[1] && aMax[1] >= bMin[1] &&
		aMin[2] <= bMax[2] && aMax[2] >= bMin[2];
}

/// Allocates a new span in the heightfield.
/// Use a memory pool and free list to minimize actual allocations.
/// 
/// @param[in]	heightfield		The heightfield
/// @returns A pointer to the allocated or re-used span memory. 
static rcSpan* allocSpan(rcHeightfield& heightfield)
{
	// If necessary, allocate new page and update the freelist.
	if (heightfield.freelist == NULL || heightfield.freelist->next == NULL)
	{
		// Create new page.
		// Allocate memory for the new pool.
		rcSpanPool* spanPool = (rcSpanPool*)rcAlloc(sizeof(rcSpanPool), RC_ALLOC_PERM);
		if (spanPool == NULL)
		{
			return NULL;
		}

		// Add the pool into the list of pools.
		spanPool->next = heightfield.pools;
		heightfield.pools = spanPool;
		
		// Add new spans to the free list.
		rcSpan* freeList = heightfield.freelist;
		rcSpan* head = &spanPool->items[0];
		rcSpan* it = &spanPool->items[RC_SPANS_PER_POOL];
		do
		{
			--it;
			it->next = freeList;
			freeList = it;
		}
		while (it != head);
		heightfield.freelist = it;
	}

	// Pop item from the front of the free list.
	rcSpan* newSpan = heightfield.freelist;
	heightfield.freelist = heightfield.freelist->next;
	return newSpan;
}

/// Releases the memory used by the span back to the heightfield, so it can be re-used for new spans.
/// @param[in]	heightfield		The heightfield.
/// @param[in]	span	A pointer to the span to free
static void freeSpan(rcHeightfield& heightfield, rcSpan* span)
{
	if (span == NULL)
	{
		return;
	}
	// Add the span to the front of the free list.
	span->next = heightfield.freelist;
	heightfield.freelist = span;
}

/// Adds a span to the heightfield.  If the new span overlaps existing spans,
/// it will merge the new span with the existing ones.
///
/// @param[in]	heightfield					Heightfield to add spans to
/// @param[in]	x					The new span's column cell x index
/// @param[in]	z					The new span's column cell z index
/// @param[in]	min					The new span's minimum cell index
/// @param[in]	max					The new span's maximum cell index
/// @param[in]	areaID				The new span's area type ID
/// @param[in]	flagMergeThreshold	How close two spans maximum extents need to be to merge area type IDs
static bool addSpan(rcHeightfield& heightfield,
                    const int x, const int z,
                    const unsigned short min, const unsigned short max,
                    const unsigned char areaID, const int flagMergeThreshold)
{
	// Create the new span.
	rcSpan* newSpan = allocSpan(heightfield);
	if (newSpan == NULL)
	{
		return false;
	}
	newSpan->smin = min;
	newSpan->smax = max;
	newSpan->area = areaID;
	newSpan->next = NULL;
	
	const int columnIndex = x + z * heightfield.width;
	rcSpan* previousSpan = NULL;
	rcSpan* currentSpan = heightfield.spans[columnIndex];
	
	// Insert the new span, possibly merging it with existing spans.
	while (currentSpan != NULL)
	{
		if (currentSpan->smin > newSpan->smax)
		{
			// Current span is completely after the new span, break.
			break;
		}
		
		if (currentSpan->smax < newSpan->smin)
		{
			// Current span is completely before the new span.  Keep going.
			previousSpan = currentSpan;
			currentSpan = currentSpan->next;
		}
		else
		{
			// The new span overlaps with an existing span.  Merge them.
			if (currentSpan->smin < newSpan->smin)
			{
				newSpan->smin = currentSpan->smin;
			}
			if (currentSpan->smax > newSpan->smax)
			{
				newSpan->smax = currentSpan->smax;
			}
			
			// Merge flags.
			if (rcAbs((int)newSpan->smax - (int)currentSpan->smax) <= flagMergeThreshold)
			{
				// Higher area ID numbers indicate higher resolution priority.
				newSpan->area = rcMax(newSpan->area, currentSpan->area);
			}
			
			// Remove the current span since it's now merged with newSpan.
			// Keep going because there might be other overlapping spans that also need to be merged.
			rcSpan* next = currentSpan->next;
			freeSpan(heightfield, currentSpan);
			if (previousSpan)
			{
				previousSpan->next = next;
			}
			else
			{
				heightfield.spans[columnIndex] = next;
			}
			currentSpan = next;
		}
	}
	
	// Insert new span after prev
	if (previousSpan != NULL)
	{
		newSpan->next = previousSpan->next;
		previousSpan->next = newSpan;
	}
	else
	{
		// This span should go before the others in the list
		newSpan->next = heightfield.spans[columnIndex];
		heightfield.spans[columnIndex] = newSpan;
	}

	return true;
}

bool rcAddSpan(rcContext* context, rcHeightfield& heightfield,
               const int x, const int z,
               const unsigned short spanMin, const unsigned short spanMax,
               const unsigned char areaID, const int flagMergeThreshold)
{
	rcAssert(context);

	if (!addSpan(heightfield, x, z, spanMin, spanMax, areaID, flagMergeThreshold))
	{
		context->log(RC_LOG_ERROR, "rcAddSpan: Out of memory.");
		return false;
	}

	return true;
}

static void includeRowX(const float x, const int count, float& minX, float& maxX)
{
	if (count == 0)
	{
		minX = x;
		maxX = x;
	}
	else
	{
		if (minX > x)
		{
			minX = x;
		}
		if (maxX < x)
		{
			maxX = x;
		}
	}
}

static void dividePolyRow(const float* inVerts, int inVertsCount,
                          float* outRow, int* outRowCount,
                          float* outRemainder, int* outRemainderCount,
                          float axisOffset, float& minX, float& maxX)
{
	rcAssert(inVertsCount <= 12);
	if (inVertsCount == 0)
	{
		*outRowCount = 0;
		*outRemainderCount = 0;
		return;
	}

	int rowVert = 0;
	int remainderVert = 0;
	float inVertBDelta = axisOffset - inVerts[(inVertsCount - 1) * 3 + 2];
	for (int inVertA = 0, inVertB = inVertsCount - 1; inVertA < inVertsCount; inVertB = inVertA, ++inVertA)
	{
		const float inVertADelta = axisOffset - inVerts[inVertA * 3 + 2];
		// If the two vertices are on the same side of the separating axis
		bool sameSide = (inVertADelta >= 0) == (inVertBDelta >= 0);

		if (!sameSide)
		{
			float s = inVertBDelta / (inVertBDelta - inVertADelta);
			outRow[rowVert * 2 + 0] = inVerts[inVertB * 3 + 0] + (inVerts[inVertA * 3 + 0] - inVerts[inVertB * 3 + 0]) * s;
			outRow[rowVert * 2 + 1] = inVerts[inVertB * 3 + 1] + (inVerts[inVertA * 3 + 1] - inVerts[inVertB * 3 + 1]) * s;
			outRemainder[remainderVert * 3 + 0] = outRow[rowVert * 2 + 0];
			outRemainder[remainderVert * 3 + 1] = outRow[rowVert * 2 + 1];
			outRemainder[remainderVert * 3 + 2] = inVerts[inVertB * 3 + 2] + (inVerts[inVertA * 3 + 2] - inVerts[inVertB * 3 + 2]) * s;
			includeRowX(outRow[rowVert * 2], rowVert, minX, maxX);
			rowVert++;
			remainderVert++;
			
			// add the inVertA point to the right polygon. Do NOT add points that are on the dividing line
			// since these were already added above
			if (inVertADelta > 0)
			{
				outRow[rowVert * 2 + 0] = inVerts[inVertA * 3 + 0];
				outRow[rowVert * 2 + 1] = inVerts[inVertA * 3 + 1];
				includeRowX(outRow[rowVert * 2], rowVert, minX, maxX);
				rowVert++;
			}
			else if (inVertADelta < 0)
			{
				rcVcopy(&outRemainder[remainderVert * 3], &inVerts[inVertA * 3]);
				remainderVert++;
			}
		}
		else
		{
			// add the inVertA point to the right polygon. Addition is done even for points on the dividing line
			if (inVertADelta >= 0)
			{
				outRow[rowVert * 2 + 0] = inVerts[inVertA * 3 + 0];
				outRow[rowVert * 2 + 1] = inVerts[inVertA * 3 + 1];
				includeRowX(outRow[rowVert * 2], rowVert, minX, maxX);
				rowVert++;
				if (inVertADelta != 0)
				{
					inVertBDelta = inVertADelta;
					continue;
				}
			}
			rcVcopy(&outRemainder[remainderVert * 3], &inVerts[inVertA * 3]);
			remainderVert++;
		}
		inVertBDelta = inVertADelta;
	}

	*outRowCount = rowVert;
	*outRemainderCount = remainderVert;
}

static void includeSpanHeight(const float height, int& count, float& spanMin, float& spanMax)
{
	if (count == 0)
	{
		spanMin = height;
		spanMax = height;
	}
	else
	{
		spanMin = rcMin(spanMin, height);
		spanMax = rcMax(spanMax, height);
	}
	++count;
}

// Preserve clip order while reducing the consumed side directly to its Y bounds.
static void dividePolyCell(const float* inVerts, const int inVertsCount,
	int* outVertsCount, float& spanMin, float& spanMax,
	float* outRemainder, int* outRemainderCount, const float axisOffset)
{
	rcAssert(inVertsCount <= 12);
	if (inVertsCount == 0)
	{
		*outVertsCount = 0;
		*outRemainderCount = 0;
		return;
	}

	int cellVert = 0;
	int remainderVert = 0;
	float inVertBDelta = axisOffset - inVerts[(inVertsCount - 1) * 2];
	for (int inVertA = 0, inVertB = inVertsCount - 1;
		inVertA < inVertsCount; inVertB = inVertA, ++inVertA)
	{
		const float inVertADelta = axisOffset - inVerts[inVertA * 2];
		const bool sameSide = (inVertADelta >= 0) == (inVertBDelta >= 0);
		if (!sameSide)
		{
			const float s = inVertBDelta / (inVertBDelta - inVertADelta);
			outRemainder[remainderVert * 2 + 0] = inVerts[inVertB * 2 + 0]
				+ (inVerts[inVertA * 2 + 0] - inVerts[inVertB * 2 + 0]) * s;
			outRemainder[remainderVert * 2 + 1] = inVerts[inVertB * 2 + 1]
				+ (inVerts[inVertA * 2 + 1] - inVerts[inVertB * 2 + 1]) * s;
			includeSpanHeight(outRemainder[remainderVert * 2 + 1], cellVert, spanMin, spanMax);
			++remainderVert;

			if (inVertADelta > 0)
			{
				includeSpanHeight(inVerts[inVertA * 2 + 1], cellVert, spanMin, spanMax);
			}
			else if (inVertADelta < 0)
			{
				outRemainder[remainderVert * 2 + 0] = inVerts[inVertA * 2 + 0];
				outRemainder[remainderVert * 2 + 1] = inVerts[inVertA * 2 + 1];
				++remainderVert;
			}
		}
		else
		{
			if (inVertADelta >= 0)
			{
				includeSpanHeight(inVerts[inVertA * 2 + 1], cellVert, spanMin, spanMax);
				if (inVertADelta != 0)
				{
					inVertBDelta = inVertADelta;
					continue;
				}
			}
			outRemainder[remainderVert * 2 + 0] = inVerts[inVertA * 2 + 0];
			outRemainder[remainderVert * 2 + 1] = inVerts[inVertA * 2 + 1];
			++remainderVert;
		}
		inVertBDelta = inVertADelta;
	}

	*outVertsCount = cellVert;
	*outRemainderCount = remainderVert;
}

/// Adds the span of a triangle's part over one cell, from its lowest to its highest, on the voxels it touches.
static bool addRasterizedCellSpan(rcHeightfield& heightfield, const int x, const int z,
	float spanMin, float spanMax, const float heightfieldMin, const float heightfieldHeight,
	const float inverseCellHeight, const unsigned char areaID, const int flagMergeThreshold)
{
	spanMin -= heightfieldMin;
	spanMax -= heightfieldMin;

	if (spanMax < 0.0f || spanMin > heightfieldHeight)
	{
		return true;
	}

	spanMin = rcMax(spanMin, 0.0f);
	spanMax = rcMin(spanMax, heightfieldHeight);
	const float spanMinCell = spanMin * inverseCellHeight;
	const float spanMaxCell = spanMax * inverseCellHeight;
	const int spanMinCellFloor = (int)spanMinCell;
	const int spanMaxCellFloor = (int)spanMaxCell;
	const unsigned short spanMinCellIndex
		= (unsigned short)rcClamp(spanMinCellFloor, 0, RC_SPAN_MAX_HEIGHT);
	if (spanMinCellIndex == RC_SPAN_MAX_HEIGHT)
	{
		// No voxel is left above it: its upper limit would not fit its bits.
		return true;
	}
	const unsigned short spanMaxCellIndex = (unsigned short)rcClamp(
		spanMaxCellFloor + ((float)spanMaxCellFloor < spanMaxCell), (int)spanMinCellIndex + 1,
		RC_SPAN_MAX_HEIGHT);

	return addSpan(heightfield, x, z, spanMinCellIndex, spanMaxCellIndex, areaID, flagMergeThreshold);
}

///	Rasterize a single triangle to the heightfield.
///
///	This code is extremely hot, so much care should be given to maintaining maximum perf here.
/// 
/// @param[in] 	v0					Triangle vertex 0
/// @param[in] 	v1					Triangle vertex 1
/// @param[in] 	v2					Triangle vertex 2
/// @param[in] 	areaID				The area ID to assign to the rasterized spans
/// @param[in] 	heightfield			Heightfield to rasterize into
/// @param[in] 	heightfieldBBMin	The min extents of the heightfield bounding box
/// @param[in] 	heightfieldBBMax	The max extents of the heightfield bounding box
/// @param[in] 	cellSize			The x and z axis size of a voxel in the heightfield
/// @param[in] 	inverseCellSize		1 / cellSize
/// @param[in] 	inverseCellHeight	1 / cellHeight
/// @param[in] 	flagMergeThreshold	The threshold in which area flags will be merged 
/// @returns true if the operation completes successfully.  false if there was an error adding spans to the heightfield.
static bool rasterizeTri(const float* v0, const float* v1, const float* v2,
                         const unsigned char areaID, rcHeightfield& heightfield,
                         const float* heightfieldBBMin, const float* heightfieldBBMax,
                         const float cellSize, const float inverseCellSize, const float inverseCellHeight,
                         const int flagMergeThreshold)
{
	// Calculate the bounding box of the triangle.
	float triBBMin[3];
	rcVcopy(triBBMin, v0);
	rcVmin(triBBMin, v1);
	rcVmin(triBBMin, v2);

	float triBBMax[3];
	rcVcopy(triBBMax, v0);
	rcVmax(triBBMax, v1);
	rcVmax(triBBMax, v2);

	// If the triangle does not touch the bounding box of the heightfield, skip the triangle.
	if (!overlapBounds(triBBMin, triBBMax, heightfieldBBMin, heightfieldBBMax))
	{
		return true;
	}

	const int w = heightfield.width;
	const int h = heightfield.height;
	const float by = heightfieldBBMax[1] - heightfieldBBMin[1];

	// Calculate the footprint of the triangle on the grid's z-axis
	int z0 = (int)((triBBMin[2] - heightfieldBBMin[2]) * inverseCellSize);
	int z1 = (int)((triBBMax[2] - heightfieldBBMin[2]) * inverseCellSize);

	// use -1 rather than 0 to cut the polygon properly at the start of the tile
	z0 = rcClamp(z0, -1, h - 1);
	z1 = rcClamp(z1, 0, h - 1);

	const int triangleX0 = (int)((triBBMin[0] - heightfieldBBMin[0]) * inverseCellSize);
	const int triangleX1 = (int)((triBBMax[0] - heightfieldBBMin[0]) * inverseCellSize);
	if (z0 == z1 && z0 >= 0 && triangleX0 == triangleX1 && triangleX0 >= 0 && triangleX0 < w)
	{
		const float cellX = heightfieldBBMin[0] + (float)triangleX0 * cellSize;
		const float cellZ = heightfieldBBMin[2] + (float)z0 * cellSize;
		if (triBBMin[0] >= cellX && triBBMax[0] <= cellX + cellSize
			&& triBBMin[2] >= cellZ && triBBMax[2] <= cellZ + cellSize)
		{
			return addRasterizedCellSpan(heightfield, triangleX0, z0, triBBMin[1], triBBMax[1],
				heightfieldBBMin[1], by, inverseCellHeight, areaID, flagMergeThreshold);
		}
	}

	// Clip the triangle into all grid cells it touches.
	float rowBuf[7 * 2 * 2];
	float zBuf[7 * 3 * 2];
	float* in = zBuf;
	float* zRemainder = zBuf + 7 * 3;

	rcVcopy(&in[0], v0);
	rcVcopy(&in[1 * 3], v1);
	rcVcopy(&in[2 * 3], v2);
	int nvRow;
	int nvIn = 3;

	for (int z = z0; z <= z1; ++z)
	{
		float* inRow = rowBuf;
		float* cellRemainder = rowBuf + 7 * 2;
		// Clip polygon to row. Store the remaining polygon as well
		const float cellZ = heightfieldBBMin[2] + (float)z * cellSize;
		float minX = 0.0f;
		float maxX = 0.0f;
		if (z == z1 && triBBMax[2] <= cellZ + cellSize)
		{
			nvRow = nvIn;
			for (int vert = 0; vert < nvRow; ++vert)
			{
				inRow[vert * 2 + 0] = in[vert * 3 + 0];
				inRow[vert * 2 + 1] = in[vert * 3 + 1];
				includeRowX(inRow[vert * 2], vert, minX, maxX);
			}
		}
		else
		{
			dividePolyRow(in, nvIn, inRow, &nvRow, zRemainder, &nvIn, cellZ + cellSize, minX, maxX);
			rcSwap(in, zRemainder);
		}
		
		if (nvRow < 3)
		{
			continue;
		}
		if (z < 0)
		{
			continue;
		}
		
		int x0 = (int)((minX - heightfieldBBMin[0]) * inverseCellSize);
		int x1 = (int)((maxX - heightfieldBBMin[0]) * inverseCellSize);
		if (x1 < 0 || x0 >= w)
		{
			continue;
		}
		x0 = rcClamp(x0, -1, w - 1);
		x1 = rcClamp(x1, 0, w - 1);

		int nv;
		int nv2 = nvRow;

		for (int x = x0; x <= x1; ++x)
		{
			// Clip polygon to column. store the remaining polygon as well
			const float cx = heightfieldBBMin[0] + (float)x * cellSize;
			float spanMin = 0.0f;
			float spanMax = 0.0f;
			if (x == x1 && maxX <= cx + cellSize)
			{
				nv = nv2;
				if (nv >= 3)
				{
					spanMin = inRow[1];
					spanMax = inRow[1];
					for (int vert = 1; vert < nv; ++vert)
					{
						spanMin = rcMin(spanMin, inRow[vert * 2 + 1]);
						spanMax = rcMax(spanMax, inRow[vert * 2 + 1]);
					}
				}
			}
			else
			{
				dividePolyCell(inRow, nv2, &nv, spanMin, spanMax, cellRemainder, &nv2, cx + cellSize);
				rcSwap(inRow, cellRemainder);
			}
			
			if (nv < 3)
			{
				continue;
			}
			if (x < 0)
			{
				continue;
			}
			
			if (!addRasterizedCellSpan(heightfield, x, z, spanMin, spanMax, heightfieldBBMin[1], by,
				inverseCellHeight, areaID, flagMergeThreshold))
			{
				return false;
			}
		}
	}

	return true;
}

bool rcRasterizeTriangle(rcContext* context,
                         const float* v0, const float* v1, const float* v2,
                         const unsigned char areaID, rcHeightfield& heightfield, const int flagMergeThreshold)
{
	rcAssert(context != NULL);

	rcScopedTimer timer(context, RC_TIMER_RASTERIZE_TRIANGLES);

	// Rasterize the single triangle.
	const float inverseCellSize = 1.0f / heightfield.cs;
	const float inverseCellHeight = 1.0f / heightfield.ch;
	if (!rasterizeTri(v0, v1, v2, areaID, heightfield, heightfield.bmin, heightfield.bmax, heightfield.cs, inverseCellSize, inverseCellHeight, flagMergeThreshold))
	{
		context->log(RC_LOG_ERROR, "rcRasterizeTriangle: Out of memory.");
		return false;
	}

	return true;
}

bool rcRasterizeTriangles(rcContext* context,
                          const float* verts, const int /*nv*/,
                          const int* tris, const unsigned char* triAreaIDs, const int numTris,
                          rcHeightfield& heightfield, const int flagMergeThreshold)
{
	rcAssert(context != NULL);

	rcScopedTimer timer(context, RC_TIMER_RASTERIZE_TRIANGLES);
	
	// Rasterize the triangles.
	const float inverseCellSize = 1.0f / heightfield.cs;
	const float inverseCellHeight = 1.0f / heightfield.ch;
	for (int triIndex = 0; triIndex < numTris; ++triIndex)
	{
		const float* v0 = &verts[tris[triIndex * 3 + 0] * 3];
		const float* v1 = &verts[tris[triIndex * 3 + 1] * 3];
		const float* v2 = &verts[tris[triIndex * 3 + 2] * 3];
		if (!rasterizeTri(v0, v1, v2, triAreaIDs[triIndex], heightfield, heightfield.bmin, heightfield.bmax, heightfield.cs, inverseCellSize, inverseCellHeight, flagMergeThreshold))
		{
			context->log(RC_LOG_ERROR, "rcRasterizeTriangles: Out of memory.");
			return false;
		}
	}

	return true;
}

bool rcRasterizeTriangles(rcContext* context,
                          const float* verts, const int /*nv*/,
                          const unsigned short* tris, const unsigned char* triAreaIDs, const int numTris,
                          rcHeightfield& heightfield, const int flagMergeThreshold)
{
	rcAssert(context != NULL);

	rcScopedTimer timer(context, RC_TIMER_RASTERIZE_TRIANGLES);

	// Rasterize the triangles.
	const float inverseCellSize = 1.0f / heightfield.cs;
	const float inverseCellHeight = 1.0f / heightfield.ch;
	for (int triIndex = 0; triIndex < numTris; ++triIndex)
	{
		const float* v0 = &verts[tris[triIndex * 3 + 0] * 3];
		const float* v1 = &verts[tris[triIndex * 3 + 1] * 3];
		const float* v2 = &verts[tris[triIndex * 3 + 2] * 3];
		if (!rasterizeTri(v0, v1, v2, triAreaIDs[triIndex], heightfield, heightfield.bmin, heightfield.bmax, heightfield.cs, inverseCellSize, inverseCellHeight, flagMergeThreshold))
		{
			context->log(RC_LOG_ERROR, "rcRasterizeTriangles: Out of memory.");
			return false;
		}
	}

	return true;
}

bool rcRasterizeTriangles(rcContext* context,
                          const float* verts, const unsigned char* triAreaIDs, const int numTris,
                          rcHeightfield& heightfield, const int flagMergeThreshold)
{
	rcAssert(context != NULL);

	rcScopedTimer timer(context, RC_TIMER_RASTERIZE_TRIANGLES);
	
	// Rasterize the triangles.
	const float inverseCellSize = 1.0f / heightfield.cs;
	const float inverseCellHeight = 1.0f / heightfield.ch;
	for (int triIndex = 0; triIndex < numTris; ++triIndex)
	{
		const float* v0 = &verts[(triIndex * 3 + 0) * 3];
		const float* v1 = &verts[(triIndex * 3 + 1) * 3];
		const float* v2 = &verts[(triIndex * 3 + 2) * 3];
		if (!rasterizeTri(v0, v1, v2, triAreaIDs[triIndex], heightfield, heightfield.bmin, heightfield.bmax, heightfield.cs, inverseCellSize, inverseCellHeight, flagMergeThreshold))
		{
			context->log(RC_LOG_ERROR, "rcRasterizeTriangles: Out of memory.");
			return false;
		}
	}

	return true;
}
