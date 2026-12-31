// rgbcx.cpp - see license at end of rgbcx.h
#include <rgbcx/rgbcx.h>
#include <string.h>
#include <math.h>
#include <nmmintrin.h>

namespace rgbcx
{
	// How many orderings a search tries, of four-color blocks and of three-color ones: rgbcx's level 10.
	const uint32_t TOTAL_ORDERINGS4 = 20;
	const uint32_t TOTAL_ORDERINGS3 = 8;

	const uint32_t NUM_UNIQUE_TOTAL_ORDERINGS4 = 969;

	// All total orderings for 16 pixels 2-bit selectors.
	// BC1 selector order 0, 2, 3, 1 (i.e. the selectors are reordered into linear order).
	static const uint8_t g_unique_total_orders4[NUM_UNIQUE_TOTAL_ORDERINGS4][4] =
	{
		{0,8,2,6},{4,3,9,0},{4,8,1,3},{12,0,3,1},{11,3,2,0},{6,4,6,0},{7,5,0,4},{6,0,8,2},{1,0,0,15},{3,0,8,5},{1,1,13,1},{13,1,2,0},{0,14,1,1},{0,15,1,0},{0,13,0,3},{16,0,0,0},{4,3,4,5},{8,6,0,2},{0,10,0,6},{10,0,4,2},{7,2,1,6},{4,7,5,0},{1,4,7,4},{0,14,2,0},{2,7,2,5},{9,0,5,2},{9,2,2,3},{10,0,5,1},{2,3,7,4},{4,9,0,3},{1,5,0,10},{1,1,6,8},
		{6,6,4,0},{11,5,0,0},{11,2,0,3},{4,0,10,2},{2,3,10,1},{1,13,1,1},{0,14,0,2},{2,3,3,8},{12,3,1,0},{14,0,0,2},{9,1,3,3},{6,4,0,6},{1,1,5,9},{5,9,0,2},{2,10,1,3},{12,0,0,4},{4,6,6,0},{0,6,4,6},{3,7,4,2},{0,13,3,0},{3,10,0,3},{10,2,1,3},{1,12,1,2},{2,0,13,1},{11,0,5,0},{12,1,3,0},{6,4,5,1},{10,4,2,0},{3,6,1,6},{7,3,6,0},{10,4,0,2},{10,0,2,4},
		{0,5,9,2},{0,9,3,4},{6,4,2,4},{3,4,7,2},{3,3,5,5},{4,2,9,1},{6,2,8,0},{3,5,3,5},{4,10,1,1},{10,1,3,2},{5,7,0,4},{5,3,7,1},{6,8,1,1},{8,8,0,0},{11,1,0,4},{14,1,0,1},{9,3,2,2},{8,2,1,5},{0,0,2,14},{3,3,9,1},{10,1,5,0},{8,3,1,4},{1,5,8,2},{6,1,9,0},{3,2,1,10},{3,11,1,1},{7,6,3,0},{9,0,3,4},{5,2,5,4},{0,2,3,11},{15,0,0,1},{0,6,6,4},
		{3,4,9,0},{4,7,0,5},{0,4,4,8},{0,13,2,1},{2,4,1,9},{3,2,5,6},{10,6,0,0},{3,5,6,2},{8,0,4,4},{1,3,6,6},{7,7,0,2},{6,1,4,5},{0,11,1,4},{2,2,8,4},{0,1,2,13},{15,0,1,0},{7,2,6,1},{8,1,7,0},{1,8,4,3},{2,13,1,0},{1,0,7,8},{14,2,0,0},{1,8,1,6},{9,3,3,1},{0,0,7,9},{4,4,1,7},{9,0,6,1},{10,2,4,0},{1,7,3,5},{0,3,8,5},{5,2,4,5},{1,2,5,8},
		{0,8,7,1},{10,3,2,1},{12,0,4,0},{2,1,4,9},{5,2,2,7},{1,9,3,3},{15,1,0,0},{6,3,4,3},{9,5,0,2},{1,6,9,0},{6,6,0,4},{13,2,1,0},{5,1,8,2},{0,5,11,0},{7,1,0,8},{1,2,12,1},{0,3,3,10},{7,4,2,3},{5,1,4,6},{7,0,3,6},{3,12,0,1},{3,4,5,4},{1,10,0,5},{7,4,3,2},{10,5,0,1},{13,3,0,0},{2,5,4,5},{3,10,1,2},{5,1,2,8},{14,0,1,1},{1,5,4,6},{1,4,5,6},
		{2,3,11,0},{11,0,4,1},{11,2,2,1},{5,3,8,0},{1,3,10,2},{0,1,13,2},{3,1,4,8},{4,2,4,6},{1,5,6,4},{2,1,11,2},{1,2,9,4},{4,7,3,2},{6,2,5,3},{7,2,2,5},{8,1,4,3},{3,2,8,3},{12,1,0,3},{7,8,1,0},{7,0,2,7},{5,10,0,1},{0,2,14,0},{2,9,3,2},{7,0,0,9},{11,1,4,0},{10,4,1,1},{2,2,9,3},{5,7,2,2},{1,3,1,11},{13,2,0,1},{4,2,8,2},{2,3,1,10},{4,2,5,5},
		{7,0,7,2},{10,0,0,6},{0,8,5,3},{4,4,0,8},{12,4,0,0},{0,1,14,1},{8,0,1,7},{5,1,5,5},{11,0,3,2},{0,4,1,11},{0,8,8,0},{0,2,5,9},{7,3,2,4},{7,8,0,1},{1,0,3,12},{7,4,5,0},{1,6,7,2},{7,6,1,2},{9,6,1,0},{12,2,0,2},{4,1,6,5},{4,0,1,11},{8,4,4,0},{13,0,1,2},{8,6,2,0},{4,12,0,0},{2,7,5,2},{2,0,5,9},{5,4,5,2},{3,8,5,0},{7,3,3,3},{4,4,8,0},
		{2,1,3,10},{5,0,1,10},{6,4,3,3},{4,9,1,2},{1,4,0,11},{11,3,1,1},{4,0,12,0},{13,0,0,3},{6,1,6,3},{9,0,4,3},{8,0,0,8},{8,4,0,4},{0,12,1,3},{0,4,10,2},{3,4,8,1},{1,3,8,4},{9,2,5,0},{5,7,4,0},{1,0,11,4},{4,10,0,2},{1,3,12,0},{6,9,0,1},{5,0,9,2},{5,9,2,0},{13,1,0,2},{9,3,4,0},{9,4,0,3},{3,1,12,0},{2,4,3,7},{1,2,13,0},{2,2,4,8},{6,8,0,2},
		{9,2,1,4},{9,5,1,1},{2,0,4,10},{5,4,0,7},{0,0,6,10},{1,2,0,13},{4,7,2,3},{6,5,5,0},{3,3,1,9},{1,6,1,8},{12,2,1,1},{4,4,5,3},{1,0,6,9},{0,6,10,0},{4,8,3,1},{4,3,2,7},{2,1,7,6},{1,9,1,5},{3,1,3,9},{8,7,1,0},{1,2,3,10},{14,1,1,0},{5,4,4,3},{3,7,0,6},{7,4,1,4},{3,7,5,1},{1,1,0,14},{0,10,3,3},{0,4,3,9},{1,7,7,1},{2,0,10,4},{5,8,0,3},
		{6,7,3,0},{0,8,4,4},{5,7,3,1},{7,9,0,0},{7,6,2,1},{0,4,5,7},{6,3,5,2},{1,2,1,12},{5,2,0,9},{8,5,0,3},{4,6,1,5},{1,1,7,7},{10,5,1,0},{1,2,8,5},{1,8,2,5},{5,1,0,10},{6,9,1,0},{13,0,2,1},{8,3,5,0},{6,3,6,1},{2,11,3,0},{3,7,3,3},{1,5,2,8},{7,5,2,2},{0,6,7,3},{13,1,1,1},{5,3,4,4},{7,2,7,0},{5,8,3,0},{3,13,0,0},{0,7,9,0},{8,0,3,5},
		{1,3,7,5},{4,0,2,10},{12,0,1,3},{1,7,6,2},{3,9,0,4},{7,2,0,7},{0,1,7,8},{2,1,8,5},{0,13,1,2},{0,8,1,7},{5,0,11,0},{5,6,2,3},{0,3,0,13},{2,3,4,7},{5,6,3,2},{4,2,10,0},{3,3,7,3},{7,2,5,2},{1,1,11,3},{12,3,0,1},{5,1,1,9},{1,15,0,0},{9,7,0,0},{9,1,2,4},{0,7,3,6},{3,0,13,0},{3,0,11,2},{0,6,5,5},{8,2,2,4},{6,10,0,0},{4,8,4,0},{0,0,3,13},
		{0,4,12,0},{7,1,6,2},{3,5,0,8},{8,0,6,2},{6,2,3,5},{2,10,0,4},{4,11,0,1},{6,1,5,4},{5,1,3,7},{0,11,3,2},{4,6,0,6},{2,6,0,8},{3,1,7,5},{2,14,0,0},{2,9,2,3},{0,3,4,9},{11,0,1,4},{13,0,3,0},{8,3,0,5},{0,5,3,8},{5,11,0,0},{0,1,4,11},{2,1,9,4},{3,4,4,5},{7,1,2,6},{12,2,2,0},{9,4,1,2},{6,0,2,8},{4,6,2,4},{11,2,3,0},{3,2,2,9},{10,3,1,2},
		{1,1,2,12},{0,5,2,9},{0,1,11,4},{6,2,4,4},{2,8,2,4},{0,9,4,3},{11,0,2,3},{0,2,11,3},{6,0,7,3},{0,3,6,7},{4,5,5,2},{1,2,6,7},{7,5,1,3},{9,0,2,5},{2,6,4,4},{4,1,9,2},{4,8,2,2},{1,12,3,0},{0,9,6,1},{0,10,6,0},{3,1,5,7},{2,13,0,1},{2,2,1,11},{3,6,0,7},{5,6,5,0},{5,5,4,2},{4,0,3,9},{3,4,1,8},{0,11,2,3},{2,12,1,1},{7,1,3,5},{7,0,9,0},
		{8,0,8,0},{1,0,2,13},{3,3,10,0},{2,4,4,6},{2,3,8,3},{1,10,5,0},{7,3,0,6},{2,9,0,5},{1,4,6,5},{6,6,3,1},{5,6,0,5},{6,3,0,7},{3,10,2,1},{2,5,5,4},{3,8,4,1},{1,14,0,1},{10,3,3,0},{3,5,7,1},{1,1,3,11},{2,4,0,10},{9,3,1,3},{5,10,1,0},{3,0,6,7},{3,1,9,3},{11,2,1,2},{5,3,3,5},{0,5,1,10},{4,1,11,0},{10,2,0,4},{7,6,0,3},{2,7,0,7},{4,2,2,8},
		{6,1,7,2},{4,9,2,1},{0,0,8,8},{3,7,2,4},{9,6,0,1},{0,12,4,0},{6,7,1,2},{0,7,2,7},{1,0,10,5},{0,0,14,2},{2,7,3,4},{5,0,0,11},{7,7,1,1},{6,2,7,1},{4,5,3,4},{3,5,1,7},{5,9,1,1},{6,2,1,7},{3,2,0,11},{0,11,0,5},{3,11,2,0},{10,1,4,1},{7,0,4,5},{11,4,0,1},{10,3,0,3},{0,2,4,10},{0,15,0,1},{0,11,5,0},{6,7,2,1},{1,12,2,1},{4,1,3,8},{1,0,13,2},
		{1,8,5,2},{7,0,1,8},{3,12,1,0},{9,2,4,1},{1,7,4,4},{11,4,1,0},{4,3,8,1},{2,8,4,2},{1,11,3,1},{1,1,4,10},{4,10,2,0},{8,2,5,1},{1,0,9,6},{5,3,2,6},{0,9,7,0},{10,2,2,2},{5,8,1,2},{8,7,0,1},{0,3,12,1},{1,0,1,14},{4,8,0,4},{3,8,0,5},{4,6,5,1},{0,9,5,2},{10,2,3,1},{2,3,9,2},{1,0,12,3},{11,3,0,2},{4,5,2,5},{0,2,12,2},{9,1,0,6},{9,2,0,5},
		{1,2,7,6},{4,7,4,1},{0,12,2,2},{0,0,0,16},{2,8,3,3},{3,6,2,5},{0,6,3,7},{7,5,4,0},{3,3,3,7},{3,3,0,10},{5,0,6,5},{0,0,10,6},{8,5,3,0},{8,1,5,2},{6,0,9,1},{11,1,2,2},{2,11,2,1},{9,5,2,0},{3,0,4,9},{2,2,12,0},{2,6,6,2},{2,1,13,0},{6,0,5,5},{2,0,14,0},{2,11,1,2},{4,4,7,1},{2,0,11,3},{3,1,1,11},{2,9,4,1},{3,7,6,0},{14,0,2,0},{1,10,4,1},
		{8,0,7,1},{3,6,5,2},{0,3,11,2},{2,5,6,3},{11,1,3,1},{6,5,3,2},{3,8,1,4},{0,2,7,7},{2,10,2,2},{1,6,2,7},{11,0,0,5},{12,1,1,2},{12,1,2,1},{0,7,1,8},{0,3,9,4},{0,2,1,13},{7,1,4,4},{10,1,0,5},{4,0,8,4},{5,2,7,2},{0,2,0,14},{4,3,7,2},{2,7,1,6},{1,2,2,11},{6,3,3,4},{1,14,1,0},{2,4,6,4},{5,3,6,2},{5,3,5,3},{8,4,1,3},{1,3,0,12},{3,5,2,6},
		{1,8,7,0},{0,7,4,5},{2,1,6,7},{4,11,1,0},{7,2,4,3},{6,1,3,6},{4,5,4,3},{2,11,0,3},{1,5,7,3},{12,0,2,2},{5,0,4,7},{1,13,0,2},{7,7,2,0},{4,1,7,4},{4,5,0,7},{5,0,5,6},{6,5,4,1},{2,4,2,8},{1,10,1,4},{6,3,1,6},{3,3,8,2},{0,7,7,2},{4,4,2,6},{1,1,8,6},{1,12,0,3},{2,1,12,1},{1,9,2,4},{1,11,0,4},{2,5,2,7},{10,0,3,3},{4,6,3,3},{3,7,1,5},
		{1,9,0,6},{7,1,7,1},{1,6,5,4},{9,2,3,2},{6,2,2,6},{2,2,2,10},{8,3,3,2},{0,1,8,7},{2,0,8,6},{0,3,1,12},{9,4,2,1},{9,4,3,0},{6,2,6,2},{1,8,0,7},{5,1,10,0},{0,5,5,6},{8,2,4,2},{2,3,2,9},{6,0,3,7},{2,2,6,6},{2,6,2,6},{1,13,2,0},{9,3,0,4},{7,3,5,1},{6,5,2,3},{5,2,6,3},{2,0,12,2},{5,7,1,3},{8,1,3,4},{3,1,10,2},{1,0,15,0},{0,8,0,8},
		{5,0,7,4},{4,4,6,2},{0,1,0,15},{10,0,1,5},{7,3,4,2},{4,9,3,0},{2,5,7,2},{3,4,2,7},{8,3,2,3},{5,1,6,4},{0,10,2,4},{6,6,1,3},{6,0,0,10},{4,4,3,5},{1,3,9,3},{7,5,3,1},{3,0,7,6},{1,8,6,1},{4,3,0,9},{3,11,0,2},{6,0,6,4},{0,1,3,12},{0,4,2,10},{5,5,6,0},{4,1,4,7},{8,1,6,1},{5,6,4,1},{8,4,2,2},{4,3,1,8},{3,0,2,11},{1,11,4,0},{0,8,3,5},
		{5,1,7,3},{7,0,8,1},{4,3,5,4},{4,6,4,2},{3,2,4,7},{1,6,3,6},{0,7,8,1},{3,0,1,12},{9,1,4,2},{7,4,0,5},{1,7,0,8},{5,4,1,6},{9,1,5,1},{1,1,9,5},{4,1,1,10},{5,3,0,8},{2,2,5,7},{4,0,0,12},{9,0,7,0},{3,4,0,9},{0,2,6,8},{8,2,0,6},{3,2,6,5},{4,2,6,4},{3,6,4,3},{2,8,6,0},{5,0,3,8},{0,4,0,12},{0,16,0,0},{0,9,2,5},{4,0,11,1},{1,6,4,5},
		{0,1,6,9},{3,4,6,3},{3,0,10,3},{7,0,6,3},{1,4,9,2},{1,5,3,7},{8,5,2,1},{0,12,0,4},{7,2,3,4},{0,5,6,5},{11,1,1,3},{6,5,0,5},{2,1,5,8},{1,4,11,0},{9,1,1,5},{0,0,13,3},{5,8,2,1},{2,12,0,2},{3,3,6,4},{4,1,10,1},{4,0,5,7},{8,1,0,7},{5,1,9,1},{4,3,3,6},{0,2,2,12},{6,3,2,5},{0,0,12,4},{1,5,1,9},{2,6,5,3},{3,6,3,4},{2,12,2,0},{1,6,8,1},
		{10,1,1,4},{1,3,4,8},{7,4,4,1},{1,11,1,3},{1,2,10,3},{3,9,3,1},{8,5,1,2},{2,10,4,0},{4,2,0,10},{2,7,6,1},{8,2,3,3},{1,5,5,5},{3,1,0,12},{3,10,3,0},{8,0,5,3},{0,6,8,2},{0,3,13,0},{0,0,16,0},{1,9,4,2},{4,1,8,3},{1,6,6,3},{0,10,5,1},{0,1,12,3},{4,0,6,6},{3,8,3,2},{0,5,4,7},{1,0,14,1},{0,4,6,6},{3,9,1,3},{3,5,8,0},{3,6,6,1},{5,4,7,0},
		{3,0,12,1},{8,6,1,1},{2,9,5,0},{6,1,1,8},{4,1,2,9},{3,9,4,0},{5,2,9,0},{0,12,3,1},{1,4,10,1},{4,0,7,5},{3,1,2,10},{5,4,2,5},{5,5,5,1},{4,2,3,7},{1,7,5,3},{2,8,0,6},{8,1,2,5},{3,8,2,3},{6,1,2,7},{3,9,2,2},{9,0,0,7},{0,8,6,2},{8,4,3,1},{0,2,8,6},{6,5,1,4},{2,3,5,6},{2,10,3,1},{0,7,0,9},{4,2,7,3},{2,4,8,2},{7,1,1,7},{2,4,7,3},
		{2,4,10,0},{0,1,10,5},{4,7,1,4},{0,10,4,2},{9,0,1,6},{1,9,6,0},{3,3,4,6},{4,5,7,0},{5,5,2,4},{2,8,1,5},{2,3,6,5},{0,1,1,14},{3,2,3,8},{10,1,2,3},{9,1,6,0},{3,4,3,6},{2,2,0,12},{0,0,9,7},{4,0,9,3},{7,0,5,4},{4,5,6,1},{2,5,1,8},{2,5,9,0},{3,5,4,4},{1,3,11,1},{7,1,5,3},{3,2,7,4},{1,4,2,9},{1,11,2,2},{2,2,3,9},{5,0,10,1},{3,2,11,0},
		{1,10,3,2},{8,3,4,1},{3,6,7,0},{0,7,5,4},{1,3,3,9},{2,2,10,2},{1,9,5,1},{0,5,0,11},{3,0,3,10},{0,4,8,4},{2,7,7,0},{2,0,2,12},{1,2,11,2},{6,3,7,0},{0,6,2,8},{0,10,1,5},{0,9,0,7},{6,4,4,2},{6,0,1,9},{1,5,10,0},{5,4,6,1},{5,5,3,3},{0,0,4,12},{0,3,2,11},{1,4,1,10},{3,0,9,4},{5,5,0,6},{1,7,8,0},{2,0,3,11},{6,4,1,5},{10,0,6,0},{0,6,0,10},
		{0,4,11,1},{3,1,6,6},{2,5,8,1},{0,2,10,4},{3,1,11,1},{6,6,2,2},{1,1,10,4},{2,1,2,11},{6,1,8,1},{0,2,13,1},{0,7,6,3},{6,8,2,0},{3,0,0,13},{4,4,4,4},{6,2,0,8},{7,3,1,5},{0,11,4,1},{6,7,0,3},{2,6,3,5},{5,2,1,8},{7,1,8,0},{5,5,1,5},{1,8,3,4},{8,2,6,0},{6,0,10,0},{5,6,1,4},{1,4,4,7},{2,7,4,3},{1,4,8,3},{5,4,3,4},{1,10,2,3},{2,9,1,4},
		{2,2,11,1},{2,5,0,9},{0,0,1,15},{0,0,11,5},{0,4,7,5},{0,1,15,0},{2,1,0,13},{0,3,10,3},{8,0,2,6},{3,3,2,8},{3,5,5,3},{1,7,1,7},{1,3,2,10},{4,0,4,8},{2,0,9,5},{1,1,1,13},{2,2,7,5},{2,1,10,3},{4,2,1,9},{4,3,6,3},{1,3,5,7},{2,5,3,6},{1,0,8,7},{5,0,2,9},{2,8,5,1},{1,6,0,9},{0,0,5,11},{0,4,9,3},{2,0,7,7},{1,7,2,6},{2,1,1,12},{2,4,9,1},
		{0,5,7,4},{6,0,4,6},{3,2,10,1},{0,6,1,9},{2,6,1,7},{0,5,8,3},{4,1,0,11},{1,2,4,9},{4,1,5,6},{6,1,0,9},{1,4,3,8},{4,5,1,6},{1,0,5,10},{5,3,1,7},{0,9,1,6},{2,0,1,13},{2,0,6,8},{8,1,1,6},{1,5,9,1},{0,6,9,1},{0,3,5,8},{0,2,9,5},{5,2,8,1},{1,1,14,0},{3,2,9,2},{5,0,8,3},{0,5,10,1},{5,2,3,6},{2,6,7,1},{2,3,0,11},{0,1,9,6},{1,0,4,11},
		{3,0,5,8},{0,0,15,1},{2,4,5,5},{0,3,7,6},{2,0,0,14},{1,1,12,2},{2,6,8,0},{3,1,8,4},{0,1,5,10}
	};

	// All total orderings for 16 pixels [0,2] 2-bit selectors.
	// BC1 selector order: 0, 1, 2
	// Note this is different from g_unique_total_orders4[], which reorders the selectors into linear order.
	const uint32_t NUM_UNIQUE_TOTAL_ORDERINGS3 = 153;
	static const uint8_t g_unique_total_orders3[NUM_UNIQUE_TOTAL_ORDERINGS3][3] =
	{
		{6,0,10},{3,6,7},{3,0,13},{13,3,0},{12,4,0},{9,1,6},{2,13,1},{4,7,5},{7,5,4},{9,6,1},{7,4,5},{8,6,2},{16,0,0},{10,6,0},{2,7,7},
		{0,0,16},{0,3,13},{1,15,0},{0,2,14},{1,4,11},{15,1,0},{1,12,3},{9,2,5},{14,1,1},{8,2,6},{3,3,10},{4,2,10},{14,0,2},{0,14,2},{1,7,8},{6,6,4},
		{11,5,0},{6,4,6},{11,3,2},{4,3,9},{7,1,8},{10,4,2},{12,1,3},{11,0,5},{9,3,4},{1,0,15},{9,0,7},{2,6,8},{12,2,2},{6,2,8},{6,8,2},{15,0,1},
		{4,8,4},{0,4,12},{8,5,3},{5,9,2},{11,2,3},{12,3,1},{6,3,7},{1,1,14},{2,9,5},{1,8,7},{4,10,2},{7,7,2},{13,1,2},{0,15,1},{3,2,11},{7,0,9},
		{4,4,8},{3,8,5},{0,5,11},{13,2,1},{1,10,5},{4,11,1},{3,10,3},{5,10,1},{10,2,4},{0,6,10},{14,2,0},{11,4,1},{3,12,1},{1,13,2},{1,5,10},{5,11,0},
		{12,0,4},{8,1,7},{6,10,0},{3,13,0},{7,2,7},{0,7,9},{5,8,3},{0,12,4},{11,1,4},{13,0,3},{0,16,0},{5,7,4},{10,3,3},{10,0,6},{0,13,3},{4,6,6},
		{2,8,6},{2,5,9},{7,8,1},{2,1,13},{2,0,14},{7,3,6},{5,1,10},{3,11,2},{5,4,7},{8,3,5},{10,5,1},{6,9,1},{1,3,12},{4,5,7},{2,2,12},{4,1,11},
		{0,8,8},{4,12,0},{6,5,5},{8,7,1},{5,5,6},{3,7,6},{7,9,0},{4,9,3},{0,10,6},{8,0,8},{5,3,8},{10,1,5},{6,1,9},{7,6,3},{9,5,2},{0,1,15},
		{9,7,0},{2,14,0},{3,4,9},{8,4,4},{9,4,3},{0,9,7},{1,9,6},{3,9,4},{5,2,9},{2,3,11},{5,6,5},{1,14,1},{6,7,3},{2,4,10},{2,12,2},{8,8,0},
		{2,10,4},{4,0,12},{0,11,5},{2,11,3},{1,11,4},{3,5,8},{5,0,11},{3,1,12},{1,2,13},{1,6,9}
	};

	// For each total ordering, this table indicates which other total orderings are likely to improve quality using a least squares pass. Each array is sorted by usefulness.
	static const uint16_t g_best_total_orderings4[NUM_UNIQUE_TOTAL_ORDERINGS4][TOTAL_ORDERINGS4] =
	{
		#include "rgbcx_table4.h"
	};

	static const uint8_t g_best_total_orderings3[NUM_UNIQUE_TOTAL_ORDERINGS3][TOTAL_ORDERINGS3] =
	{
		{ 12,1,3,5,27,2,4,38 },
		{ 7,64,116,14,94,30,8,42 },
		{ 12,1,0,5,3,7,4,27 },
		{ 16,88,27,18,46,48,126,107 },
		{ 79,48,88,16,27,65,18,38 },
		{ 1,8,41,122,10,22,2,0 },
		{ 2,76,99,28,40,86,93,21 },
		{ 47,7,64,90,1,118,116,85 },
		{ 49,8,10,30,124,11,32,113 },
		{ 9,38,72,125,49,41,84,11 },
		{ 130,8,10,100,104,131,49,32 },
		{ 114,11,58,8,120,49,9,124 },
		{ 60,46,28,27,40,20,0,17 },
		{ 72,92,38,65,84,48,41,79 },
		{ 7,55,1,95,29,56,64,116 },
		{ 27,23,20,5,0,79,38,2 },
		{ 12,0,1,2,7,6,3,5 },
		{ 60,40,99,2,54,12,0,1 },
		{ 12,0,1,2,3,5,6,7 },
		{ 0,1,2,10,5,8,3,25 },
		{ 46,126,18,54,12,16,1,0 },
		{ 76,6,141,86,119,2,138,67 },
		{ 71,5,51,39,22,80,0,43 },
		{ 126,18,46,27,20,16,88,23 },
		{ 22,10,8,5,0,71,35,80 },
		{ 1,34,14,129,53,63,42,26 },
		{ 1,7,34,63,44,25,135,14 },
		{ 12,28,16,60,18,1,6,21 },
		{ 0,2,12,27,5,46,38,40 },
		{ 1,7,14,56,8,0,84,67 },
		{ 30,8,124,139,45,11,58,90 },
		{ 65,38,48,27,16,79,72,18 },
		{ 10,8,30,113,130,100,53,32 },
		{ 51,52,43,33,5,74,16,37 },
		{ 1,7,63,53,108,121,94,44 },
		{ 1,8,10,7,5,0,80,32 },
		{ 74,4,36,48,33,91,39,79 },
		{ 59,43,38,79,23,27,92,51 },
		{ 12,28,1,27,0,16,2,46 },
		{ 22,91,39,33,24,71,5,131 },
		{ 12,0,1,2,5,3,4,8 },
		{ 12,27,1,2,3,0,46,4 },
		{ 1,14,7,55,95,29,8,94 },
		{ 37,79,66,38,16,52,48,59 },
		{ 24,32,83,22,53,1,8,10 },
		{ 97,45,111,58,85,139,0,90 },
		{ 12,28,16,18,1,60,6,14 },
		{ 118,47,64,116,57,85,7,14 },
		{ 12,1,2,0,7,6,28,5 },
		{ 11,8,49,130,10,125,9,124 },
		{ 50,70,47,118,85,57,106,0 },
		{ 43,37,33,87,51,41,66,5 },
		{ 79,48,4,16,27,88,43,33 },
		{ 32,100,10,8,30,104,24,44 },
		{ 0,1,2,5,16,12,6,7 },
		{ 143,67,56,146,1,7,133,55 },
		{ 1,7,67,14,133,111,8,84 },
		{ 68,57,69,112,144,86,102,2 },
		{ 58,97,114,30,124,45,11,139 },
		{ 23,66,18,79,38,20,43,27 },
		{ 0,12,2,27,5,40,46,38 },
		{ 1,14,25,26,0,7,44,34 },
		{ 12,1,2,27,3,4,38,5 },
		{ 7,1,10,32,108,103,94,47 },
		{ 47,134,7,14,55,69,64,95 },
		{ 12,1,2,0,7,6,28,8 },
		{ 59,16,27,18,23,88,79,37 },
		{ 1,21,147,7,119,14,76,132 },
		{ 144,86,112,2,68,102,69,0 },
		{ 102,57,55,69,143,75,146,67 },
		{ 0,70,57,119,50,145,2,86 },
		{ 51,5,43,71,122,87,41,37 },
		{ 12,1,2,0,7,6,28,5 },
		{ 27,18,46,126,23,16,88,79 },
		{ 48,79,4,33,16,74,65,38 },
		{ 86,2,144,93,28,112,141,6 },
		{ 6,138,2,99,86,17,40,93 },
		{ 1,8,0,10,2,29,7,5 },
		{ 149,145,0,86,2,28,93,144 },
		{ 12,28,16,1,48,19,6,60 },
		{ 1,8,5,10,7,24,2,62 },
		{ 0,119,62,86,145,149,28,132 },
		{ 2,93,99,28,40,144,60,0 },
		{ 24,8,10,22,32,35,100,5 },
		{ 12,1,2,0,7,6,28,5 },
		{ 45,47,50,7,85,90,97,1 },
		{ 12,0,2,5,27,38,1,46 },
		{ 37,38,59,92,0,5,23,51 },
		{ 12,28,16,60,1,18,6,21 },
		{ 0,2,5,1,16,6,27,28 },
		{ 85,7,90,30,47,139,45,50 },
		{ 33,36,22,71,51,5,91,39 },
		{ 12,1,27,2,0,16,3,28 },
		{ 0,12,2,27,5,38,46,41 },
		{ 7,47,1,30,137,8,116,94 },
		{ 55,7,1,29,56,143,64,47 },
		{ 14,1,42,8,10,29,108,63 },
		{ 111,120,142,97,58,0,41,45 },
		{ 1,0,14,2,6,5,16,19 },
		{ 12,0,1,5,3,2,4,7 },
		{ 10,8,104,39,24,32,22,83 },
		{ 1,7,0,14,8,34,5,25 },
		{ 75,68,146,141,102,67,2,21 },
		{ 10,32,115,7,8,53,1,108 },
		{ 39,24,10,22,8,130,91,104 },
		{ 38,36,65,105,27,72,31,79 },
		{ 0,106,62,50,45,119,85,81 },
		{ 0,2,5,1,3,25,19,26 },
		{ 7,1,94,8,47,115,10,32 },
		{ 14,0,1,26,19,5,42,2 },
		{ 1,7,14,0,25,6,34,5 },
		{ 12,0,2,1,28,5,6,120 },
		{ 86,144,93,2,28,149,0,60 },
		{ 8,30,10,32,113,49,115,137 },
		{ 120,142,111,41,58,114,97,0 },
		{ 8,113,30,137,7,32,10,90 },
		{ 64,7,14,47,134,55,1,42 },
		{ 62,132,0,119,120,41,111,86 },
		{ 57,68,69,118,134,64,50,47 },
		{ 0,12,2,1,5,28,6,40 },
		{ 12,1,2,27,16,3,38,111 },
		{ 53,103,32,7,1,100,22,63 },
		{ 87,37,41,0,22,38,2,92 },
		{ 1,7,8,10,0,5,35,32 },
		{ 11,58,8,30,124,49,10,113 },
		{ 125,105,9,36,131,49,8,130 },
		{ 12,1,0,2,6,3,7,5 },
		{ 84,41,38,72,92,29,111,5 },
		{ 99,28,40,60,2,93,138,0 },
		{ 1,63,10,32,148,14,103,34 },
		{ 131,100,130,49,10,8,36,104 },
		{ 36,39,131,74,4,91,22,33 },
		{ 0,12,2,1,6,5,7,28 },
		{ 1,7,67,14,21,147,111,55 },
		{ 69,55,47,134,102,143,7,57 },
		{ 1,44,7,24,83,63,34,103 },
		{ 14,1,25,42,34,0,26,96 },
		{ 30,90,7,8,137,94,85,1 },
		{ 40,99,2,60,28,17,0,54 },
		{ 45,58,30,139,90,7,85,137 },
		{ 14,42,10,1,63,96,32,25 },
		{ 21,2,75,86,6,76,144,28 },
		{ 111,120,41,62,84,132,0,5 },
		{ 146,67,141,69,133,21,6,143 },
		{ 12,1,0,5,27,3,7,4 },
		{ 0,12,2,1,27,5,38,28 },
		{ 141,6,21,67,147,102,146,2 },
		{ 21,76,1,119,86,145,2,0 },
		{ 1,8,108,14,7,116,64,42 },
		{ 12,1,3,5,4,2,0,7 },
		{ 1,14,7,0,6,25,5,16 },
		{ 0,2,5,1,3,19,22,26 },
		{ 1,7,8,29,56,0,10,14 },
	};

	static inline uint32_t iabs(int32_t i) { return (i < 0) ? static_cast<uint32_t>(-i) : static_cast<uint32_t>(i); }

	static inline uint8_t to_5(uint32_t v) { v = v * 31 + 128; return (uint8_t)((v + (v >> 8)) >> 8); }
	static inline uint8_t to_6(uint32_t v) { v = v * 63 + 128; return (uint8_t)((v + (v >> 8)) >> 8); }

	static inline int squarei(int a) { return a * a; }

	static const uint32_t TOTAL_ORDER_4_0_16 = 15;
	static const uint32_t TOTAL_ORDER_4_1_16 = 700;
	static const uint32_t TOTAL_ORDER_4_2_16 = 753;
	static const uint32_t TOTAL_ORDER_4_3_16 = 515;
	static uint16_t g_total_ordering4_hash[4096];
	static float g_selector_factors4[NUM_UNIQUE_TOTAL_ORDERINGS4][3];

	static const uint32_t TOTAL_ORDER_3_0_16 = 12;
	static const uint32_t TOTAL_ORDER_3_1_16 = 15;
	static const uint32_t TOTAL_ORDER_3_2_16 = 89;
	static uint16_t g_total_ordering3_hash[256];
	static float g_selector_factors3[NUM_UNIQUE_TOTAL_ORDERINGS3][3];

	struct hist4
	{
		uint8_t m_hist[4];

		hist4()
		{
			memset(m_hist, 0, sizeof(m_hist));
		}

		inline bool any_16() const
		{
			return (m_hist[0] == 16) || (m_hist[1] == 16) || (m_hist[2] == 16) || (m_hist[3] == 16);
		}

		inline uint32_t lookup_total_ordering_index() const
		{
			if (m_hist[0] == 16)
				return TOTAL_ORDER_4_0_16;
			else if (m_hist[1] == 16)
				return TOTAL_ORDER_4_1_16;
			else if (m_hist[2] == 16)
				return TOTAL_ORDER_4_2_16;
			else if (m_hist[3] == 16)
				return TOTAL_ORDER_4_3_16;

			// Must sum to 16, so m_hist[3] isn't needed.
			return g_total_ordering4_hash[m_hist[0] | (m_hist[1] << 4) | (m_hist[2] << 8)];
		}
	};

	struct hist3
	{
		uint8_t m_hist[3];

		hist3()
		{
			memset(m_hist, 0, sizeof(m_hist));
		}

		inline bool any_16() const
		{
			return (m_hist[0] == 16) || (m_hist[1] == 16) || (m_hist[2] == 16);
		}

		inline uint32_t lookup_total_ordering_index() const
		{
			if (m_hist[0] == 16)
				return TOTAL_ORDER_3_0_16;
			else if (m_hist[1] == 16)
				return TOTAL_ORDER_3_1_16;
			else if (m_hist[2] == 16)
				return TOTAL_ORDER_3_2_16;

			// Must sum to 16, so m_hist[2] isn't needed.
			return g_total_ordering3_hash[m_hist[0] | (m_hist[1] << 4)];
		}
	};

	struct bc1_match_entry
	{
		uint8_t m_hi;
		uint8_t m_lo;
		uint8_t m_e;
	};

	static bc1_match_entry g_bc1_match5_equals_1[256], g_bc1_match6_equals_1[256];
	static bc1_match_entry g_bc1_match5_half[256], g_bc1_match6_half[256];

	static inline int scale_5_to_8(int v) { return (v << 3) | (v >> 2); }
	static inline int scale_6_to_8(int v) { return (v << 2) | (v >> 4); }

	// For each value, the endpoints whose color a third of the way, or half, between them comes nearest it.
	static void prepare_bc1_single_color_table(bc1_match_entry* pTable, int size, bool half)
	{
		for (int i = 0; i < 256; i++)
		{
			int lowest_e = 256;
			for (int lo = 0; lo < size; lo++)
			{
				const int lo_e = (size == 32) ? scale_5_to_8(lo) : scale_6_to_8(lo);

				for (int hi = 0; hi < size; hi++)
				{
					const int hi_e = (size == 32) ? scale_5_to_8(hi) : scale_6_to_8(hi);

					const int v = half ? (hi_e + lo_e) / 2 : (hi_e * 2 + lo_e) / 3;

					// The 3% a card's own interpolation may be off by.
					const int e = iabs(v - i) + (iabs(hi_e - lo_e) * 3) / 100;

					// Favor equal endpoints, for lower error on actual GPU's which approximate the interpolation.
					if ((e < lowest_e) || ((e == lowest_e) && (lo == hi)))
					{
						pTable[i].m_hi = static_cast<uint8_t>(hi);
						pTable[i].m_lo = static_cast<uint8_t>(lo);

						assert(e <= UINT8_MAX);
						pTable[i].m_e = static_cast<uint8_t>(e);

						lowest_e = e;
					}

				} // hi
			} // lo
		}
	}

	// This table is: 9 * (w * w), 9 * ((1.0f - w) * w), 9 * ((1.0f - w) * (1.0f - w))
	// where w is [0,1/3,2/3,1]. 9 is the perfect multiplier.
	static const uint32_t g_weight_vals4[4] = { 0x000009, 0x010204, 0x040201, 0x090000 };

	// multiplier is 4 for 3-color
	static const uint32_t g_weight_vals3[3] = { 0x000004, 0x040000, 0x010101 };

	static inline void compute_selector_factors4(const hist4& h, float& iz00, float& iz10, float& iz11)
	{
		uint32_t weight_accum = 0;
		for (uint32_t sel = 0; sel < 4; sel++)
			weight_accum += g_weight_vals4[sel] * h.m_hist[sel];

		float z00 = (float)((weight_accum >> 16) & 0xFF);
		float z10 = (float)((weight_accum >> 8) & 0xFF);
		float z11 = (float)(weight_accum & 0xFF);
		float z01 = z10;

		float det = z00 * z11 - z01 * z10;
		if (fabs(det) < 1e-8f)
			det = 0.0f;
		else
			det = (3.0f / 255.0f) / det;

		iz00 = z11 * det;
		iz10 = -z10 * det;
		iz11 = z00 * det;
	}

	static inline void compute_selector_factors3(const hist3& h, float& iz00, float& iz10, float& iz11)
	{
		uint32_t weight_accum = 0;
		for (uint32_t sel = 0; sel < 3; sel++)
			weight_accum += g_weight_vals3[sel] * h.m_hist[sel];

		float z00 = (float)((weight_accum >> 16) & 0xFF);
		float z10 = (float)((weight_accum >> 8) & 0xFF);
		float z11 = (float)(weight_accum & 0xFF);
		float z01 = z10;

		float det = z00 * z11 - z01 * z10;
		if (fabs(det) < 1e-8f)
			det = 0.0f;
		else
			det = (2.0f / 255.0f) / det;

		iz00 = z11 * det;
		iz10 = -z10 * det;
		iz11 = z00 * det;
	}

	static bool g_initialized;

	void init()
	{
		prepare_bc1_single_color_table(g_bc1_match5_equals_1, 32, false);
		prepare_bc1_single_color_table(g_bc1_match5_half, 32, true);
		prepare_bc1_single_color_table(g_bc1_match6_equals_1, 64, false);
		prepare_bc1_single_color_table(g_bc1_match6_half, 64, true);

		for (uint32_t i = 0; i < NUM_UNIQUE_TOTAL_ORDERINGS4; i++)
		{
			hist4 h;
			h.m_hist[0] = (uint8_t)g_unique_total_orders4[i][0];
			h.m_hist[1] = (uint8_t)g_unique_total_orders4[i][1];
			h.m_hist[2] = (uint8_t)g_unique_total_orders4[i][2];
			h.m_hist[3] = (uint8_t)g_unique_total_orders4[i][3];

			if (!h.any_16())
			{
				const uint32_t index = h.m_hist[0] | (h.m_hist[1] << 4) | (h.m_hist[2] << 8);
				assert(index < 4096);
				g_total_ordering4_hash[index] = (uint16_t)i;
			}

			compute_selector_factors4(h, g_selector_factors4[i][0], g_selector_factors4[i][1], g_selector_factors4[i][2]);
		}

		for (uint32_t i = 0; i < NUM_UNIQUE_TOTAL_ORDERINGS3; i++)
		{
			hist3 h;
			h.m_hist[0] = (uint8_t)g_unique_total_orders3[i][0];
			h.m_hist[1] = (uint8_t)g_unique_total_orders3[i][1];
			h.m_hist[2] = (uint8_t)g_unique_total_orders3[i][2];

			if (!h.any_16())
			{
				const uint32_t index = h.m_hist[0] | (h.m_hist[1] << 4);
				assert(index < 256);
				g_total_ordering3_hash[index] = (uint16_t)i;
			}

			compute_selector_factors3(h, g_selector_factors3[i][0], g_selector_factors3[i][1], g_selector_factors3[i][2]);
		}

		g_initialized = true;
	}

	static void encode_bc1_solid_block(void* pDst, uint32_t fr, uint32_t fg, uint32_t fb, bool allow_3color)
	{
		bc1_block* pDst_block = static_cast<bc1_block*>(pDst);

		uint32_t mask = 0xAA;
		int max16 = -1, min16 = 0;

		if (allow_3color)
		{
			const uint32_t err4 = g_bc1_match5_equals_1[fr].m_e + g_bc1_match6_equals_1[fg].m_e + g_bc1_match5_equals_1[fb].m_e;
			const uint32_t err3 = g_bc1_match5_half[fr].m_e + g_bc1_match6_half[fg].m_e + g_bc1_match5_half[fb].m_e;

			if (err3 < err4)
			{
				max16 = (g_bc1_match5_half[fr].m_hi << 11) | (g_bc1_match6_half[fg].m_hi << 5) | g_bc1_match5_half[fb].m_hi;
				min16 = (g_bc1_match5_half[fr].m_lo << 11) | (g_bc1_match6_half[fg].m_lo << 5) | g_bc1_match5_half[fb].m_lo;

				if (max16 > min16)
					std::swap(max16, min16);
			}
		}

		if (max16 == -1)
		{
			max16 = (g_bc1_match5_equals_1[fr].m_hi << 11) | (g_bc1_match6_equals_1[fg].m_hi << 5) | g_bc1_match5_equals_1[fb].m_hi;
			min16 = (g_bc1_match5_equals_1[fr].m_lo << 11) | (g_bc1_match6_equals_1[fg].m_lo << 5) | g_bc1_match5_equals_1[fb].m_lo;

			if (min16 == max16)
			{
				// Always forbid 3 color blocks
				// This is to guarantee that BC3 blocks never use punchthrough alpha (3 color) mode, which isn't supported on some (all?) GPU's.
				mask = 0;

				// Make l > h
				if (min16 > 0)
					min16--;
				else
				{
					// l = h = 0
					assert(min16 == max16 && max16 == 0);

					max16 = 1;
					min16 = 0;
					mask = 0x55;
				}

				assert(max16 > min16);
			}

			if (max16 < min16)
			{
				std::swap(max16, min16);
				mask ^= 0x55;
			}
		}

		pDst_block->set_low_color(static_cast<uint16_t>(max16));
		pDst_block->set_high_color(static_cast<uint16_t>(min16));
		pDst_block->m_selectors[0] = static_cast<uint8_t>(mask);
		pDst_block->m_selectors[1] = static_cast<uint8_t>(mask);
		pDst_block->m_selectors[2] = static_cast<uint8_t>(mask);
		pDst_block->m_selectors[3] = static_cast<uint8_t>(mask);
	}

	static const float g_midpoint5[32] = { .015686f, .047059f, .078431f, .111765f, .145098f, .176471f, .207843f, .241176f, .274510f, .305882f, .337255f, .370588f, .403922f, .435294f, .466667f, .5f, .533333f, .564706f, .596078f, .629412f, .662745f, .694118f, .725490f, .758824f, .792157f, .823529f, .854902f, .888235f, .921569f, .952941f, .984314f, 1e+37f };
	static const float g_midpoint6[64] = { .007843f, .023529f, .039216f, .054902f, .070588f, .086275f, .101961f, .117647f, .133333f, .149020f, .164706f, .180392f, .196078f, .211765f, .227451f, .245098f, .262745f, .278431f, .294118f, .309804f, .325490f, .341176f, .356863f, .372549f, .388235f, .403922f, .419608f, .435294f, .450980f, .466667f, .482353f, .500000f, .517647f, .533333f, .549020f, .564706f, .580392f, .596078f, .611765f, .627451f, .643137f, .658824f, .674510f, .690196f, .705882f, .721569f, .737255f, .754902f, .772549f, .788235f, .803922f, .819608f, .835294f, .850980f, .866667f, .882353f, .898039f, .913725f, .929412f, .945098f, .960784f, .976471f, .992157f, 1e+37f };

	struct vec3F { float c[3]; };

	static inline bool compute_least_squares_endpoints4_rgb(const color32* pColors, const uint8_t* pSelectors, vec3F* pXl, vec3F* pXh, int total_r, int total_g, int total_b)
	{
		uint32_t uq00_r = 0, uq00_g = 0, uq00_b = 0;
		uint32_t weight_accum = 0;
		for (uint32_t i = 0; i < 16; i++)
		{
			const uint8_t r = pColors[i].c[0], g = pColors[i].c[1], b = pColors[i].c[2];
			const uint8_t sel = pSelectors[i];

			weight_accum += g_weight_vals4[sel];
			uq00_r += sel * r;
			uq00_g += sel * g;
			uq00_b += sel * b;
		}

		int q10_r = total_r * 3 - uq00_r;
		int q10_g = total_g * 3 - uq00_g;
		int q10_b = total_b * 3 - uq00_b;

		float z00 = (float)((weight_accum >> 16) & 0xFF);
		float z10 = (float)((weight_accum >> 8) & 0xFF);
		float z11 = (float)(weight_accum & 0xFF);
		float z01 = z10;

		float det = z00 * z11 - z01 * z10;
		if (fabs(det) < 1e-8f)
			return false;

		det = (3.0f / 255.0f) / det;

		float iz00, iz01, iz10, iz11;
		iz00 = z11 * det;
		iz01 = -z01 * det;
		iz10 = -z10 * det;
		iz11 = z00 * det;

		pXl->c[0] = iz00 * (float)uq00_r + iz01 * q10_r;
		pXh->c[0] = iz10 * (float)uq00_r + iz11 * q10_r;

		pXl->c[1] = iz00 * (float)uq00_g + iz01 * q10_g;
		pXh->c[1] = iz10 * (float)uq00_g + iz11 * q10_g;

		pXl->c[2] = iz00 * (float)uq00_b + iz01 * q10_b;
		pXh->c[2] = iz10 * (float)uq00_b + iz11 * q10_b;

		return true;
	}

	static inline bool compute_least_squares_endpoints3_rgb(const color32* pColors, const uint8_t* pSelectors, vec3F* pXl, vec3F* pXh)
	{
		int uq00_r = 0, uq00_g = 0, uq00_b = 0;
		uint32_t weight_accum = 0;
		int total_r = 0, total_g = 0, total_b = 0;
		for (uint32_t i = 0; i < 16; i++)
		{
			const uint8_t r = pColors[i].c[0], g = pColors[i].c[1], b = pColors[i].c[2];
			const uint8_t sel = pSelectors[i];
			assert(sel < 3);

			weight_accum += g_weight_vals3[sel];

			static const uint8_t s_tran[3] = { 0, 2, 1 };
			const uint8_t tsel = s_tran[sel];
			uq00_r += tsel * r;
			uq00_g += tsel * g;
			uq00_b += tsel * b;

			total_r += r;
			total_g += g;
			total_b += b;
		}

		int q10_r = total_r * 2 - uq00_r;
		int q10_g = total_g * 2 - uq00_g;
		int q10_b = total_b * 2 - uq00_b;

		float z00 = (float)((weight_accum >> 16) & 0xFF);
		float z10 = (float)((weight_accum >> 8) & 0xFF);
		float z11 = (float)(weight_accum & 0xFF);
		float z01 = z10;

		float det = z00 * z11 - z01 * z10;
		if (fabs(det) < 1e-8f)
			return false;

		det = (2.0f / 255.0f) / det;

		float iz00, iz01, iz10, iz11;
		iz00 = z11 * det;
		iz01 = -z01 * det;
		iz10 = -z10 * det;
		iz11 = z00 * det;

		pXl->c[0] = iz00 * (float)uq00_r + iz01 * q10_r;
		pXh->c[0] = iz10 * (float)uq00_r + iz11 * q10_r;

		pXl->c[1] = iz00 * (float)uq00_g + iz01 * q10_g;
		pXh->c[1] = iz10 * (float)uq00_g + iz11 * q10_g;

		pXl->c[2] = iz00 * (float)uq00_b + iz01 * q10_b;
		pXh->c[2] = iz10 * (float)uq00_b + iz11 * q10_b;

		return true;
	}

	static inline void bc1_get_block_colors4(uint32_t block_r[4], uint32_t block_g[4], uint32_t block_b[4], uint32_t lr, uint32_t lg, uint32_t lb, uint32_t hr, uint32_t hg, uint32_t hb)
	{
		block_r[0] = (lr << 3) | (lr >> 2); block_g[0] = (lg << 2) | (lg >> 4);	block_b[0] = (lb << 3) | (lb >> 2);
		block_r[3] = (hr << 3) | (hr >> 2);	block_g[3] = (hg << 2) | (hg >> 4);	block_b[3] = (hb << 3) | (hb >> 2);

		block_r[1] = (block_r[0] * 2 + block_r[3]) / 3;	block_g[1] = (block_g[0] * 2 + block_g[3]) / 3;	block_b[1] = (block_b[0] * 2 + block_b[3]) / 3;
		block_r[2] = (block_r[3] * 2 + block_r[0]) / 3;	block_g[2] = (block_g[3] * 2 + block_g[0]) / 3;	block_b[2] = (block_b[3] * 2 + block_b[0]) / 3;
	}

	static inline void bc1_get_block_colors3(uint32_t block_r[3], uint32_t block_g[3], uint32_t block_b[3], uint32_t lr, uint32_t lg, uint32_t lb, uint32_t hr, uint32_t hg, uint32_t hb)
	{
		block_r[0] = (lr << 3) | (lr >> 2); block_g[0] = (lg << 2) | (lg >> 4);	block_b[0] = (lb << 3) | (lb >> 2);
		block_r[1] = (hr << 3) | (hr >> 2);	block_g[1] = (hg << 2) | (hg >> 4);	block_b[1] = (hb << 3) | (hb >> 2);

		block_r[2] = (block_r[0] + block_r[1]) / 2; block_g[2] = (block_g[0] + block_g[1]) / 2; block_b[2] = (block_b[0] + block_b[1]) / 2;
	}

	// A texel's red, green and blue, 32 bits a lane, the fourth nought.
	static inline __m128i rgb32(const color32& c)
	{
		return _mm_and_si128(_mm_cvtepu8_epi32(_mm_cvtsi32_si128((int)c.m)), _mm_setr_epi32(-1, -1, -1, 0));
	}

	// The order of sixteen keys no two of which are equal, as a sort would lay them: order[k] is where the k-th
	// least stands. A key's place is how many are under it, counted four to a compare.
	static inline void order16(const int keys[16], uint8_t order[16])
	{
		const __m128i k0 = _mm_loadu_si128((const __m128i*)keys), k1 = _mm_loadu_si128((const __m128i*)(keys + 4));
		const __m128i k2 = _mm_loadu_si128((const __m128i*)(keys + 8)), k3 = _mm_loadu_si128((const __m128i*)(keys + 12));
		for (uint32_t i = 0; i < 16; i++)
		{
			const __m128i key = _mm_set1_epi32(keys[i]);
			const uint32_t under = (uint32_t)_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(key, k0)))
				| ((uint32_t)_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(key, k1))) << 4)
				| ((uint32_t)_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(key, k2))) << 8)
				| ((uint32_t)_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(key, k3))) << 12);
			order[_mm_popcnt_u32(under)] = (uint8_t)i;
		}
	}

	// The texels summed in the order of their keys, red, green and blue a lane: sums[k] is the first k of them, and
	// sums[16] all of them.
	static inline void sum_in_order(const color32* pSrc_pixels, const int keys[16], __m128i sums[17])
	{
		uint8_t order[16];
		order16(keys, order);

		__m128i sum = _mm_setzero_si128();
		for (uint32_t i = 0; i < 16; i++)
		{
			sums[i] = sum;
			sum = _mm_add_epi32(sum, rgb32(pSrc_pixels[order[i]]));
		}
		sums[16] = sum;
	}

	// The least-squares endpoints of a four-color block whose texels, in the order `sum_in_order` summed them, take
	// selector 0 for the first orders[0] of them, 1 for the next orders[1], and so on: red, green and blue a lane,
	// each lane the sums, the products and the one addition the scalar fit made, in its order.
	static inline void fit_endpoints4_rgb(__m128& xl, __m128& xh, const __m128i sums[17], const float factors[3], const uint8_t orders[4])
	{
		const uint32_t f1 = orders[0];
		const uint32_t f2 = orders[0] + orders[1];
		const uint32_t f3 = orders[0] + orders[1] + orders[2];
		const __m128i twice = _mm_sub_epi32(sums[f3], sums[f2]), thrice = _mm_sub_epi32(sums[16], sums[f3]);
		const __m128i uq00 = _mm_add_epi32(_mm_add_epi32(_mm_sub_epi32(sums[f2], sums[f1]), _mm_slli_epi32(twice, 1)), _mm_add_epi32(thrice, _mm_slli_epi32(thrice, 1)));
		const __m128i q10 = _mm_sub_epi32(_mm_add_epi32(sums[16], _mm_slli_epi32(sums[16], 1)), uq00);

		const __m128 uq00f = _mm_cvtepi32_ps(uq00), q10f = _mm_cvtepi32_ps(q10);
		const __m128 iz00 = _mm_set1_ps(factors[0]), iz10 = _mm_set1_ps(factors[1]), iz11 = _mm_set1_ps(factors[2]);
		xl = _mm_add_ps(_mm_mul_ps(iz00, uq00f), _mm_mul_ps(iz10, q10f));
		xh = _mm_add_ps(_mm_mul_ps(iz10, uq00f), _mm_mul_ps(iz11, q10f));
	}

	// The same of a three-color block, whose selectors run 0, 2, 1 along the axis.
	static inline void fit_endpoints3_rgb(__m128& xl, __m128& xh, const __m128i sums[17], const float factors[3], const uint8_t orders[3])
	{
		const uint32_t f1 = orders[0];
		const uint32_t f2 = orders[0] + orders[2];
		const __m128i uq00 = _mm_add_epi32(_mm_slli_epi32(_mm_sub_epi32(sums[16], sums[f2]), 1), _mm_sub_epi32(sums[f2], sums[f1]));
		const __m128i q10 = _mm_sub_epi32(_mm_slli_epi32(sums[16], 1), uq00);

		const __m128 uq00f = _mm_cvtepi32_ps(uq00), q10f = _mm_cvtepi32_ps(q10);
		const __m128 iz00 = _mm_set1_ps(factors[0]), iz10 = _mm_set1_ps(factors[1]), iz11 = _mm_set1_ps(factors[2]);
		xl = _mm_add_ps(_mm_mul_ps(iz00, uq00f), _mm_mul_ps(iz10, q10f));
		xh = _mm_add_ps(_mm_mul_ps(iz10, uq00f), _mm_mul_ps(iz11, q10f));
	}

	// An endpoint's red, green and blue rounded to 5, 6 and 5 bits as precise_round_565 rounds each: cut off, held
	// to its range, and one more where it stands past the midpoint of its step.
	static inline __m128i round_565_rgb(__m128 x)
	{
		const __m128i most = _mm_setr_epi32(31, 63, 31, 0);
		__m128i cut = _mm_cvttps_epi32(_mm_mul_ps(x, _mm_setr_ps(31.0f, 63.0f, 31.0f, 0.0f)));
		cut = _mm_min_epi32(_mm_max_epi32(cut, _mm_setzero_si128()), most);
		const __m128 midpoint = _mm_setr_ps(g_midpoint5[_mm_cvtsi128_si32(cut)], g_midpoint6[_mm_extract_epi32(cut, 1)], g_midpoint5[_mm_extract_epi32(cut, 2)], 0.0f);
		return _mm_and_si128(_mm_sub_epi32(cut, _mm_castps_si128(_mm_cmpgt_ps(x, midpoint))), most);
	}

	// A pair of endpoints in 32 bits, the low endpoint's 5, 6 and 5 from the bottom and the high one's over them.
	static inline uint32_t pack_endpoints(int lr, int lg, int lb, int hr, int hg, int hb)
	{
		return (uint32_t)lr | ((uint32_t)lg << 5) | ((uint32_t)lb << 11) | ((uint32_t)hr << 16) | ((uint32_t)hg << 21) | ((uint32_t)hb << 27);
	}

	// The same of two endpoints as round_565_rgb leaves them, red, green and blue a lane.
	static inline uint32_t pack_endpoints(__m128i low, __m128i high)
	{
		const __m128i place = _mm_setr_epi16(1, 1 << 5, 1 << 11, 0, 1, 1 << 5, 1 << 11, 0);
		const __m128i halves = _mm_madd_epi16(_mm_packs_epi32(low, high), place);
		const uint64_t both = (uint64_t)_mm_cvtsi128_si64(_mm_hadd_epi32(halves, halves));
		return (uint32_t)both | ((uint32_t)(both >> 32) << 16);
	}

	static inline void unpack_endpoints(uint32_t packed, int& lr, int& lg, int& lb, int& hr, int& hg, int& hb)
	{
		lr = packed & 31; lg = (packed >> 5) & 63; lb = (packed >> 11) & 31;
		hr = (packed >> 16) & 31; hg = (packed >> 21) & 63; hb = packed >> 27;
	}

	// The pairs of endpoints a search over total orderings has yet to try, of its `count` orderings, in
	// their order: each ordering's pair as `endpoints_of(q)` makes it, without the pair that is the best so
	// far, `best`, and without a pair that stands earlier among them. The same endpoints give the same selectors and
	// the same error, which is not under a best it was not under before, so which pairs are passed by moves no block.
	//
	// **Every ordering's endpoints are made before any is weighed against the rest, and none behind a branch**: an
	// ordering's fit and rounding wait on no other's, and stood behind a branch on whether the one before it had come
	// to endpoints tried already, which most do and in no order a predictor learns. So every pair is weighed against
	// all of them, the ones after it masked off, and kept or not by a count and not a jump.
	template <typename EndpointsOf>
	static inline uint32_t untried_endpoints(uint32_t count, uint32_t best, const EndpointsOf& endpoints_of, uint32_t* untried)
	{
		assert(count <= TOTAL_ORDERINGS4);
		uint32_t pairs[TOTAL_ORDERINGS4] = {};
		for (uint32_t q = 0; q < count; q++)
			pairs[q] = endpoints_of(q);

		const __m128i places = _mm_setr_epi32(0, 1, 2, 3);
		uint32_t kept = 0;
		for (uint32_t q = 0; q < count; q++)
		{
			const __m128i pair = _mm_set1_epi32((int)pairs[q]);
			const __m128i before = _mm_set1_epi32((int)q);
			__m128i met = _mm_cmpeq_epi32(pair, _mm_set1_epi32((int)best));
			for (uint32_t first = 0; first < count; first += 4)
			{
				const __m128i earlier = _mm_cmpgt_epi32(before, _mm_add_epi32(places, _mm_set1_epi32((int)first)));
				met = _mm_or_si128(met, _mm_and_si128(earlier, _mm_cmpeq_epi32(pair, _mm_loadu_si128((const __m128i*)(pairs + first)))));
			}
			untried[kept] = pairs[q];
			kept += _mm_testz_si128(met, met) ? 1 : 0;
		}
		return kept;
	}

	// The squared distance of four texels, widened to 16 bits a channel two a half with their alphas nought, from
	// four colors laid the same way.
	static inline __m128i sq_dist4(__m128i lo, __m128i hi, __m128i colors_lo, __m128i colors_hi)
	{
		const __m128i dlo = _mm_sub_epi16(colors_lo, lo);
		const __m128i dhi = _mm_sub_epi16(colors_hi, hi);
		return _mm_hadd_epi32(_mm_madd_epi16(dlo, dlo), _mm_madd_epi16(dhi, dhi));
	}

	static inline uint32_t hsum4(__m128i v)
	{
		v = _mm_add_epi32(v, _mm_srli_si128(v, 8));
		v = _mm_add_epi32(v, _mm_srli_si128(v, 4));
		return (uint32_t)_mm_cvtsi128_si32(v);
	}

	// One color in every 64-bit half, 16 bits a channel.
	static inline __m128i splat_color16(uint32_t r, uint32_t g, uint32_t b)
	{
		return _mm_set1_epi64x((long long)((uint64_t)(uint16_t)r | ((uint64_t)(uint16_t)g << 16) | ((uint64_t)(uint16_t)b << 32)));
	}

	// Four texels at a time (SSE4.1, which the tree's x86-64-v2 has), each lane the scalar loop's arithmetic in its
	// order, so the selectors and the error are its own to the bit.
	static inline uint32_t bc1_find_sels4(const color32* pSrc_pixels, uint32_t lr, uint32_t lg, uint32_t lb, uint32_t hr, uint32_t hg, uint32_t hb, uint8_t sels[16])
	{
		uint32_t block_r[4], block_g[4], block_b[4];
		bc1_get_block_colors4(block_r, block_g, block_b, lr, lg, lb, hr, hg, hb);

		int dr = block_r[3] - block_r[0], dg = block_g[3] - block_g[0], db = block_b[3] - block_b[0];

		const float f = 4.0f / (float)(squarei(dr) + squarei(dg) + squarei(db) + .00000125f);

		const __m128i palette = _mm_setr_epi32(
			(int)(block_r[0] | (block_g[0] << 8) | (block_b[0] << 16)), (int)(block_r[1] | (block_g[1] << 8) | (block_b[1] << 16)),
			(int)(block_r[2] | (block_g[2] << 8) | (block_b[2] << 16)), (int)(block_r[3] | (block_g[3] << 8) | (block_b[3] << 16)));
		const __m128i base = splat_color16(block_r[0], block_g[0], block_b[0]);
		const __m128i axis = splat_color16((uint32_t)dr, (uint32_t)dg, (uint32_t)db);
		const __m128 scale = _mm_set1_ps(f), half = _mm_set1_ps(.5f);
		const __m128i one = _mm_set1_epi32(1), three = _mm_set1_epi32(3), rgb = _mm_set1_epi32(0x00FFFFFF);
		const __m128i every_byte = _mm_setr_epi8(0, 0, 0, 0, 4, 4, 4, 4, 8, 8, 8, 8, 12, 12, 12, 12);
		const __m128i channel = _mm_set1_epi32(0x03020100), entry = _mm_set1_epi8(4);
		const __m128i first_bytes = _mm_setr_epi8(0, 4, 8, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1);

		__m128i total_err = _mm_setzero_si128();

		for (uint32_t i = 0; i < 16; i += 4)
		{
			const __m128i four = _mm_and_si128(_mm_loadu_si128((const __m128i*)(pSrc_pixels + i)), rgb);
			const __m128i lo = _mm_cvtepu8_epi16(four), hi = _mm_cvtepu8_epi16(_mm_srli_si128(four, 8));

			const __m128i along = _mm_hadd_epi32(_mm_madd_epi16(_mm_sub_epi16(lo, base), axis), _mm_madd_epi16(_mm_sub_epi16(hi, base), axis));
			__m128i sel = _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(along), scale), half));
			sel = _mm_min_epi32(_mm_max_epi32(sel, one), three);

			// Each texel's palette entry at its selector and at the one under it.
			const __m128i at = _mm_add_epi8(_mm_shuffle_epi8(_mm_slli_epi32(sel, 2), every_byte), channel);
			const __m128i colors1 = _mm_shuffle_epi8(palette, at), colors0 = _mm_shuffle_epi8(palette, _mm_sub_epi8(at, entry));
			const __m128i err1 = sq_dist4(lo, hi, _mm_cvtepu8_epi16(colors1), _mm_cvtepu8_epi16(_mm_srli_si128(colors1, 8)));
			const __m128i err0 = sq_dist4(lo, hi, _mm_cvtepu8_epi16(colors0), _mm_cvtepu8_epi16(_mm_srli_si128(colors0, 8)));

			// The lower where it is nearer, and at a tie between the first two entries the first: prefer non-interpolation.
			const __m128i under = _mm_sub_epi32(sel, one);
			const __m128i nearer = _mm_cmplt_epi32(err0, err1);
			const __m128i tied_at_first = _mm_and_si128(_mm_cmpeq_epi32(err0, err1), _mm_cmpeq_epi32(under, _mm_setzero_si128()));
			const __m128i best_sel = _mm_blendv_epi8(_mm_andnot_si128(tied_at_first, sel), under, nearer);

			total_err = _mm_add_epi32(total_err, _mm_blendv_epi8(err1, err0, nearer));

			const int packed_sels = _mm_cvtsi128_si32(_mm_shuffle_epi8(best_sel, first_bytes));
			memcpy(sels + i, &packed_sels, 4);
		}

		return hsum4(total_err);
	}

	// Four texels at a time, as bc1_find_sels4 is: an entry replaces the best only where it is nearer, so the first of
	// equals stands.
	static inline uint32_t bc1_find_sels3(const color32* pSrc_pixels, uint32_t lr, uint32_t lg, uint32_t lb, uint32_t hr, uint32_t hg, uint32_t hb, uint8_t sels[16])
	{
		uint32_t block_r[3], block_g[3], block_b[3];
		bc1_get_block_colors3(block_r, block_g, block_b, lr, lg, lb, hr, hg, hb);

		const __m128i rgb = _mm_set1_epi32(0x00FFFFFF);
		const __m128i first_bytes = _mm_setr_epi8(0, 4, 8, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1);
		const __m128i color0 = splat_color16(block_r[0], block_g[0], block_b[0]);
		const __m128i color1 = splat_color16(block_r[1], block_g[1], block_b[1]);
		const __m128i color2 = splat_color16(block_r[2], block_g[2], block_b[2]);

		__m128i total = _mm_setzero_si128();

		for (uint32_t i = 0; i < 16; i += 4)
		{
			const __m128i four = _mm_and_si128(_mm_loadu_si128((const __m128i*)(pSrc_pixels + i)), rgb);
			const __m128i lo = _mm_cvtepu8_epi16(four), hi = _mm_cvtepu8_epi16(_mm_srli_si128(four, 8));

			__m128i best_err = sq_dist4(lo, hi, color0, color0);
			__m128i best_sel = _mm_setzero_si128();

			const __m128i err1 = sq_dist4(lo, hi, color1, color1);
			const __m128i nearer1 = _mm_cmplt_epi32(err1, best_err);
			best_err = _mm_blendv_epi8(best_err, err1, nearer1);
			best_sel = _mm_blendv_epi8(best_sel, _mm_set1_epi32(1), nearer1);

			const __m128i err2 = sq_dist4(lo, hi, color2, color2);
			const __m128i nearer2 = _mm_cmplt_epi32(err2, best_err);
			best_err = _mm_blendv_epi8(best_err, err2, nearer2);
			best_sel = _mm_blendv_epi8(best_sel, _mm_set1_epi32(2), nearer2);

			total = _mm_add_epi32(total, best_err);

			const int packed_sels = _mm_cvtsi128_si32(_mm_shuffle_epi8(best_sel, first_bytes));
			memcpy(sels + i, &packed_sels, 4);
		}

		return hsum4(total);
	}

	static inline void precise_round_565(const vec3F& xl, const vec3F& xh,
		int& trial_lr, int& trial_lg, int& trial_lb,
		int& trial_hr, int& trial_hg, int& trial_hb)
	{
		trial_lr = (int)(xl.c[0] * 31.0f);
		trial_lg = (int)(xl.c[1] * 63.0f);
		trial_lb = (int)(xl.c[2] * 31.0f);

		trial_hr = (int)(xh.c[0] * 31.0f);
		trial_hg = (int)(xh.c[1] * 63.0f);
		trial_hb = (int)(xh.c[2] * 31.0f);

		if ((uint32_t)(trial_lr | trial_lb | trial_hr | trial_hb) > 31U)
		{
			trial_lr = ((uint32_t)trial_lr > 31U) ? (~trial_lr >> 31) & 31 : trial_lr;
			trial_hr = ((uint32_t)trial_hr > 31U) ? (~trial_hr >> 31) & 31 : trial_hr;

			trial_lb = ((uint32_t)trial_lb > 31U) ? (~trial_lb >> 31) & 31 : trial_lb;
			trial_hb = ((uint32_t)trial_hb > 31U) ? (~trial_hb >> 31) & 31 : trial_hb;
		}

		if ((uint32_t)(trial_lg | trial_hg) > 63U)
		{
			trial_lg = ((uint32_t)trial_lg > 63U) ? (~trial_lg >> 31) & 63 : trial_lg;
			trial_hg = ((uint32_t)trial_hg > 63U) ? (~trial_hg >> 31) & 63 : trial_hg;
		}

		trial_lr = (trial_lr + (xl.c[0] > g_midpoint5[trial_lr])) & 31;
		trial_lg = (trial_lg + (xl.c[1] > g_midpoint6[trial_lg])) & 63;
		trial_lb = (trial_lb + (xl.c[2] > g_midpoint5[trial_lb])) & 31;

		trial_hr = (trial_hr + (xh.c[0] > g_midpoint5[trial_hr])) & 31;
		trial_hg = (trial_hg + (xh.c[1] > g_midpoint6[trial_hg])) & 63;
		trial_hb = (trial_hb + (xh.c[2] > g_midpoint5[trial_hb])) & 31;
	}

	static inline void bc1_encode4(bc1_block* pDst_block, int lr, int lg, int lb, int hr, int hg, int hb, const uint8_t sels[16])
	{
		uint32_t lc16 = bc1_block::pack_unscaled_color(lr, lg, lb);
		uint32_t hc16 = bc1_block::pack_unscaled_color(hr, hg, hb);

		// Always forbid 3 color blocks
		if (lc16 == hc16)
		{
			uint8_t mask = 0;

			// Make l > h
			if (hc16 > 0)
				hc16--;
			else
			{
				// lc16 = hc16 = 0
				assert(lc16 == hc16 && hc16 == 0);

				hc16 = 0;
				lc16 = 1;
				mask = 0x55; // select hc16
			}

			assert(lc16 > hc16);
			pDst_block->set_low_color(static_cast<uint16_t>(lc16));
			pDst_block->set_high_color(static_cast<uint16_t>(hc16));

			pDst_block->m_selectors[0] = mask;
			pDst_block->m_selectors[1] = mask;
			pDst_block->m_selectors[2] = mask;
			pDst_block->m_selectors[3] = mask;
		}
		else
		{
			uint8_t invert_mask = 0;
			if (lc16 < hc16)
			{
				std::swap(lc16, hc16);
				invert_mask = 0x55;
			}

			assert(lc16 > hc16);
			pDst_block->set_low_color((uint16_t)lc16);
			pDst_block->set_high_color((uint16_t)hc16);

			uint32_t packed_sels = 0;
			static const uint8_t s_sel_trans[4] = { 0, 2, 3, 1 };
			for (uint32_t i = 0; i < 16; i++)
				packed_sels |= ((uint32_t)s_sel_trans[sels[i]] << (i * 2));

			pDst_block->m_selectors[0] = (uint8_t)packed_sels ^ invert_mask;
			pDst_block->m_selectors[1] = (uint8_t)(packed_sels >> 8) ^ invert_mask;
			pDst_block->m_selectors[2] = (uint8_t)(packed_sels >> 16) ^ invert_mask;
			pDst_block->m_selectors[3] = (uint8_t)(packed_sels >> 24) ^ invert_mask;
		}
	}

	static inline void bc1_encode3(bc1_block* pDst_block, int lr, int lg, int lb, int hr, int hg, int hb, const uint8_t sels[16])
	{
		uint32_t lc16 = bc1_block::pack_unscaled_color(lr, lg, lb);
		uint32_t hc16 = bc1_block::pack_unscaled_color(hr, hg, hb);

		bool invert_flag = false;
		if (lc16 > hc16)
		{
			std::swap(lc16, hc16);
			invert_flag = true;
		}

		assert(lc16 <= hc16);

		pDst_block->set_low_color((uint16_t)lc16);
		pDst_block->set_high_color((uint16_t)hc16);

		uint32_t packed_sels = 0;

		if (invert_flag)
		{
			static const uint8_t s_sel_trans_inv[4] = { 1, 0, 2, 3 };

			for (uint32_t i = 0; i < 16; i++)
				packed_sels |= ((uint32_t)s_sel_trans_inv[sels[i]] << (i * 2));
		}
		else
		{
			for (uint32_t i = 0; i < 16; i++)
				packed_sels |= ((uint32_t)sels[i] << (i * 2));
		}

		pDst_block->m_selectors[0] = (uint8_t)packed_sels;
		pDst_block->m_selectors[1] = (uint8_t)(packed_sels >> 8);
		pDst_block->m_selectors[2] = (uint8_t)(packed_sels >> 16);
		pDst_block->m_selectors[3] = (uint8_t)(packed_sels >> 24);
	}

	struct bc1_encode_results
	{
		int lr, lg, lb;
		int hr, hg, hb;
		uint8_t sels[16];
		bool m_3color;
	};

	static void try_3color_block(const color32* pSrc_pixels, uint32_t cur_err, int avg_r, int avg_g, int avg_b,
		int lr, int lg, int lb, int hr, int hg, int hb, bc1_encode_results& results)
	{
		uint8_t trial_sels[16];
		uint32_t trial_err = bc1_find_sels3(pSrc_pixels, lr, lg, lb, hr, hg, hb, trial_sels);

		if (trial_err)
		{
			for (uint32_t trials = 0; trials < 2; trials++)
			{
				vec3F xl, xh;
				int lr2, lg2, lb2, hr2, hg2, hb2;
				if (!compute_least_squares_endpoints3_rgb(pSrc_pixels, trial_sels, &xl, &xh))
				{
					lr2 = g_bc1_match5_half[avg_r].m_hi;
					lg2 = g_bc1_match6_half[avg_g].m_hi;
					lb2 = g_bc1_match5_half[avg_b].m_hi;

					hr2 = g_bc1_match5_half[avg_r].m_lo;
					hg2 = g_bc1_match6_half[avg_g].m_lo;
					hb2 = g_bc1_match5_half[avg_b].m_lo;
				}
				else
				{
					precise_round_565(xl, xh, hr2, hg2, hb2, lr2, lg2, lb2);
				}

				if ((lr == lr2) && (lg == lg2) && (lb == lb2) && (hr == hr2) && (hg == hg2) && (hb == hb2))
					break;

				uint8_t trial_sels2[16];
				uint32_t trial_err2 = bc1_find_sels3(pSrc_pixels, lr2, lg2, lb2, hr2, hg2, hb2, trial_sels2);

				if (trial_err2 < trial_err)
				{
					trial_err = trial_err2;
					lr = lr2; lg = lg2; lb = lb2;
					hr = hr2; hg = hg2; hb = hb2;
					memcpy(trial_sels, trial_sels2, sizeof(trial_sels));
				}
				else
					break;
			}
		}

		if (trial_err)
		{
			hist3 h;
			for (uint32_t i = 0; i < 16; i++)
			{
				assert(trial_sels[i] < 3);
				h.m_hist[trial_sels[i]]++;
			}

			const uint32_t orig_total_order_index = h.lookup_total_ordering_index();

			int r0, g0, b0, r3, g3, b3;
			r0 = (lr << 3) | (lr >> 2); g0 = (lg << 2) | (lg >> 4); b0 = (lb << 3) | (lb >> 2);
			r3 = (hr << 3) | (hr >> 2); g3 = (hg << 2) | (hg >> 4); b3 = (hb << 3) | (hb >> 2);

			int ar = r3 - r0, ag = g3 - g0, ab = b3 - b0;

			int dots[16];
			for (uint32_t i = 0; i < 16; i++)
			{
				int r = pSrc_pixels[i].r;
				int g = pSrc_pixels[i].g;
				int b = pSrc_pixels[i].b;
				int d = 0x1000000 + (r * ar + g * ag + b * ab);
				assert(d >= 0);
				dots[i] = (d << 4) + i;
			}

			__m128i sums[17];
			sum_in_order(pSrc_pixels, dots, sums);

			const uint32_t one_selector = pack_endpoints(g_bc1_match5_half[avg_r].m_hi, g_bc1_match6_half[avg_g].m_hi, g_bc1_match5_half[avg_b].m_hi,
				g_bc1_match5_half[avg_r].m_lo, g_bc1_match6_half[avg_g].m_lo, g_bc1_match5_half[avg_b].m_lo);

			// The best so far is among the pairs tried: its error is trial_err, which it would not be under.
			uint32_t untried[TOTAL_ORDERINGS3];
			const uint32_t untried_total = untried_endpoints(TOTAL_ORDERINGS3, pack_endpoints(lr, lg, lb, hr, hg, hb), [&](uint32_t q)
			{
				const uint32_t s = g_best_total_orderings3[orig_total_order_index][q];

				// As precise_round_565 was called: the first of the pair is the high endpoint's.
				__m128 xl, xh;
				fit_endpoints3_rgb(xl, xh, sums, g_selector_factors3[s], g_unique_total_orders3[s]);
				const uint32_t fit = pack_endpoints(round_565_rgb(xh), round_565_rgb(xl));

				const bool is_one_selector = (s == TOTAL_ORDER_3_0_16) | (s == TOTAL_ORDER_3_1_16) | (s == TOTAL_ORDER_3_2_16);
				return is_one_selector ? one_selector : fit;
			}, untried);

			for (uint32_t i = 0; i < untried_total; i++)
			{
				int trial_lr, trial_lg, trial_lb, trial_hr, trial_hg, trial_hb;
				unpack_endpoints(untried[i], trial_lr, trial_lg, trial_lb, trial_hr, trial_hg, trial_hb);

				uint8_t trial_sels2[16];
				uint32_t trial_err2 = bc1_find_sels3(pSrc_pixels, trial_lr, trial_lg, trial_lb, trial_hr, trial_hg, trial_hb, trial_sels2);

				if (trial_err2 < trial_err)
				{
					trial_err = trial_err2;

					lr = trial_lr;
					lg = trial_lg;
					lb = trial_lb;

					hr = trial_hr;
					hg = trial_hg;
					hb = trial_hb;

					memcpy(trial_sels, trial_sels2, sizeof(trial_sels));
				}
			}
		}

		if (trial_err < cur_err)
		{
			results.m_3color = true;
			results.lr = lr;
			results.lg = lg;
			results.lb = lb;
			results.hr = hr;
			results.hg = hg;
			results.hb = hb;
			memcpy(results.sels, trial_sels, 16);
		}
	}

	static inline void encode_bc1_pick_initial(const color32* pSrc_pixels, bool grayscale_flag,
		int min_r, int min_g, int min_b, int max_r, int max_g, int max_b, int avg_r, int avg_g, int avg_b,
		int& lr, int& lg, int& lb, int& hr, int& hg, int& hb)
	{
		if (grayscale_flag)
		{
			const int fr = pSrc_pixels[0].r;

			// Grayscale blocks are a common enough case to specialize.
			if ((max_r - min_r) < 2)
			{
				lr = lb = hr = hb = to_5(fr);
				lg = hg = to_6(fr);
			}
			else
			{
				lr = lb = to_5(min_r);
				lg = to_6(min_r);

				hr = hb = to_5(max_r);
				hg = to_6(max_r);
			}
		}
		else
		{
			// Select 2 colors along the principle axis. (There must be a faster/simpler way.)
			uint32_t low_c = 0, high_c = 0;

			int icov[6] = { 0, 0, 0, 0, 0, 0 };
			for (uint32_t i = 0; i < 16; i++)
			{
				int r = (int)pSrc_pixels[i].r - avg_r;
				int g = (int)pSrc_pixels[i].g - avg_g;
				int b = (int)pSrc_pixels[i].b - avg_b;
				icov[0] += r * r;
				icov[1] += r * g;
				icov[2] += r * b;
				icov[3] += g * g;
				icov[4] += g * b;
				icov[5] += b * b;
			}

			int saxis_r = 306, saxis_g = 601, saxis_b = 117;

			float xr = (float)(max_r - min_r);
			float xg = (float)(max_g - min_g);
			float xb = (float)(max_b - min_b);

			if (icov[2] < 0)
				xr = -xr;

			if (icov[4] < 0)
				xg = -xg;

			float cov[6];
			for (uint32_t i = 0; i < 6; i++)
				cov[i] = (float)(icov[i]) * (1.0f / 255.0f);

			for (uint32_t power_iter = 0; power_iter < 4; power_iter++)
			{
				float r = xr * cov[0] + xg * cov[1] + xb * cov[2];
				float g = xr * cov[1] + xg * cov[3] + xb * cov[4];
				float b = xr * cov[2] + xg * cov[4] + xb * cov[5];
				xr = r; xg = g; xb = b;
			}

			float k = maximum(fabsf(xr), fabsf(xg), fabsf(xb));
			if (k >= 2)
			{
				float m = 2048.0f / k;
				saxis_r = (int)(xr * m);
				saxis_g = (int)(xg * m);
				saxis_b = (int)(xb * m);
			}

			int low_dot = INT_MAX, high_dot = INT_MIN;

			saxis_r = (int)((uint32_t)saxis_r << 4U);
			saxis_g = (int)((uint32_t)saxis_g << 4U);
			saxis_b = (int)((uint32_t)saxis_b << 4U);

			for (uint32_t i = 0; i < 16; i += 4)
			{
				int dot0 = ((pSrc_pixels[i].r * saxis_r + pSrc_pixels[i].g * saxis_g + pSrc_pixels[i].b * saxis_b) & ~0xF) + i;
				int dot1 = ((pSrc_pixels[i + 1].r * saxis_r + pSrc_pixels[i + 1].g * saxis_g + pSrc_pixels[i + 1].b * saxis_b) & ~0xF) + i + 1;
				int dot2 = ((pSrc_pixels[i + 2].r * saxis_r + pSrc_pixels[i + 2].g * saxis_g + pSrc_pixels[i + 2].b * saxis_b) & ~0xF) + i + 2;
				int dot3 = ((pSrc_pixels[i + 3].r * saxis_r + pSrc_pixels[i + 3].g * saxis_g + pSrc_pixels[i + 3].b * saxis_b) & ~0xF) + i + 3;

				int min_d01 = std::min(dot0, dot1);
				int max_d01 = std::max(dot0, dot1);

				int min_d23 = std::min(dot2, dot3);
				int max_d23 = std::max(dot2, dot3);

				int min_d = std::min(min_d01, min_d23);
				int max_d = std::max(max_d01, max_d23);

				low_dot = std::min(low_dot, min_d);
				high_dot = std::max(high_dot, max_d);
			}
			low_c = low_dot & 15;
			high_c = high_dot & 15;

			lr = to_5(pSrc_pixels[low_c].r);
			lg = to_6(pSrc_pixels[low_c].g);
			lb = to_5(pSrc_pixels[low_c].b);

			hr = to_5(pSrc_pixels[high_c].r);
			hg = to_6(pSrc_pixels[high_c].g);
			hb = to_5(pSrc_pixels[high_c].b);
		}
	}

	void encode_bc1(void* pDst, const uint8_t* pPixels, bool allow_3color)
	{
		assert(g_initialized);

		const color32* pSrc_pixels = (const color32*)pPixels;
		bc1_block* pDst_block = static_cast<bc1_block*>(pDst);

		int avg_r, avg_g, avg_b, min_r, min_g, min_b, max_r, max_g, max_b;

		const uint32_t fr = pSrc_pixels[0].r, fg = pSrc_pixels[0].g, fb = pSrc_pixels[0].b;

		uint32_t j;
		for (j = 15; j >= 1; --j)
			if ((pSrc_pixels[j].r != fr) || (pSrc_pixels[j].g != fg) || (pSrc_pixels[j].b != fb))
				break;

		if (j == 0)
		{
			encode_bc1_solid_block(pDst, fr, fg, fb, allow_3color);
			return;
		}

		int total_r = fr, total_g = fg, total_b = fb;

		max_r = fr, max_g = fg, max_b = fb;
		min_r = fr, min_g = fg, min_b = fb;

		uint32_t grayscale_flag = (fr == fg) && (fr == fb);

		for (uint32_t i = 1; i < 16; i++)
		{
			const int r = pSrc_pixels[i].r, g = pSrc_pixels[i].g, b = pSrc_pixels[i].b;

			grayscale_flag &= ((r == g) && (r == b));

			max_r = std::max(max_r, r); max_g = std::max(max_g, g); max_b = std::max(max_b, b);
			min_r = std::min(min_r, r); min_g = std::min(min_g, g); min_b = std::min(min_b, b);
			total_r += r; total_g += g; total_b += b;
		}

		avg_r = (total_r + 8) >> 4, avg_g = (total_g + 8) >> 4, avg_b = (total_b + 8) >> 4;

		bc1_encode_results results;
		results.m_3color = false;

		uint8_t* sels = results.sels;
		int& lr = results.lr, & lg = results.lg, & lb = results.lb, & hr = results.hr, & hg = results.hg, & hb = results.hb;

		encode_bc1_pick_initial(pSrc_pixels, grayscale_flag != 0,
			min_r, min_g, min_b, max_r, max_g, max_b, avg_r, avg_g, avg_b,
			lr, lg, lb, hr, hg, hb);

		const int orig_lr = lr, orig_lg = lg, orig_lb = lb, orig_hr = hr, orig_hg = hg, orig_hb = hb;

		uint32_t cur_err = bc1_find_sels4(pSrc_pixels, lr, lg, lb, hr, hg, hb, sels);

		for (uint32_t ls_pass = 0; ls_pass < 2; ls_pass++)
		{
			int trial_lr, trial_lg, trial_lb, trial_hr, trial_hg, trial_hb;

			vec3F xl, xh;
			if (!compute_least_squares_endpoints4_rgb(pSrc_pixels, sels, &xl, &xh, total_r, total_g, total_b))
			{
				// All selectors equal - treat it as a solid block which should always be equal or better.
				trial_lr = g_bc1_match5_equals_1[avg_r].m_hi;
				trial_lg = g_bc1_match6_equals_1[avg_g].m_hi;
				trial_lb = g_bc1_match5_equals_1[avg_b].m_hi;

				trial_hr = g_bc1_match5_equals_1[avg_r].m_lo;
				trial_hg = g_bc1_match6_equals_1[avg_g].m_lo;
				trial_hb = g_bc1_match5_equals_1[avg_b].m_lo;

				// Let it try again in case the optimal tables have caused the sels to diverge.
			}
			else
			{
				precise_round_565(xl, xh, trial_hr, trial_hg, trial_hb, trial_lr, trial_lg, trial_lb);
			}

			if ((lr == trial_lr) && (lg == trial_lg) && (lb == trial_lb) && (hr == trial_hr) && (hg == trial_hg) && (hb == trial_hb))
				break;

			uint8_t trial_sels[16];
			const uint32_t trial_err = bc1_find_sels4(pSrc_pixels, trial_lr, trial_lg, trial_lb, trial_hr, trial_hg, trial_hb, trial_sels);

			if (trial_err >= cur_err)
				break;

			cur_err = trial_err;

			lr = trial_lr; lg = trial_lg; lb = trial_lb;
			hr = trial_hr; hg = trial_hg; hb = trial_hb;
			memcpy(sels, trial_sels, 16);
		} // ls_pass

		if (cur_err)
		{
			hist4 h;
			for (uint32_t i = 0; i < 16; i++)
			{
				assert(sels[i] < 4);
				h.m_hist[sels[i]]++;
			}

			const uint32_t orig_total_order_index = h.lookup_total_ordering_index();

			int r0, g0, b0, r3, g3, b3;
			r0 = (lr << 3) | (lr >> 2); g0 = (lg << 2) | (lg >> 4); b0 = (lb << 3) | (lb >> 2);
			r3 = (hr << 3) | (hr >> 2); g3 = (hg << 2) | (hg >> 4); b3 = (hb << 3) | (hb >> 2);

			int ar = r3 - r0, ag = g3 - g0, ab = b3 - b0;

			int dots[16];
			for (uint32_t i = 0; i < 16; i++)
			{
				int r = pSrc_pixels[i].r;
				int g = pSrc_pixels[i].g;
				int b = pSrc_pixels[i].b;
				int d = 0x1000000 + (r * ar + g * ag + b * ab);
				assert(d >= 0);
				dots[i] = (d << 4) + i;
			}

			__m128i sums[17];
			sum_in_order(pSrc_pixels, dots, sums);

			// An ordering that gives every texel one selector fits no line: its endpoints are the block's mean's.
			const uint32_t one_selector = pack_endpoints(g_bc1_match5_equals_1[avg_r].m_hi, g_bc1_match6_equals_1[avg_g].m_hi, g_bc1_match5_equals_1[avg_b].m_hi,
				g_bc1_match5_equals_1[avg_r].m_lo, g_bc1_match6_equals_1[avg_g].m_lo, g_bc1_match5_equals_1[avg_b].m_lo);

			// The endpoints first (untried_endpoints), then the search of the pairs not tried before, in the
			// orderings' order, so the first of the best is kept. The best so far is among the pairs tried: its error
			// is cur_err, which it would not be under.
			uint32_t untried[TOTAL_ORDERINGS4];
			const uint32_t untried_total = untried_endpoints(TOTAL_ORDERINGS4, pack_endpoints(lr, lg, lb, hr, hg, hb), [&](uint32_t q)
			{
				const uint32_t s = g_best_total_orderings4[orig_total_order_index][q];

				// As precise_round_565 was called: the first of the pair is the high endpoint's.
				__m128 xl, xh;
				fit_endpoints4_rgb(xl, xh, sums, g_selector_factors4[s], g_unique_total_orders4[s]);
				const uint32_t fit = pack_endpoints(round_565_rgb(xh), round_565_rgb(xl));

				const bool is_one_selector = (s == TOTAL_ORDER_4_0_16) | (s == TOTAL_ORDER_4_1_16) | (s == TOTAL_ORDER_4_2_16) | (s == TOTAL_ORDER_4_3_16);
				return is_one_selector ? one_selector : fit;
			}, untried);

			for (uint32_t i = 0; i < untried_total; i++)
			{
				int trial_lr, trial_lg, trial_lb, trial_hr, trial_hg, trial_hb;
				unpack_endpoints(untried[i], trial_lr, trial_lg, trial_lb, trial_hr, trial_hg, trial_hb);

				uint8_t trial_sels[16];
				const uint32_t trial_err = bc1_find_sels4(pSrc_pixels, trial_lr, trial_lg, trial_lb, trial_hr, trial_hg, trial_hb, trial_sels);

				if (trial_err < cur_err)
				{
					cur_err = trial_err;

					lr = trial_lr; lg = trial_lg; lb = trial_lb;
					hr = trial_hr; hg = trial_hg; hb = trial_hb;
					memcpy(sels, trial_sels, 16);
				}
			}
		}

		if (allow_3color && cur_err)
			try_3color_block(pSrc_pixels, cur_err, avg_r, avg_g, avg_b, orig_lr, orig_lg, orig_lb, orig_hr, orig_hg, orig_hb, results);

		if (results.m_3color)
			bc1_encode3(pDst_block, results.lr, results.lg, results.lb, results.hr, results.hg, results.hb, results.sels);
		else
			bc1_encode4(pDst_block, results.lr, results.lg, results.lb, results.hr, results.hg, results.hb, results.sels);
	}

	// BC3-5

	static void encode_bc4(void* pDst, const uint8_t* pPixels, uint32_t stride)
	{
		uint32_t min0_v, max0_v, min1_v, max1_v, min2_v, max2_v, min3_v, max3_v;

		{
			min0_v = max0_v = pPixels[0 * stride];
			min1_v = max1_v = pPixels[1 * stride];
			min2_v = max2_v = pPixels[2 * stride];
			min3_v = max3_v = pPixels[3 * stride];
		}

		{
			uint32_t v0 = pPixels[4 * stride]; min0_v = std::min(min0_v, v0); max0_v = std::max(max0_v, v0);
			uint32_t v1 = pPixels[5 * stride]; min1_v = std::min(min1_v, v1); max1_v = std::max(max1_v, v1);
			uint32_t v2 = pPixels[6 * stride]; min2_v = std::min(min2_v, v2); max2_v = std::max(max2_v, v2);
			uint32_t v3 = pPixels[7 * stride]; min3_v = std::min(min3_v, v3); max3_v = std::max(max3_v, v3);
		}

		{
			uint32_t v0 = pPixels[8 * stride]; min0_v = std::min(min0_v, v0); max0_v = std::max(max0_v, v0);
			uint32_t v1 = pPixels[9 * stride]; min1_v = std::min(min1_v, v1); max1_v = std::max(max1_v, v1);
			uint32_t v2 = pPixels[10 * stride]; min2_v = std::min(min2_v, v2); max2_v = std::max(max2_v, v2);
			uint32_t v3 = pPixels[11 * stride]; min3_v = std::min(min3_v, v3); max3_v = std::max(max3_v, v3);
		}

		{
			uint32_t v0 = pPixels[12 * stride]; min0_v = std::min(min0_v, v0); max0_v = std::max(max0_v, v0);
			uint32_t v1 = pPixels[13 * stride]; min1_v = std::min(min1_v, v1); max1_v = std::max(max1_v, v1);
			uint32_t v2 = pPixels[14 * stride]; min2_v = std::min(min2_v, v2); max2_v = std::max(max2_v, v2);
			uint32_t v3 = pPixels[15 * stride]; min3_v = std::min(min3_v, v3); max3_v = std::max(max3_v, v3);
		}

		const uint32_t min_v = minimum(min0_v, min1_v, min2_v, min3_v);
		const uint32_t max_v = maximum(max0_v, max1_v, max2_v, max3_v);

		uint8_t* pDst_bytes = static_cast<uint8_t*>(pDst);
		pDst_bytes[0] = (uint8_t)max_v;
		pDst_bytes[1] = (uint8_t)min_v;

		if (max_v == min_v)
		{
			memset(pDst_bytes + 2, 0, 6);
			return;
		}

		const uint32_t delta = max_v - min_v;

		// min_v is now 0. Compute thresholds between values by scaling max_v. It's x14 because we're adding two x7 scale factors.
		const int t0 = delta * 13;
		const int t1 = delta * 11;
		const int t2 = delta * 9;
		const int t3 = delta * 7;
		const int t4 = delta * 5;
		const int t5 = delta * 3;
		const int t6 = delta * 1;

		// BC4 floors in its divisions, which we compensate for with the 4 bias.
		// This function is optimal for all possible inputs (i.e. it outputs the same results as checking all 8 values and choosing the closest one).
		const int bias = 4 - min_v * 14;

		static const uint32_t s_tran0[8] = { 1U      , 7U      , 6U      , 5U      , 4U      , 3U      , 2U      , 0U };
		static const uint32_t s_tran1[8] = { 1U << 3U, 7U << 3U, 6U << 3U, 5U << 3U, 4U << 3U, 3U << 3U, 2U << 3U, 0U << 3U };
		static const uint32_t s_tran2[8] = { 1U << 6U, 7U << 6U, 6U << 6U, 5U << 6U, 4U << 6U, 3U << 6U, 2U << 6U, 0U << 6U };
		static const uint32_t s_tran3[8] = { 1U << 9U, 7U << 9U, 6U << 9U, 5U << 9U, 4U << 9U, 3U << 9U, 2U << 9U, 0U << 9U };

		uint64_t a0, a1, a2, a3;
		{
			const int v0 = pPixels[0 * stride] * 14 + bias;
			const int v1 = pPixels[1 * stride] * 14 + bias;
			const int v2 = pPixels[2 * stride] * 14 + bias;
			const int v3 = pPixels[3 * stride] * 14 + bias;
			a0 = s_tran0[(v0 >= t0) + (v0 >= t1) + (v0 >= t2) + (v0 >= t3) + (v0 >= t4) + (v0 >= t5) + (v0 >= t6)];
			a1 = s_tran1[(v1 >= t0) + (v1 >= t1) + (v1 >= t2) + (v1 >= t3) + (v1 >= t4) + (v1 >= t5) + (v1 >= t6)];
			a2 = s_tran2[(v2 >= t0) + (v2 >= t1) + (v2 >= t2) + (v2 >= t3) + (v2 >= t4) + (v2 >= t5) + (v2 >= t6)];
			a3 = s_tran3[(v3 >= t0) + (v3 >= t1) + (v3 >= t2) + (v3 >= t3) + (v3 >= t4) + (v3 >= t5) + (v3 >= t6)];
		}

		{
			const int v0 = pPixels[4 * stride] * 14 + bias;
			const int v1 = pPixels[5 * stride] * 14 + bias;
			const int v2 = pPixels[6 * stride] * 14 + bias;
			const int v3 = pPixels[7 * stride] * 14 + bias;
			a0 |= (uint64_t)(s_tran0[(v0 >= t0) + (v0 >= t1) + (v0 >= t2) + (v0 >= t3) + (v0 >= t4) + (v0 >= t5) + (v0 >= t6)] << 12U);
			a1 |= (uint64_t)(s_tran1[(v1 >= t0) + (v1 >= t1) + (v1 >= t2) + (v1 >= t3) + (v1 >= t4) + (v1 >= t5) + (v1 >= t6)] << 12U);
			a2 |= (uint64_t)(s_tran2[(v2 >= t0) + (v2 >= t1) + (v2 >= t2) + (v2 >= t3) + (v2 >= t4) + (v2 >= t5) + (v2 >= t6)] << 12U);
			a3 |= (uint64_t)(s_tran3[(v3 >= t0) + (v3 >= t1) + (v3 >= t2) + (v3 >= t3) + (v3 >= t4) + (v3 >= t5) + (v3 >= t6)] << 12U);
		}

		{
			const int v0 = pPixels[8 * stride] * 14 + bias;
			const int v1 = pPixels[9 * stride] * 14 + bias;
			const int v2 = pPixels[10 * stride] * 14 + bias;
			const int v3 = pPixels[11 * stride] * 14 + bias;
			a0 |= (((uint64_t)s_tran0[(v0 >= t0) + (v0 >= t1) + (v0 >= t2) + (v0 >= t3) + (v0 >= t4) + (v0 >= t5) + (v0 >= t6)]) << 24U);
			a1 |= (((uint64_t)s_tran1[(v1 >= t0) + (v1 >= t1) + (v1 >= t2) + (v1 >= t3) + (v1 >= t4) + (v1 >= t5) + (v1 >= t6)]) << 24U);
			a2 |= (((uint64_t)s_tran2[(v2 >= t0) + (v2 >= t1) + (v2 >= t2) + (v2 >= t3) + (v2 >= t4) + (v2 >= t5) + (v2 >= t6)]) << 24U);
			a3 |= (((uint64_t)s_tran3[(v3 >= t0) + (v3 >= t1) + (v3 >= t2) + (v3 >= t3) + (v3 >= t4) + (v3 >= t5) + (v3 >= t6)]) << 24U);
		}

		{
			const int v0 = pPixels[12 * stride] * 14 + bias;
			const int v1 = pPixels[13 * stride] * 14 + bias;
			const int v2 = pPixels[14 * stride] * 14 + bias;
			const int v3 = pPixels[15 * stride] * 14 + bias;
			a0 |= (((uint64_t)s_tran0[(v0 >= t0) + (v0 >= t1) + (v0 >= t2) + (v0 >= t3) + (v0 >= t4) + (v0 >= t5) + (v0 >= t6)]) << 36U);
			a1 |= (((uint64_t)s_tran1[(v1 >= t0) + (v1 >= t1) + (v1 >= t2) + (v1 >= t3) + (v1 >= t4) + (v1 >= t5) + (v1 >= t6)]) << 36U);
			a2 |= (((uint64_t)s_tran2[(v2 >= t0) + (v2 >= t1) + (v2 >= t2) + (v2 >= t3) + (v2 >= t4) + (v2 >= t5) + (v2 >= t6)]) << 36U);
			a3 |= (((uint64_t)s_tran3[(v3 >= t0) + (v3 >= t1) + (v3 >= t2) + (v3 >= t3) + (v3 >= t4) + (v3 >= t5) + (v3 >= t6)]) << 36U);
		}

		const uint64_t f = a0 | a1 | a2 | a3;

		pDst_bytes[2] = (uint8_t)f;
		pDst_bytes[3] = (uint8_t)(f >> 8U);
		pDst_bytes[4] = (uint8_t)(f >> 16U);
		pDst_bytes[5] = (uint8_t)(f >> 24U);
		pDst_bytes[6] = (uint8_t)(f >> 32U);
		pDst_bytes[7] = (uint8_t)(f >> 40U);
	}

	void encode_bc3(void* pDst, const uint8_t* pPixels)
	{
		encode_bc4(pDst, pPixels + 3, 4);
		// 3-color blocks are not allowed with BC3 (on most GPU's).
		encode_bc1(static_cast<uint8_t*>(pDst) + 8, pPixels, false);
	}

	static void unpack_bc1_block_colors(const void* pBlock_bits, color32* c)
	{
		const bc1_block* pBlock = static_cast<const bc1_block*>(pBlock_bits);

		const uint32_t l = pBlock->get_low_color();
		const uint32_t h = pBlock->get_high_color();

		const int cr0 = (l >> 11) & 31;
		const int cg0 = (l >> 5) & 63;
		const int cb0 = l & 31;
		const int r0 = (cr0 << 3) | (cr0 >> 2);
		const int g0 = (cg0 << 2) | (cg0 >> 4);
		const int b0 = (cb0 << 3) | (cb0 >> 2);

		const int cr1 = (h >> 11) & 31;
		const int cg1 = (h >> 5) & 63;
		const int cb1 = h & 31;
		const int r1 = (cr1 << 3) | (cr1 >> 2);
		const int g1 = (cg1 << 2) | (cg1 >> 4);
		const int b1 = (cb1 << 3) | (cb1 >> 2);

		c[0].set(r0, g0, b0, 255);
		c[1].set(r1, g1, b1, 255);
		if (l > h)
		{
			c[2].set((r0 * 2 + r1) / 3, (g0 * 2 + g1) / 3, (b0 * 2 + b1) / 3, 255);
			c[3].set((r1 * 2 + r0) / 3, (g1 * 2 + g0) / 3, (b1 * 2 + b0) / 3, 255);
		}
		else
		{
			c[2].set((r0 + r1) / 2, (g0 + g1) / 2, (b0 + b1) / 2, 255);
			c[3].set(0, 0, 0, 0);
		}
	}

	void unpack_bc1(const void* pBlock_bits, void* pPixels)
	{
		color32* pDst_pixels = static_cast<color32*>(pPixels);

		static_assert(sizeof(bc1_block) == 8, "sizeof(bc1_block) == 8");

		const bc1_block* pBlock = static_cast<const bc1_block*>(pBlock_bits);

		color32 c[4];
		unpack_bc1_block_colors(pBlock_bits, c);

		for (uint32_t y = 0; y < 4; y++, pDst_pixels += 4)
		{
			pDst_pixels[0] = c[pBlock->get_selector(0, y)];
			pDst_pixels[1] = c[pBlock->get_selector(1, y)];
			pDst_pixels[2] = c[pBlock->get_selector(2, y)];
			pDst_pixels[3] = c[pBlock->get_selector(3, y)];
		}
	}

	void unpack_bc4(const void* pBlock_bits, uint8_t* pPixels)
	{
		static_assert(sizeof(bc4_block) == 8, "sizeof(bc4_block) == 8");

		const bc4_block* pBlock = static_cast<const bc4_block*>(pBlock_bits);

		uint8_t sel_values[8];
		bc4_block::get_block_values(sel_values, pBlock->get_low_alpha(), pBlock->get_high_alpha());

		const uint64_t selector_bits = pBlock->get_selector_bits();

		for (uint32_t y = 0; y < 4; y++)
			for (uint32_t x = 0; x < 4; x++)
				pPixels[(y * 4 + x) * 4] = sel_values[pBlock->get_selector(x, y, selector_bits)];
	}

	// writes RG
	void unpack_bc5(const void* pBlock_bits, uint8_t* pPixels)
	{
		unpack_bc4(pBlock_bits, pPixels);
		unpack_bc4((const uint8_t*)pBlock_bits + sizeof(bc4_block), pPixels + 1);
	}

} // namespace rgbcx
